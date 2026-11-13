/* Single-board sensor diagnostic over USART2 TX (PA2, ST-LINK VCP). */
#include "stm32f1xx.h"
#include <stdbool.h>

#if NODE == 1
static const uint8_t channels[] = {0, 1, 10};
static const char columns[] = "ms,vrx,vry,temp,sw,pa6\r\n";
#elif NODE == 2
static const uint8_t channels[] = {0};
static const char columns[] = "ms,flame_ao,min,max,span,samples\r\n";
#elif NODE == 3
static const uint8_t channels[] = {0};
static const char columns[] = "ms,light_ao,min,max,span,samples\r\n";
#else
#error NODE must be 1, 2 or 3
#endif

extern uint32_t _estack, _sidata, _sdata, _edata, _sbss, _ebss;
static volatile uint32_t milliseconds;
#if NODE == 1
static volatile bool laser_high;
#endif

static void fault(void) {
    __disable_irq();
#if NODE == 1
    GPIOA->BRR = 1u << 6;
#endif
    for (;;)
        __WFI();
}

static void tick(void) {
    uint32_t now = ++milliseconds;
#if NODE == 1
    static uint8_t held_ms, released_ms;
    static bool armed;
    if (GPIOC->IDR & (1u << 13)) {
        held_ms = 0;
        if (released_ms < 30)
            released_ms++;
        if (released_ms == 30)
            armed = true;
    } else {
        released_ms = 0;
        if (held_ms < 30)
            held_ms++;
    }
    laser_high = armed && held_ms == 30 && (now / 500u & 1u);
    GPIOA->BSRR = laser_high ? (1u << 6) : (1u << 22);
    GPIOA->BSRR = now / 500u & 1u ? (1u << 5) : (1u << 21);
#else
    (void)now;
#endif
}

static void wait_set(volatile uint32_t *reg, uint32_t mask) {
    for (unsigned n = 0; n < 100000u; n++)
        if (*reg & mask)
            return;
    fault();
}

static void wait_clear(volatile uint32_t *reg, uint32_t mask) {
    for (unsigned n = 0; n < 100000u; n++)
        if (!(*reg & mask))
            return;
    fault();
}

static void put_char(char value) {
    wait_set(&USART2->SR, USART_SR_TXE);
    USART2->DR = (uint8_t)value;
#if NODE == 3
    wait_set(&USART1->SR, USART_SR_TXE);
    USART1->DR = (uint8_t)value;
#endif
}

static void put_string(const char *text) {
    while (*text)
        put_char(*text++);
}

static void put_number(uint32_t value) {
    char digits[10];
    unsigned count = 0;
    do {
        digits[count++] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value);
    while (count)
        put_char(digits[--count]);
}

static uint16_t sample(uint8_t channel) {
    ADC1->SQR3 = channel;
    ADC1->CR2 |= ADC_CR2_SWSTART;
    wait_set(&ADC1->SR, ADC_SR_EOC);
    return (uint16_t)ADC1->DR;
}

static void init(void) {
    RCC->CR |= RCC_CR_HSION;
    wait_set(&RCC->CR, RCC_CR_HSIRDY);
    RCC->CFGR &= ~RCC_CFGR_SW;
    wait_clear(&RCC->CFGR, RCC_CFGR_SWS);
    RCC->CFGR = 0; /* HSI 8 MHz, ADC clock 4 MHz. */
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_IOPCEN | RCC_APB2ENR_ADC1EN;
    RCC->APB1ENR |= RCC_APB1ENR_USART2EN;
    (void)RCC->APB1ENR;

    /* PA0/PA1 analog, PA2 USART2_TX. The diagnostic only transmits. */
    GPIOA->CRL = (GPIOA->CRL & ~0xfffu) | (10u << 8);
#if NODE == 1
    GPIOA->BRR = (1u << 5) | (1u << 6);
    GPIOA->CRL = (GPIOA->CRL & ~((15u << 20) | (15u << 24))) |
                 (2u << 20) | (2u << 24);
    GPIOC->BSRR = (1u << 1) | (1u << 13);
    GPIOC->CRL = (GPIOC->CRL & ~0xffu) | (8u << 4); /* PC0 analog, PC1 pull-up. */
    GPIOC->CRH = (GPIOC->CRH & ~(15u << 20)) | (8u << 20); /* B1 pull-up. */
#endif
    USART2->BRR = 69; /* 8 MHz / 115200 rounded. */
    USART2->CR1 = USART_CR1_UE | USART_CR1_TE;
#if NODE == 3
    /* Alternate TX for boards with the ST-LINK VCP bridge disconnected. */
    RCC->APB2ENR |= RCC_APB2ENR_USART1EN;
    (void)RCC->APB2ENR;
    GPIOA->CRH = (GPIOA->CRH & ~(15u << 4)) | (10u << 4);
    USART1->BRR = 69;
    USART1->CR1 = USART_CR1_UE | USART_CR1_TE;
#endif
    SysTick->LOAD = 7999;
    SysTick->VAL = 0;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_TICKINT_Msk |
                    SysTick_CTRL_ENABLE_Msk;
    __enable_irq();

    ADC1->SMPR1 = 6u;
    ADC1->SMPR2 = 6u | (6u << 3); /* 71.5 cycles for PA0, PA1 and PC0. */
    ADC1->CR2 = ADC_CR2_ADON | ADC_CR2_EXTSEL | ADC_CR2_EXTTRIG;
    uint32_t start = milliseconds;
    while (milliseconds == start) {
    }
    ADC1->CR2 |= ADC_CR2_RSTCAL;
    wait_clear(&ADC1->CR2, ADC_CR2_RSTCAL);
    ADC1->CR2 |= ADC_CR2_CAL;
    wait_clear(&ADC1->CR2, ADC_CR2_CAL);
}

void Reset_Handler(void) {
    uint32_t *source = &_sidata;
    for (uint32_t *p = &_sdata; p < &_edata; ++p)
        *p = *source++;
    for (uint32_t *p = &_sbss; p < &_ebss; ++p)
        *p = 0;
    init();
    put_string("PRJ2 temp test node ");
    put_number(NODE);
    put_string("\r\n");
    uint32_t last = milliseconds, rows = 0;
    uint32_t minimum = 4095, maximum = 0, count = 0;
    for (;;) {
        uint16_t values[sizeof channels];
        for (unsigned i = 0; i < sizeof channels; i++)
            values[i] = sample(channels[i]);
        if (values[0] < minimum)
            minimum = values[0];
        if (values[0] > maximum)
            maximum = values[0];
        count++;
        uint32_t now = milliseconds;
        if (now - last < 100u)
            continue;
        last = now;
        if (rows++ % 20u == 0)
            put_string(columns);
        put_number(now);
        for (unsigned i = 0; i < sizeof channels; i++) {
            put_char(',');
            put_number(values[i]);
        }
#if NODE == 1
        put_char(',');
        put_number(!(GPIOC->IDR & (1u << 1)));
        put_char(',');
        put_number(laser_high);
#else
        put_char(',');
        put_number(minimum);
        put_char(',');
        put_number(maximum);
        put_char(',');
        put_number(maximum - minimum);
        put_char(',');
        put_number(count);
#endif
        put_string("\r\n");
        minimum = 4095;
        maximum = count = 0;
    }
}

typedef void (*handler)(void);
__attribute__((section(".isr_vector"), used)) const handler vectors[59] = {
    [0] = (handler)&_estack, [1] = Reset_Handler, [2] = fault, [3] = fault,
    [4] = fault, [5] = fault, [6] = fault, [11] = fault, [12] = fault,
    [14] = fault, [15] = tick,
};
