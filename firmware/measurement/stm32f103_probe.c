#include "stm32f1xx.h"
#include "stm32f103_probe.h"

static volatile uint32_t milliseconds, idle_loops, trigger_total;
static uint32_t core_clock, last_poll_cycles;
static uint16_t previous_trigger;
static volatile bool counter_on, counter_valid;
static prj2_period_stats_t capture_stats;
static uint16_t last_capture;
static uint32_t nominal_period, overcapture;
static bool have_capture, diag_on;

static uint32_t irq_lock(void)
{
    uint32_t p = __get_PRIMASK();
    __disable_irq();
    return p;
}
static void irq_unlock(uint32_t p) { __set_PRIMASK(p); }

static void count_triggers(void)
{
    if (!counter_on) return;
    uint32_t now_cycles = DWT->CYCCNT;
    /* 16bit counter wraps after 1.024s at 64kS/s. Conservatively invalidate
     * after >=1s without observation; CYCCNT itself wraps in ~59.65s. */
    if ((uint32_t)(now_cycles - last_poll_cycles) >= core_clock)
        counter_valid = false;
    uint16_t now = (uint16_t)TIM2->CNT;
    trigger_total += (uint16_t)(now - previous_trigger);
    previous_trigger = now;
    last_poll_cycles = now_cycles;
}

bool prj2_probe_init(uint32_t hz)
{
    if (hz != 72000000u) return false;
    core_clock = hz;
    milliseconds = idle_loops = trigger_total = 0;
    counter_on = false;
    counter_valid = true;
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    SysTick->CTRL = 0;
    SysTick->LOAD = hz / 1000u - 1u;
    SysTick->VAL = 0;
    NVIC_SetPriority(SysTick_IRQn, 3u);
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_TICKINT_Msk |
                    SysTick_CTRL_ENABLE_Msk;
    return true;
}

__attribute__((noinline)) void prj2_probe_idle_once(void)
{
    /* Do not use WFI; this counter estimates available foreground throughput.
     * Only main writes it. Snapshot deltas avoid lost increments at resets. */
    ++idle_loops;
    __NOP();
}

void prj2_probe_systick_hook(void)
{
    ++milliseconds;
    count_triggers();
}

prj2_probe_snapshot_t prj2_probe_snapshot(void)
{
    uint32_t p = irq_lock();
    count_triggers();
    prj2_probe_snapshot_t s = {milliseconds, DWT->CYCCNT, idle_loops,
                              trigger_total, counter_valid};
    irq_unlock(p);
    return s;
}

void prj2_rx_trigger_counter_start(void)
{
    uint32_t p = irq_lock();
    RCC->APB1ENR |= RCC_APB1ENR_TIM2EN;
    (void)RCC->APB1ENR;
    TIM2->CR1 = 0;
    TIM2->CR2 = 0;
    TIM2->SMCR = 0;
    TIM2->DIER = 0;
    TIM2->PSC = 0;
    TIM2->ARR = 0xffffu;
    TIM2->EGR = TIM_EGR_UG;
    TIM2->SR = 0;
    TIM2->CNT = 0;
    /* RM0008 TIM2 ITR2=TIM3; SMS=111 external clock mode1. */
    TIM2->SMCR = (2u << 4) | 7u;
    previous_trigger = 0;
    trigger_total = 0;
    counter_valid = true;
    last_poll_cycles = DWT->CYCCNT;
    counter_on = true;
    TIM2->CR1 = TIM_CR1_CEN;
    irq_unlock(p);
}

void prj2_rx_trigger_counter_stop(void)
{
    uint32_t p = irq_lock();
    count_triggers();
    TIM2->CR1 &= ~TIM_CR1_CEN;
    counter_on = false;
    irq_unlock(p);
}

bool prj2_rx_adc_mover_config(prj2_mode_t mode, volatile uint16_t *buffer,
                              uint16_t count)
{
    if (!buffer || count < 2u || (count & 1u) || ((uintptr_t)buffer & 1u) ||
        (mode != PRJ2_IRQ && mode != PRJ2_DMA) || (TIM3->CR1 & TIM_CR1_CEN) ||
        (ADC1->CR2 & ADC_CR2_EXTTRIG)) return false;
    RCC->AHBENR |= RCC_AHBENR_DMA1EN;
    (void)RCC->AHBENR;
    ADC1->CR1 &= ~ADC_CR1_EOCIE;
    ADC1->CR2 &= ~ADC_CR2_DMA;
    DMA1_Channel1->CCR &= ~DMA_CCR_EN;
    DMA1->IFCR = DMA_IFCR_CGIF1;
    if (mode == PRJ2_DMA) {
        DMA1_Channel1->CPAR = (uint32_t)(uintptr_t)&ADC1->DR;
        DMA1_Channel1->CMAR = (uint32_t)(uintptr_t)buffer;
        DMA1_Channel1->CNDTR = count;
        DMA1_Channel1->CCR = DMA_CCR_MINC | DMA_CCR_CIRC |
            DMA_CCR_PSIZE_0 | DMA_CCR_MSIZE_0 | DMA_CCR_PL |
            DMA_CCR_HTIE | DMA_CCR_TCIE | DMA_CCR_TEIE;
        __DMB();
        DMA1_Channel1->CCR |= DMA_CCR_EN;
        ADC1->CR2 |= ADC_CR2_DMA;
    } else {
        ADC1->CR1 |= ADC_CR1_EOCIE;
    }
    return true;
}

bool prj2_trigger_diag_start(uint32_t ticks)
{
    if (!ticks || ticks > UINT16_MAX || diag_on) return false;
    uint32_t p = irq_lock();
    RCC->APB2ENR |= RCC_APB2ENR_IOPBEN;
    RCC->APB1ENR |= RCC_APB1ENR_TIM4EN;
    (void)RCC->APB1ENR;
    /* PB7 floating input CNF=01 MODE=00. TIM4 not remapped. */
    GPIOB->CRL = (GPIOB->CRL & ~(0xfu << 28)) | (4u << 28);
    TIM4->CR1 = 0;
    TIM4->CR2 = 0;
    TIM4->SMCR = 0;
    TIM4->DIER = 0;
    TIM4->CCER = 0;
    TIM4->PSC = 0;
    TIM4->ARR = 0xffffu;
    TIM4->CCMR1 = (1u << 8); /* CC2S=01 direct TI2; no filter/prescale. */
    TIM4->EGR = TIM_EGR_UG;
    TIM4->SR = 0;
    TIM4->CNT = 0;
    nominal_period = ticks;
    have_capture = false;
    overcapture = 0;
    prj2_period_reset(&capture_stats);
    diag_on = true;
    NVIC_ClearPendingIRQ(TIM4_IRQn);
    NVIC_SetPriority(TIM4_IRQn, 1u);
    TIM4->CCER = TIM_CCER_CC2E;
    TIM4->DIER = TIM_DIER_CC2IE;
    NVIC_EnableIRQ(TIM4_IRQn);
    TIM4->CR1 = TIM_CR1_CEN;
    irq_unlock(p);
    return true;
}

void prj2_trigger_diag_irq_hook(void)
{
    uint32_t sr = TIM4->SR;
    if (!diag_on || !(sr & TIM_SR_CC2IF)) return;
    uint16_t now = (uint16_t)TIM4->CCR2; /* read clears CC2IF */
    /* Overcapture can occur between SR and CCR read; inspect it again.
     * Any such event invalidates the whole diagnostic, not just one sample. */
    if ((sr | TIM4->SR) & TIM_SR_CC2OF) {
        ++overcapture;
        TIM4->SR = ~TIM_SR_CC2OF; /* rc_w0: don't RMW other status flags */
        have_capture = false;
    } else if (have_capture) {
        prj2_period_add(&capture_stats, (uint16_t)(now - last_capture),
                         nominal_period);
    }
    last_capture = now;
    have_capture = true;
}

void prj2_trigger_diag_stop(void)
{
    uint32_t p = irq_lock();
    TIM4->CCER = 0; /* freeze capture input before draining pending event */
    prj2_trigger_diag_irq_hook();
    TIM4->DIER = 0;
    TIM4->CR1 = 0;
    NVIC_DisableIRQ(TIM4_IRQn);
    NVIC_ClearPendingIRQ(TIM4_IRQn);
    diag_on = false;
    irq_unlock(p);
}

prj2_trigger_diag_result_t prj2_trigger_diag_result(void)
{
    prj2_trigger_diag_result_t r = {capture_stats, overcapture,
                                   !diag_on && overcapture == 0 && capture_stats.n > 0 &&
                                   capture_stats.valid};
    return r;
}
