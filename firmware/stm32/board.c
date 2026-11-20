#include "board.h"
#include "prj2_signal.h"
volatile uint32_t board_ms, adc_irq_total, adc_consumed, adc_overwrite, dma_errors, uart_errors,
    protocol_errors, transport_gaps;
volatile uint16_t adc_samples[ADC_COUNT];
#ifdef P2_DUAL_RX
static volatile uint32_t adc_words[ADC_COUNT];
uint32_t adc_aux_sum;
#endif
/* Laser emitter: #1 forward link on PA6 (TIM3_CH1, DMA ch3 on TIM3_UP);
 * #2 reverse link on PA8 (TIM1_CH1, DMA ch6 on TIM1_CC3 at mid-chip,
 * because TIM1_UP's channel 5 is USART1_RX on #2). */
#if NODE == 2
#define OPT_TIM TIM1
#define OPT_DMA DMA1_Channel6
#define OPT_DMA_CH 6u
#else
#define OPT_TIM TIM3
#define OPT_DMA DMA1_Channel3
#define OPT_DMA_CH 3u
#endif
uint8_t board_mode = 1;
bool quiet_calibration;
static uint16_t adc_len, adc_index;
static volatile uint8_t adc_pending;
static volatile uint32_t adc_generation[2];
static bool adc_running;
static prj2_dma_cursor_t adc_cursor;
static uint32_t adc_period;
static volatile uint32_t optical_end;
static volatile bool emitting, finishing;
#if NODE == 1 || NODE == 2
static uint16_t chip_buffer[P2_OPTICAL_CHIPS];
static volatile uint16_t chip_index;
static uint32_t chip_ticks, chip_cycles; /* timer ticks (36 MHz) / CPU cycles per bit */
#endif

#define RX_SIZE 512u
typedef struct {
    USART_TypeDef *reg;
    DMA_Channel_TypeDef *txdma, *rxdma;
    unsigned txch, rxch;
    volatile bool dma_active;
    uint8_t rx[RX_SIZE];
    uint16_t read;
    volatile uint16_t written;
    uint8_t tx[UART_QUEUE][128], length[UART_QUEUE];
    volatile uint8_t head, tail;
    volatile uint16_t txpos;
    volatile bool busy;
    p2_parser_t parser;
    uint32_t last_poll, last_errors;
    uint16_t track_run, track_epoch;
    uint32_t next_seq[12];
    uint16_t seen;
} uart_t;
static uart_t ports[NODE == 3 ? 2 : 1];
static uint32_t dma_mask(unsigned ch) { return 15u << ((ch - 1) * 4); }
static uint32_t irq_save(void) {
    uint32_t p = __get_PRIMASK();
    __disable_irq();
    return p;
}
static void irq_restore(uint32_t p) { __set_PRIMASK(p); }
void gpio_config(GPIO_TypeDef *g, unsigned pin, unsigned config) {
    volatile uint32_t *r = pin < 8 ? &g->CRL : &g->CRH;
    unsigned sh = (pin & 7) * 4;
    *r = (*r & ~(15u << sh)) | (config << sh);
}
void board_delay_us(uint32_t us) {
    uint32_t a = DWT->CYCCNT;
    while ((uint32_t)(DWT->CYCCNT - a) < us * 72u)
        ;
}
void board_error(uint32_t reason) {
    (void)reason;
    optical_stop();
    for (;;) {
        GPIOA->ODR ^= 1u << 5;
        for (volatile unsigned n = 0; n < 200000; n++)
            ;
    }
}
static bool wait_mask(volatile uint32_t *r, uint32_t mask, bool set) {
    for (uint32_t n = 0; n < 2000000; n++)
        if ((!!(*r & mask)) == set)
            return true;
    return false;
}
static bool clock_start(void) {
    RCC->CR |= RCC_CR_HSION;
    if (!wait_mask(&RCC->CR, RCC_CR_HSIRDY, true))
        return false;
    RCC->CFGR = 0;
    RCC->CR &= ~RCC_CR_PLLON;
    RCC->CR |= RCC_CR_HSEBYP | RCC_CR_HSEON;
    if (!wait_mask(&RCC->CR, RCC_CR_HSERDY, true))
        return false;
    FLASH->ACR = FLASH_ACR_PRFTBE | FLASH_ACR_LATENCY_2;
    RCC->CFGR = (4u << 8) | (2u << 14) | RCC_CFGR_PLLSRC | (7u << 18);
    RCC->CR |= RCC_CR_PLLON;
    if (!wait_mask(&RCC->CR, RCC_CR_PLLRDY, true))
        return false;
    RCC->CFGR |= RCC_CFGR_SW_PLL;
    for (unsigned i = 0; i < 2000000; i++)
        if ((RCC->CFGR & RCC_CFGR_SWS) == RCC_CFGR_SWS_PLL)
            return true;
    return false;
}
static void uart_config(uart_t *p, USART_TypeDef *r, DMA_Channel_TypeDef *t, DMA_Channel_TypeDef *x,
                        unsigned tc, unsigned rc) {
    p->reg = r;
    p->txdma = t;
    p->rxdma = x;
    p->txch = tc;
    p->rxch = rc;
    r->CR1 = 0;
    r->CR2 = 0;
    r->CR3 = 0;
    r->BRR = r == USART1 ? 72 : 36;
    r->CR1 = USART_CR1_UE | USART_CR1_RE | USART_CR1_TE;
}
void uart_mode(uint8_t mode) {
    uint32_t saved = irq_save();
    for (unsigned i = 0; i < sizeof ports / sizeof ports[0]; i++) {
        uart_t *p = &ports[i];
        p->reg->CR1 &= ~(USART_CR1_RXNEIE | USART_CR1_TXEIE);
        p->reg->CR3 = 0;
        if (p->rxdma && p->txdma) {
            p->rxdma->CCR = 0;
            p->txdma->CCR = 0;
            DMA1->IFCR = dma_mask(p->rxch) | dma_mask(p->txch);
        }
        p->dma_active = mode && p->rxdma && p->txdma;
        (void)p->reg->SR;
        (void)p->reg->DR;
        p->read = p->written = 0;
        p->parser.used = 0;
        p->parser.dropping = false;
        p->last_poll = DWT->CYCCNT;
        if (p->dma_active) {
            p->rxdma->CPAR = (uint32_t)&p->reg->DR;
            p->rxdma->CMAR = (uint32_t)p->rx;
            p->rxdma->CNDTR = RX_SIZE;
            p->rxdma->CCR = DMA_CCR_MINC | DMA_CCR_CIRC | DMA_CCR_PL_1 | DMA_CCR_TEIE | DMA_CCR_EN;
            p->reg->CR3 = USART_CR3_DMAR | USART_CR3_EIE;
        } else {
            p->reg->CR1 |= USART_CR1_RXNEIE;
            p->reg->CR3 = USART_CR3_EIE;
        }
    }
    board_mode = mode;
    irq_restore(saved);
}
unsigned uart_free(unsigned i) {
    uart_t *p = &ports[i];
    return UART_QUEUE - (uint8_t)(p->head - p->tail);
}
bool uart_send(unsigned i, const p2_frame_t *f) {
    if (i >= sizeof ports / sizeof ports[0])
        return false;
    uart_t *p = &ports[i];
    if (!uart_free(i))
        return false;
    unsigned slot = p->head % UART_QUEUE;
    size_t n = p2_encode(f, p->tx[slot]);
    if (!n)
        return false;
    p->length[slot] = (uint8_t)n;
    __DMB();
    p->head++;
    return true;
}
static void uart_kick(uart_t *p) {
    if (p->busy || p->tail == p->head)
        return;
    unsigned s = p->tail % UART_QUEUE;
    p->busy = true;
    p->txpos = 0;
    if (p->dma_active) {
        p->txdma->CCR = 0;
        DMA1->IFCR = dma_mask(p->txch);
        p->txdma->CPAR = (uint32_t)&p->reg->DR;
        p->txdma->CMAR = (uint32_t)p->tx[s];
        p->txdma->CNDTR = p->length[s];
        p->txdma->CCR = DMA_CCR_DIR | DMA_CCR_MINC | DMA_CCR_TCIE | DMA_CCR_TEIE | DMA_CCR_EN;
        p->reg->CR3 |= USART_CR3_DMAT;
    } else
        p->reg->CR1 |= USART_CR1_TXEIE;
}
bool uart_receive(unsigned i, p2_frame_t *f) {
    uart_t *p = &ports[i];
    uint32_t now = DWT->CYCCNT;
    if (p->dma_active && (uint32_t)(now - p->last_poll) > 360000u) {
        uart_errors++;
        p->read = (RX_SIZE - p->rxdma->CNDTR) & 511u;
        p->parser.used = 0;
    }
    p->last_poll = now;
    uint16_t written = p->dma_active ? (RX_SIZE - p->rxdma->CNDTR) & 511u : p->written;
    while (p->read != written) {
        uint8_t b = p->rx[p->read & 511];
        p->read = p->dma_active ? (p->read + 1) & 511 : (uint16_t)(p->read + 1);
        if (p2_feed(&p->parser, b, f)) {
            if (f->run != p->track_run || f->epoch != p->track_epoch) {
                p->seen = 0;
                p->track_run = f->run;
                p->track_epoch = f->epoch;
            }
            unsigned slot = f->type == P2_HELLO          ? 0
                            : f->type == P2_TX_REFERENCE ? 1
                            : f->type == P2_RX_CANDIDATE ? 2
                            : f->type == P2_TX_DONE      ? 3
                            : f->type == P2_WAVE         ? 4
                            : f->type == P2_FFT          ? 5
                            : f->type == P2_METRICS      ? 6
                            : f->type == P2_LINK_QUALITY ? 7
                            : f->type == P2_CONTROL      ? 8
                            : f->type == P2_ACK          ? 9
                            : f->type == P2_CREDIT       ? 10
                                                         : 11;
            uint32_t delta = f->seq - p->next_seq[slot];
            if ((p->seen & (1u << slot)) && delta < 0x80000000u)
                transport_gaps += delta;
            if (!(p->seen & (1u << slot)) || delta < 0x80000000u)
                p->next_seq[slot] = f->seq + 1;
            p->seen |= 1u << slot;
            return true;
        }
        protocol_errors += p->parser.errors - p->last_errors;
        p->last_errors = p->parser.errors;
    }
    return false;
}
bool uart_idle(void) {
    for (unsigned i = 0; i < sizeof ports / sizeof ports[0]; i++)
        if (ports[i].busy || ports[i].head != ports[i].tail || !(ports[i].reg->SR & USART_SR_TC))
            return false;
    return true;
}
static void uart_irq(uart_t *p) {
    uint32_t s = p->reg->SR;
    if (s & (USART_SR_ORE | USART_SR_FE | USART_SR_NE)) {
        (void)p->reg->DR;
        uart_errors++;
        return;
    }
    if (!p->dma_active && (s & USART_SR_RXNE)) {
        uint8_t b = p->reg->DR;
        if ((uint16_t)(p->written - p->read) >= RX_SIZE)
            uart_errors++;
        else {
            p->rx[p->written & 511] = b;
            p->written++;
        }
    }
    if ((p->reg->CR1 & USART_CR1_TXEIE) && (s & USART_SR_TXE)) {
        unsigned slot = p->tail % UART_QUEUE;
        if (p->txpos < p->length[slot])
            p->reg->DR = p->tx[slot][p->txpos++];
        else {
            p->reg->CR1 &= ~USART_CR1_TXEIE;
            p->tail++;
            p->busy = false;
        }
    }
}
void USART1_IRQHandler(void) { uart_irq(&ports[0]); }
void USART3_IRQHandler(void) {
    if (NODE == 3)
        uart_irq(&ports[1]);
}
static void uart_dma_irq(unsigned ch) {
    uint32_t s = (DMA1->ISR >> ((ch - 1) * 4)) & 15;
    DMA1->IFCR = dma_mask(ch);
    for (unsigned i = 0; i < sizeof ports / sizeof ports[0]; i++) {
        uart_t *p = &ports[i];
        if (p->dma_active && ch == p->txch && (s & 10)) {
            p->txdma->CCR = 0;
            p->reg->CR3 &= ~USART_CR3_DMAT;
            p->tail++;
            p->busy = false;
        }
    }
    if (s & 8)
        dma_errors++;
}
void DMA1_Channel4_IRQHandler(void) { uart_dma_irq(4); }
void DMA1_Channel5_IRQHandler(void) { uart_dma_irq(5); }
void DMA1_Channel6_IRQHandler(void) {
#if NODE == 2
    uint32_t s = DMA1->ISR;
    DMA1->IFCR = DMA_IFCR_CGIF6;
    if (s & DMA_ISR_TEIF6)
        dma_errors++;
    if (s & DMA_ISR_TCIF6) {
        TIM1->DIER &= ~TIM_DIER_CC3DE;
        DMA1_Channel6->CCR = 0;
        finishing = true;
        optical_end = DWT->CYCCNT + 2 * chip_cycles;
    }
#else
    uart_dma_irq(6);
#endif
}
void DMA1_Channel7_IRQHandler(void) { uart_dma_irq(7); }

#if NODE == 3
#define GW_QUEUE 16u /* Power of two: slot indices must survive uint8_t wrap. */
static uint8_t gw_queue[GW_QUEUE][128], gw_rx[128], gw_head, gw_tail;
static uint8_t gw_empty[128];
static volatile unsigned gw_sent, gw_read;
static volatile bool gw_active, gw_complete;
static bool gw_has_tx;
static p2_parser_t gw_parser;
static uint32_t gw_start, gw_poll_time;
static const uint8_t *gw_source;
bool gateway_send(const p2_frame_t *f) {
    if ((uint8_t)(gw_head - gw_tail) >= GW_QUEUE)
        return false;
    uint8_t *p = gw_queue[gw_head % GW_QUEUE];
    for (unsigned i = 0; i < 128; i++)
        p[i] = 0;
    if (!p2_encode(f, p))
        return false;
    gw_head++;
    return true;
}
bool gateway_receive(p2_frame_t *f) {
    if (!gw_complete)
        return false;
    bool found = false;
    uint32_t old_errors = gw_parser.errors;
    for (unsigned i = 0; i < 128; i++)
        if (p2_feed(&gw_parser, gw_rx[i], f))
            found = true;
    protocol_errors += gw_parser.errors - old_errors;
    gw_complete = false;
    return found;
}
bool gateway_idle(void) { return !gw_active && gw_head == gw_tail; }
void gateway_mode(uint8_t mode) {
    (void)mode;
    SPI1->CR2 = 0;
    TIM3->DIER = 0;
    TIM3->CR1 = 0;
    DMA1_Channel2->CCR = 0;
    DMA1_Channel3->CCR = 0;
    DMA1->IFCR = 0xff0u;
}
void gateway_poll(void) {
    if (quiet_calibration)
        return;
    if (gw_active) {
        bool done = board_mode ? DMA1_Channel2->CNDTR == 0 : gw_read == 128;
        if (done && !(SPI1->SR & SPI_SR_BSY)) {
            SPI1->CR2 = 0;
            TIM3->CR1 = 0;
            TIM3->DIER = 0;
            DMA1_Channel2->CCR = 0;
            DMA1_Channel3->CCR = 0;
            board_delay_us(3);
            GPIOB->BSRR = 1u << 6;
            gw_active = false;
            gw_complete = true;
            if (gw_has_tx)
                gw_tail++;
        } else if ((uint32_t)(board_ms - gw_start) > 20) {
            SPI1->CR2 = 0;
            TIM3->CR1 = 0;
            TIM3->DIER = 0;
            DMA1_Channel2->CCR = 0;
            DMA1_Channel3->CCR = 0;
            GPIOB->BSRR = 1u << 6;
            gw_active = false;
            dma_errors++;
        }
        return;
    }
    if (gw_complete || !(GPIOB->IDR & 1u) || board_ms - gw_poll_time < 3)
        return;
    gw_poll_time = board_ms;
    gw_has_tx = gw_head != gw_tail;
    gw_source = gw_has_tx ? gw_queue[gw_tail % GW_QUEUE] : gw_empty;
    while (SPI1->SR & SPI_SR_RXNE)
        (void)SPI1->DR;
    gw_sent = gw_read = 0;
    gw_start = board_ms;
    gw_active = true;
    TIM3->CR1 = 0;
    TIM3->DIER = 0;
    TIM3->CR2 = 0;
    TIM3->PSC = 0;
    TIM3->ARR = 2879;
    TIM3->EGR = TIM_EGR_UG;
    TIM3->SR = 0;
    TIM3->CNT = 0;
    GPIOB->BRR = 1u << 6;
    board_delay_us(5); /* Slave SS ISR setup before first clock. */
    if (board_mode) {
        DMA1->IFCR = 0xff0u;
        DMA1_Channel2->CCR = 0;
        DMA1_Channel3->CCR = 0;
        DMA1_Channel2->CPAR = (uint32_t)&SPI1->DR;
        DMA1_Channel2->CMAR = (uint32_t)gw_rx;
        DMA1_Channel2->CNDTR = 128;
        DMA1_Channel3->CPAR = (uint32_t)&SPI1->DR;
        DMA1_Channel3->CMAR = (uint32_t)gw_source;
        DMA1_Channel3->CNDTR = 128;
        DMA1_Channel2->CCR = DMA_CCR_MINC | DMA_CCR_PL_1 | DMA_CCR_TEIE | DMA_CCR_EN;
        DMA1_Channel3->CCR = DMA_CCR_MINC | DMA_CCR_DIR | DMA_CCR_TEIE | DMA_CCR_TCIE | DMA_CCR_EN;
        SPI1->CR2 = SPI_CR2_RXDMAEN;
        TIM3->DIER = TIM_DIER_UDE;
    } else {
        SPI1->CR2 = SPI_CR2_RXNEIE | SPI_CR2_ERRIE;
        TIM3->DIER = TIM_DIER_UIE;
    }
    TIM3->CR1 = TIM_CR1_CEN;
}
void SPI1_IRQHandler(void) {
    uint32_t s = SPI1->SR;
    if (s & SPI_SR_RXNE) {
        uint8_t v = *(volatile uint8_t *)&SPI1->DR;
        if (gw_read < 128)
            gw_rx[gw_read++] = v;
    }
    if ((s & SPI_SR_TXE) && (SPI1->CR2 & SPI_CR2_TXEIE)) {
        if (gw_sent < 128)
            *(volatile uint8_t *)&SPI1->DR = gw_source[gw_sent++];
        else
            SPI1->CR2 &= ~SPI_CR2_TXEIE;
    }
    if (s & SPI_SR_OVR) {
        (void)SPI1->DR;
        (void)SPI1->SR;
        dma_errors++;
    }
}
#else
bool gateway_send(const p2_frame_t *f) {
    (void)f;
    return false;
}
bool gateway_receive(p2_frame_t *f) {
    (void)f;
    return false;
}
void gateway_poll(void) {}
bool gateway_idle(void) { return true; }
void gateway_mode(uint8_t m) { (void)m; }
void SPI1_IRQHandler(void) {}
#endif
void DMA1_Channel2_IRQHandler(void) {
    if (DMA1->ISR & DMA_ISR_TEIF2)
        dma_errors++;
    DMA1->IFCR = DMA_IFCR_CGIF2;
}
void DMA1_Channel3_IRQHandler(void) {
#if NODE == 1
    uint32_t s = DMA1->ISR;
    DMA1->IFCR = DMA_IFCR_CGIF3;
    if (s & DMA_ISR_TEIF3)
        dma_errors++;
    if (s & DMA_ISR_TCIF3) {
        TIM3->DIER &= ~TIM_DIER_UDE;
        DMA1_Channel3->CCR = 0;
        finishing = true;
        optical_end = DWT->CYCCNT + 2 * chip_cycles;
    }
#else
    if (DMA1->ISR & DMA_ISR_TEIF3)
        dma_errors++;
    if (NODE == 3) {
        TIM3->DIER = 0;
        TIM3->CR1 = 0;
    }
    DMA1->IFCR = DMA_IFCR_CGIF3;
#endif
}
static void adc_completed(unsigned half) {
    if (adc_pending & (1u << half))
        adc_overwrite++;
    adc_generation[half]++;
    adc_pending |= 1u << half;
}
void DMA1_Channel1_IRQHandler(void) {
    uint32_t s = DMA1->ISR;
    DMA1->IFCR = DMA_IFCR_CGIF1;
    if (s & DMA_ISR_TEIF1) {
        dma_errors++;
        adc_cursor.valid = false;
    }
    if (s & DMA_ISR_HTIF1)
        adc_completed(0);
    if (s & DMA_ISR_TCIF1)
        adc_completed(1);
}
void ADC1_2_IRQHandler(void) {
    if (ADC1->SR & ADC_SR_EOC) {
#ifdef P2_DUAL_RX
        uint32_t x = ADC1->DR; /* ADC2 result in bits 31..16 */
#else
        uint16_t x = ADC1->DR;
#endif
        if (!adc_running || board_mode)
            return;
#ifdef P2_DUAL_RX
        adc_words[adc_index++] = x;
#else
        adc_samples[adc_index++] = x;
#endif
        adc_irq_total++;
        if (adc_index == adc_len / 2)
            adc_completed(0);
        if (adc_index == adc_len) {
            adc_index = 0;
            adc_completed(1);
        }
    }
}
void adc_stop(void) {
    if (!adc_running)
        return;
    if (NODE == 1)
        TIM2->CR1 = 0;
    else if (NODE == 2)
        TIM3->CR1 = 0;
    else
        TIM4->CR1 = 0;
    ADC1->CR2 &= ~ADC_CR2_EXTTRIG;
    board_delay_us(30);
    uint32_t p = irq_save();
    if (board_mode)
        prj2_dma_cursor_observe(&adc_cursor, DMA1_Channel1->CNDTR, DWT->CYCCNT);
    adc_running = false;
    ADC1->CR1 &= ~ADC_CR1_EOCIE;
    ADC1->CR2 &= ~ADC_CR2_DMA;
    DMA1_Channel1->CCR = 0;
    (void)ADC1->DR;
    ADC1->SR = 0;
    DMA1->IFCR = DMA_IFCR_CGIF1;
    NVIC_ClearPendingIRQ(ADC1_2_IRQn);
    NVIC_ClearPendingIRQ(DMA1_Channel1_IRQn);
    if (NODE == 2)
        prj2_rx_trigger_counter_stop();
    irq_restore(p);
}
void adc_start(uint8_t mode) {
    adc_stop();
    uint32_t p = irq_save();
    adc_index = adc_pending = 0;
    adc_irq_total = adc_consumed = adc_overwrite = 0;
    adc_generation[0] = adc_generation[1] = 0;
#ifdef P2_DUAL_RX
    adc_len = 512;
    ADC1->CR1 = 6u << 16; /* DUALMOD: regular simultaneous, ADC1 master */
    ADC1->CR2 = ADC_CR2_ADON;
    ADC1->SMPR1 = 0;
    ADC1->SMPR2 = 5u << 12; /* PA4 = IN4, 55.5 cycles like #2 */
    ADC1->SQR1 = 0;
    ADC1->SQR2 = 0;
    ADC1->SQR3 = 4u;
    /* Slave: same length/sampling time, software trigger selected. */
    ADC2->CR1 = 0;
    ADC2->CR2 = ADC_CR2_ADON | (7u << 17) | ADC_CR2_EXTTRIG;
    ADC2->SMPR1 = 0;
    ADC2->SMPR2 = 5u; /* PA0 = IN0 */
    ADC2->SQR1 = 0;
    ADC2->SQR2 = 0;
    ADC2->SQR3 = 0;
    board_delay_us(5);
    ADC2->CR2 |= ADC_CR2_RSTCAL;
    if (!wait_mask(&ADC2->CR2, ADC_CR2_RSTCAL, false)) {
        irq_restore(p);
        board_error(12);
    }
    ADC2->CR2 |= ADC_CR2_CAL;
    if (!wait_mask(&ADC2->CR2, ADC_CR2_CAL, false)) {
        irq_restore(p);
        board_error(13);
    }
#else
    adc_len = NODE == 1 ? 48 : NODE == 2 ? 512 : 32;
    ADC1->CR1 = NODE == 1 ? ADC_CR1_SCAN : 0;
    ADC1->CR2 = ADC_CR2_ADON;
    ADC1->SMPR1 = 6u;
    ADC1->SMPR2 = NODE == 2 ? 5u : (NODE == 1 ? (6u | (6u << 3)) : 7u);
    ADC1->SQR1 = NODE == 1 ? (2u << 20) : 0;
    ADC1->SQR2 = 0;
    ADC1->SQR3 = NODE == 1 ? (1u << 5) | (10u << 10) : 0;
#endif
    board_delay_us(5);
    ADC1->CR2 |= ADC_CR2_RSTCAL;
    if (!wait_mask(&ADC1->CR2, ADC_CR2_RSTCAL, false)) {
        irq_restore(p);
        board_error(10);
    }
    ADC1->CR2 |= ADC_CR2_CAL;
    if (!wait_mask(&ADC1->CR2, ADC_CR2_CAL, false)) {
        irq_restore(p);
        board_error(11);
    }
    TIM_TypeDef *t = NODE == 1 ? TIM2 : NODE == 2 ? TIM3 : TIM4;
    t->CR1 = 0;
    t->CR2 = 0;
    t->SMCR = 0;
    t->DIER = 0;
    t->CCER = 0;
    if (NODE == 1) {
#ifdef P2_DUAL_RX
        t->PSC = 0;
        t->ARR = 1124; /* 64 kS/s, same as #2 */
        t->CCR2 = 562;
        adc_period = 1125;
#else
        t->PSC = 71;
        t->ARR = 999;
        t->CCR2 = 500;
        adc_period = 24000;
#endif
        /* PWM2 provides a rising internal OC2 edge at CCR2. PA1 stays analog. */
        t->CCMR1 = 7u << 12;
        t->CCER = TIM_CCER_CC2E;
        ADC1->CR2 |= 3u << 17;
    } else {
        t->PSC = NODE == 2 ? 0 : 71;
        t->ARR = NODE == 2 ? 1124 : 9999;
        t->EGR = TIM_EGR_UG;
        t->SR = 0;
        t->CR2 = 2u << 4;
        ADC1->CR2 |= (NODE == 2 ? 4u : 5u) << 17;
        if (NODE == 3) {
            /* PWM2 provides the ADC trigger at CCR4, with no GPIO remap. */
            t->CCR4 = 5000;
            t->CCMR2 = 7u << 12;
            t->CCER = TIM_CCER_CC4E;
        }
        adc_period = NODE == 2 ? 1125 : 720000;
        if (NODE == 2) {
            t->CCMR1 = (6u << 4) | TIM_CCMR1_OC1PE;
            t->CCR1 = 36;
            t->CCER = TIM_CCER_CC1E;
        }
    }
    t->EGR = TIM_EGR_UG;
    t->SR = 0;
    t->CNT = 0;
    DMA1_Channel1->CCR = 0;
    DMA1->IFCR = DMA_IFCR_CGIF1;
    prj2_dma_cursor_init(&adc_cursor, adc_len, adc_len, DWT->CYCCNT, adc_period);
    if (mode) {
        DMA1_Channel1->CPAR = (uint32_t)&ADC1->DR;
#ifdef P2_DUAL_RX
        DMA1_Channel1->CMAR = (uint32_t)adc_words;
        uint32_t width = DMA_CCR_PSIZE_1 | DMA_CCR_MSIZE_1;
#else
        DMA1_Channel1->CMAR = (uint32_t)adc_samples;
        uint32_t width = DMA_CCR_PSIZE_0 | DMA_CCR_MSIZE_0;
#endif
        DMA1_Channel1->CNDTR = adc_len;
        DMA1_Channel1->CCR = DMA_CCR_MINC | DMA_CCR_CIRC | width | DMA_CCR_PL | DMA_CCR_HTIE |
                             DMA_CCR_TCIE | DMA_CCR_TEIE | DMA_CCR_EN;
        ADC1->CR2 |= ADC_CR2_DMA;
    } else
        ADC1->CR1 |= ADC_CR1_EOCIE;
    if (NODE == 2)
        prj2_rx_trigger_counter_start();
    adc_running = true;
    ADC1->CR2 |= ADC_CR2_EXTTRIG;
    t->CR1 = TIM_CR1_CEN;
    irq_restore(p);
}
uint32_t adc_retrieved(void) {
    uint32_t p = irq_save();
    if (board_mode && adc_running)
        prj2_dma_cursor_observe(&adc_cursor, DMA1_Channel1->CNDTR, DWT->CYCCNT);
    uint32_t value = board_mode ? adc_cursor.total : adc_irq_total;
    irq_restore(p);
    return value;
}
uint32_t adc_expected(void) { return NODE == 2 ? prj2_probe_snapshot().trigger_count : 0; }
bool adc_counts_valid(void) {
    return NODE == 2 && (!adc_running || (TIM3->CNT > 600 && TIM3->CNT < 950)) &&
           prj2_probe_snapshot().counter_valid && (!board_mode || adc_cursor.valid);
}
bool adc_report_ready(void) {
    return adc_pending == 0 && (NODE != 2 || !adc_running || (TIM3->CNT > 600 && TIM3->CNT < 850));
}
bool adc_half(uint16_t *out, uint32_t *first) {
    uint32_t p = irq_save();
    uint8_t ready = adc_pending;
    if (!ready) {
        irq_restore(p);
        return false;
    }
    unsigned half = (ready & 1) ? 0 : 1;
    uint32_t generation = adc_generation[half];
    adc_pending &= ~(1u << half);
    irq_restore(p);
    unsigned n = adc_len / 2,
             position = board_mode ? (adc_len - DMA1_Channel1->CNDTR) % adc_len : adc_index;
    if (position / n == half) {
        adc_overwrite++;
        return false;
    }
    uint32_t start = DWT->CYCCNT;
#ifdef P2_DUAL_RX
    uint32_t aux = 0;
    for (unsigned i = 0; i < n; i++) {
        uint32_t w = adc_words[half * n + i];
        out[i] = (uint16_t)(w & 0x0fffu);
        aux += (w >> 16) & 0x0fffu;
    }
    adc_aux_sum = aux;
#else
    for (unsigned i = 0; i < n; i++)
        out[i] = adc_samples[half * n + i];
#endif
    position = board_mode ? (adc_len - DMA1_Channel1->CNDTR) % adc_len : adc_index;
    if (position / n == half || generation != adc_generation[half] ||
        (uint32_t)(DWT->CYCCNT - start) >= n * adc_period) {
        adc_overwrite++;
        return false;
    }
    *first = (generation - 1u) * adc_len + half * n;
    adc_consumed += n;
    return true;
}
void optical_stop(void) {
#if NODE == 1 || NODE == 2
    OPT_TIM->DIER = 0;
    OPT_TIM->CR1 = 0;
    OPT_DMA->CCR = 0;
    OPT_TIM->CCR1 = 0;
    OPT_TIM->EGR = TIM_EGR_UG;
    OPT_TIM->SR = 0;
#if NODE == 1 && defined(PRJ2_TX_ON_INPUT)
    GPIOA->BRR = 1u << 6;
    gpio_config(GPIOA, 6, 2);
#endif
    emitting = finishing = false;
#endif
}
bool optical_busy(void) { return emitting; }
void optical_start(const uint8_t *packet, uint8_t rate) {
#if NODE == 1 || NODE == 2
    optical_stop();
    /* NRZ bit = 1/2/4 kbit/s -> 1 ms / 0.5 ms / 0.25 ms. The timer runs at
     * 36 MHz (PSC = 1) so the 1 ms period fits the 16-bit ARR. */
    chip_ticks = 36000u >> (rate > 2 ? 0 : rate);
    chip_cycles = 2u * chip_ticks;
    p2_optical_chips(packet, chip_buffer, (uint16_t)chip_ticks);
    OPT_TIM->PSC = 1;
    OPT_TIM->ARR = chip_ticks - 1;
    OPT_TIM->CCMR1 = (6u << 4) | TIM_CCMR1_OC1PE;
    OPT_TIM->CCER = TIM_CCER_CC1E;
#if NODE == 2
    TIM1->CCMR2 = 0; /* CC3: frozen compare, no pin (PA10 stays USART1_RX) */
    TIM1->CCR3 = chip_ticks / 2u;
    TIM1->BDTR = TIM_BDTR_MOE;
#endif
    OPT_TIM->CCR1 = chip_buffer[0];
    OPT_TIM->EGR = TIM_EGR_UG;
    OPT_TIM->SR = 0;
    OPT_TIM->CNT = 0;
#if NODE == 1 && defined(PRJ2_TX_ON_INPUT)
    gpio_config(GPIOA, 6, 11);
#endif
    /* Preload for the next chip. #1's TIM3_UP request (and both IRQ paths)
     * fires at the end of a chip, so chip 1 is preloaded here. #2's CC3
     * request fires mid-chip and itself writes chip 1 during chip 0. */
    unsigned next = 1;
    if (NODE == 1 || !board_mode) {
        OPT_TIM->CCR1 = chip_buffer[1];
        next = 2;
    }
    chip_index = (uint16_t)next;
    emitting = true;
    if (board_mode) {
        OPT_DMA->CCR = 0;
        DMA1->IFCR = 15u << ((OPT_DMA_CH - 1u) * 4u);
        OPT_DMA->CPAR = (uint32_t)&OPT_TIM->CCR1;
        OPT_DMA->CMAR = (uint32_t)&chip_buffer[next];
        OPT_DMA->CNDTR = P2_OPTICAL_CHIPS - next;
        OPT_DMA->CCR = DMA_CCR_DIR | DMA_CCR_MINC | DMA_CCR_PSIZE_0 | DMA_CCR_MSIZE_0 |
                       DMA_CCR_PL | DMA_CCR_TCIE | DMA_CCR_TEIE | DMA_CCR_EN;
        OPT_TIM->DIER = NODE == 2 ? TIM_DIER_CC3DE : TIM_DIER_UDE;
    } else
        OPT_TIM->DIER = TIM_DIER_UIE;
    OPT_TIM->CR1 = TIM_CR1_ARPE | TIM_CR1_CEN;
#else
    (void)packet;
    (void)rate;
#endif
}
void TIM1_UP_IRQHandler(void) {
#if NODE == 2
    if (TIM1->SR & TIM_SR_UIF) {
        TIM1->SR = ~TIM_SR_UIF;
        if (chip_index < P2_OPTICAL_CHIPS)
            TIM1->CCR1 = chip_buffer[chip_index++];
        else {
            TIM1->DIER = 0;
            finishing = true;
            optical_end = DWT->CYCCNT + chip_cycles;
        }
    }
#endif
}
void TIM3_IRQHandler(void) {
#if NODE == 3
    if (TIM3->SR & TIM_SR_UIF) {
        TIM3->SR = ~TIM_SR_UIF;
        if (gw_sent < 128 && (SPI1->SR & SPI_SR_TXE)) {
            *(volatile uint8_t *)&SPI1->DR = gw_source[gw_sent++];
            if (gw_sent == 128) {
                TIM3->DIER = 0;
                TIM3->CR1 = 0;
            }
        } else
            dma_errors++;
    }
#endif
#if NODE == 1
    if (TIM3->SR & TIM_SR_UIF) {
        TIM3->SR = ~TIM_SR_UIF;
        if (chip_index < P2_OPTICAL_CHIPS)
            TIM3->CCR1 = chip_buffer[chip_index++];
        else {
            TIM3->DIER = 0;
            finishing = true;
            optical_end = DWT->CYCCNT + chip_cycles;
        }
    }
#endif
}
void TIM4_IRQHandler(void) { prj2_trigger_diag_irq_hook(); }
void SysTick_Handler(void) {
    board_ms++;
    prj2_probe_systick_hook();
    if (adc_running && board_mode)
        prj2_dma_cursor_observe(&adc_cursor, DMA1_Channel1->CNDTR, DWT->CYCCNT);
}
void board_poll(void) {
    for (unsigned i = 0; i < sizeof ports / sizeof ports[0]; i++)
        uart_kick(&ports[i]);
    gateway_poll();
    if (finishing && (int32_t)(DWT->CYCCNT - optical_end) >= 0)
        optical_stop();
}
bool board_init(void) {
    if (!clock_start())
        return false;
    RCC->AHBENR |= RCC_AHBENR_DMA1EN;
    RCC->APB2ENR |= RCC_APB2ENR_AFIOEN | RCC_APB2ENR_IOPAEN | RCC_APB2ENR_IOPBEN |
                    RCC_APB2ENR_IOPCEN | RCC_APB2ENR_ADC1EN | RCC_APB2ENR_USART1EN;
    RCC->APB1ENR |= RCC_APB1ENR_TIM2EN | RCC_APB1ENR_TIM3EN | RCC_APB1ENR_TIM4EN;
    AFIO->MAPR = (2u << 24); /* SWD enabled, JTAG disabled, default peripheral mapping. */
    gpio_config(GPIOA, 5, 3);
    gpio_config(GPIOA, 9, 11);
    gpio_config(GPIOA, 10, 4);
    gpio_config(GPIOA, 0, 0);
    gpio_config(GPIOC, 13, 8);
    GPIOC->BSRR = 1u << 13;
    uart_config(&ports[0], USART1, DMA1_Channel4, DMA1_Channel5, 4, 5);
    if (NODE == 1) {
        gpio_config(GPIOA, 1, 0);
        gpio_config(GPIOC, 0, 0);
        gpio_config(GPIOC, 1, 8);
        GPIOC->BSRR = 1u << 1;
        gpio_config(GPIOB, 0, 8);
        gpio_config(GPIOB, 1, 8);
        gpio_config(GPIOB, 10, 8);
        GPIOB->BSRR = (1u << 0) | (1u << 1) | (1u << 10);
#ifdef PRJ2_TX_ON_INPUT
        GPIOA->BRR = 1u << 6;
        gpio_config(GPIOA, 6, 2);
#else
        gpio_config(GPIOA, 6, 11);
#endif
        for (unsigned i = 7; i <= 9; i++)
            gpio_config(GPIOB, i, 3);
    }
    if (NODE == 2)
        gpio_config(GPIOA, 6, 11);
#ifdef P2_DUAL_RX
    RCC->APB2ENR |= RCC_APB2ENR_ADC2EN;
    gpio_config(GPIOA, 4, 0); /* A2: rear-car BPW34 TIA output */
#endif
#if NODE == 2
    /* D7 / PA8: rear-car laser driver gate (TIM1_CH1), idle low. */
    RCC->APB2ENR |= RCC_APB2ENR_TIM1EN;
    GPIOA->BRR = 1u << 8;
    gpio_config(GPIOA, 8, 11);
    TIM1->CCMR1 = (6u << 4) | TIM_CCMR1_OC1PE;
    TIM1->CCER = TIM_CCER_CC1E;
    TIM1->BDTR = TIM_BDTR_MOE;
    optical_stop();
    NVIC_SetPriority(TIM1_UP_IRQn, 1);
    NVIC_EnableIRQ(TIM1_UP_IRQn);
#endif
#if NODE == 3
    RCC->APB1ENR |= RCC_APB1ENR_USART3EN;
    RCC->APB2ENR |= RCC_APB2ENR_SPI1EN;
    gpio_config(GPIOB, 10, 11);
    gpio_config(GPIOB, 11, 4);
    /* USART3 DMA requests share channels 2/3 with the Uno SPI path. */
    uart_config(&ports[1], USART3, 0, 0, 0, 0);
    gpio_config(GPIOA, 5, 11);
    gpio_config(GPIOA, 7, 11);
    gpio_config(GPIOA, 6, 4);
    gpio_config(GPIOB, 6, 3);
    GPIOB->BSRR = 1u << 6;
    gpio_config(GPIOB, 0, 4);
    SPI1->CR1 = SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI | (6u << 3) | SPI_CR1_SPE;
    NVIC_SetPriority(SPI1_IRQn, 2);
    NVIC_EnableIRQ(SPI1_IRQn);
    NVIC_SetPriority(USART3_IRQn, 2);
    NVIC_EnableIRQ(USART3_IRQn);
#endif
    if (!prj2_probe_init(72000000))
        return false;
    NVIC_SetPriority(ADC1_2_IRQn, 1);
    NVIC_EnableIRQ(ADC1_2_IRQn);
    NVIC_SetPriority(TIM3_IRQn, 1);
    NVIC_EnableIRQ(TIM3_IRQn);
    NVIC_SetPriority(USART1_IRQn, 2);
    NVIC_EnableIRQ(USART1_IRQn);
    for (unsigned i = DMA1_Channel1_IRQn; i <= DMA1_Channel7_IRQn; i++) {
        NVIC_SetPriority((IRQn_Type)i, i == DMA1_Channel1_IRQn ? 1 : 2);
        NVIC_EnableIRQ((IRQn_Type)i);
    }
    uart_mode(1);
    adc_start(1);
    return true;
}
