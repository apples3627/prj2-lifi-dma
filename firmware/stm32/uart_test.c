/* Test one production UART link using the production clock and frame codec. */
#include "prj2_protocol.h"
#include "stm32f1xx.h"

#if (UART_TEST_PEER != 1 && UART_TEST_PEER != 2) || (NODE != 3 && NODE != UART_TEST_PEER)
#error Select node 1 or 2 and the matching peer for node 3
#endif
#if UART_TEST_BAUD != 1000000 && UART_TEST_BAUD != 115200
#error Unsupported UART test baud rate
#endif

enum { REQUEST = 0x70, REPLY, CONFIRM, TEST_RUN = 0x7455 };
#if NODE == 3 && UART_TEST_PEER == 1
#define LINK_UART USART2
#define LINK_CLOCK 36000000u
#else
#define LINK_UART USART1
#define LINK_CLOCK 72000000u
#endif

extern uint32_t _estack, _sidata, _sdata, _edata, _sbss, _ebss;
static volatile uint32_t milliseconds;
static p2_parser_t parser;

static void tick(void) { milliseconds++; }

static void led(bool on) { GPIOA->BSRR = on ? (1u << 5) : (1u << 21); }

static void fault(void) {
    __disable_irq();
    for (;;) {
        led(true);
        for (volatile unsigned i = 0; i < 50000u; i++) {
        }
        led(false);
        for (volatile unsigned i = 0; i < 50000u; i++) {
        }
    }
}

static void clock_wait(volatile uint32_t *reg, uint32_t mask, uint32_t expected) {
    for (unsigned i = 0; i < 2000000u; i++)
        if ((*reg & mask) == expected)
            return;
    fault();
}

static void init(void) {
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_IOPBEN;
    (void)RCC->APB2ENR;
#if NODE == 3
    /* Keep the attached Uno deselected while PA5 serves as LD2. */
    GPIOB->BSRR = 1u << 6;
    GPIOB->CRL = (GPIOB->CRL & ~(15u << 24)) | (2u << 24);
#elif NODE == 1
    GPIOA->BRR = 1u << 6;
    GPIOA->CRL = (GPIOA->CRL & ~(15u << 24)) | (2u << 24);
#endif
    GPIOA->BRR = 1u << 5;
    GPIOA->CRL = (GPIOA->CRL & ~(15u << 20)) | (2u << 20);

    RCC->CR |= RCC_CR_HSEBYP | RCC_CR_HSEON;
    clock_wait(&RCC->CR, RCC_CR_HSERDY, RCC_CR_HSERDY);
    FLASH->ACR = FLASH_ACR_PRFTBE | FLASH_ACR_LATENCY_2;
    RCC->CFGR = (4u << 8) | (2u << 14) | RCC_CFGR_PLLSRC | (7u << 18);
    RCC->CR |= RCC_CR_PLLON;
    clock_wait(&RCC->CR, RCC_CR_PLLRDY, RCC_CR_PLLRDY);
    RCC->CFGR |= RCC_CFGR_SW_PLL;
    clock_wait(&RCC->CFGR, RCC_CFGR_SWS, RCC_CFGR_SWS_PLL);

#if NODE == 3 && UART_TEST_PEER == 1
    RCC->APB1ENR |= RCC_APB1ENR_USART2EN;
    (void)RCC->APB1ENR;
    GPIOA->CRL = (GPIOA->CRL & ~((15u << 8) | (15u << 12))) | (11u << 8) | (4u << 12);
#else
    RCC->APB2ENR |= RCC_APB2ENR_USART1EN;
    (void)RCC->APB2ENR;
    GPIOA->CRH = (GPIOA->CRH & ~((15u << 4) | (15u << 8))) | (11u << 4) | (4u << 8);
#endif
    LINK_UART->BRR = (LINK_CLOCK + UART_TEST_BAUD / 2u) / UART_TEST_BAUD;
    LINK_UART->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE;
    SysTick->LOAD = 71999;
    SysTick->VAL = 0;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_TICKINT_Msk | SysTick_CTRL_ENABLE_Msk;
}

static void send(uint8_t type, uint32_t sequence) {
    static p2_frame_t frame = {.source = NODE, .run = TEST_RUN};
    frame.type = type;
    frame.seq = sequence;
    uint8_t wire[P2_CELL];
    size_t count = p2_encode(&frame, wire);
    for (size_t i = 0; i < count; i++) {
        clock_wait(&LINK_UART->SR, USART_SR_TXE, USART_SR_TXE);
        LINK_UART->DR = wire[i];
    }
}

void Reset_Handler(void) {
    uint32_t *source = &_sidata;
    for (uint32_t *p = &_sdata; p < &_edata; ++p)
        *p = *source++;
    for (uint32_t *p = &_sbss; p < &_ebss; ++p)
        *p = 0;
    init();

    uint32_t sequence = 0, last_rx = 0, last_ok = 0;
    bool seen = false, confirmed = false, waiting = false;
#if NODE != 3
    uint32_t last_send = 0;
#endif
    for (;;) {
        uint32_t now = milliseconds;
#if NODE != 3
        if (now - last_send >= 250u) {
            last_send = now;
            waiting = true;
            send(REQUEST, ++sequence);
        }
#endif
        uint32_t sr = LINK_UART->SR;
        if (sr & (USART_SR_ORE | USART_SR_FE | USART_SR_NE | USART_SR_PE)) {
            (void)LINK_UART->DR;
            parser.used = 0;
            parser.dropping = true;
        } else if (sr & USART_SR_RXNE) {
            p2_frame_t frame;
            if (p2_feed(&parser, (uint8_t)LINK_UART->DR, &frame) && frame.run == TEST_RUN &&
                frame.length == 0 && frame.source == (NODE == 3 ? UART_TEST_PEER : 3)) {
#if NODE == 3
                if (frame.type == REQUEST) {
                    last_rx = now;
                    seen = waiting = true;
                    sequence = frame.seq;
                    send(REPLY, sequence);
                } else if (frame.type == CONFIRM && waiting && frame.seq == sequence) {
                    last_ok = now;
                    confirmed = true;
                    waiting = false;
                }
#else
                if (frame.type == REPLY && waiting && frame.seq == sequence) {
                    last_rx = last_ok = now;
                    seen = confirmed = true;
                    waiting = false;
                    send(CONFIRM, sequence);
                }
#endif
            }
        }
        bool live = confirmed && now - last_ok < 1000u;
        bool rx_recent = seen && now - last_rx < 1000u;
        uint32_t phase = now % 1000u;
        led(live || phase < 100u || (rx_recent && phase >= 200u && phase < 300u));
    }
}

typedef void (*handler)(void);
__attribute__((section(".isr_vector"), used)) const handler vectors[59] = {
    [0] = (handler)&_estack, [1] = Reset_Handler, [2] = fault, [3] = fault,
    [4] = fault, [5] = fault, [6] = fault, [11] = fault, [12] = fault,
    [14] = fault, [15] = tick,
};
