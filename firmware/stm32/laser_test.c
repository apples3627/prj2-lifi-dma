/* Standalone NODE1 PA6/D12 diagnostic, register-only, internal HSI 8MHz.
 * Disconnect the laser S lead for the first voltage test. PA6 is a logic
 * output, not a power supply. A verified driver is required for a load.
 * LD2 blinks continuously; PA6 blinks only while B1 is held after release.
 */
#include "stm32f1xx.h"

extern uint32_t _estack, _sidata, _sdata, _edata, _sbss, _ebss;
static void test_main(void);

static void fault(void) {
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN;
    GPIOA->BRR = 1u << 6;
    __disable_irq();
    for (;;) {
    }
}

void Reset_Handler(void) {
    uint32_t *source = &_sidata;
    for (uint32_t *p = &_sdata; p < &_edata; ++p)
        *p = *source++;
    for (uint32_t *p = &_sbss; p < &_ebss; ++p)
        *p = 0;
    test_main();
    fault();
}

typedef void (*handler)(void);
__attribute__((section(".isr_vector"), used)) const handler test_vectors[59] = {
    [0] = (handler)&_estack, [1] = Reset_Handler, [2] = fault, [3] = fault,
    [4] = fault, [5] = fault, [6] = fault, [11] = fault, [12] = fault,
    [14] = fault, [15] = fault,
};

static void test_main(void) {
    __disable_irq(); /* SysTick is polled; peripheral interrupts are not used. */
    RCC->CR |= RCC_CR_HSION;
    while (!(RCC->CR & RCC_CR_HSIRDY)) {
    }
    RCC->CFGR &= ~RCC_CFGR_SW;
    while (RCC->CFGR & RCC_CFGR_SWS) {
    }
    RCC->CFGR = 0; /* HSI, AHB/APB divide by one. */
    RCC->CR &= ~(RCC_CR_PLLON | RCC_CR_HSEON);
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_IOPCEN;
    (void)RCC->APB2ENR;
    GPIOA->BRR = (1u << 5) | (1u << 6);
    GPIOA->CRL = (GPIOA->CRL & ~((15u << 20) | (15u << 24))) |
                 (2u << 20) | (2u << 24); /* 2MHz push-pull PA5/PA6. */
    GPIOC->BSRR = 1u << 13;
    GPIOC->CRH = (GPIOC->CRH & ~(15u << 20)) | (8u << 20); /* PC13 pull-up. */
    SysTick->CTRL = 0;
    SysTick->LOAD = 7999;
    SysTick->VAL = 0;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_ENABLE_Msk;

    uint32_t ms = 0, changed = 0;
    uint8_t previous = 0, stable = 0, armed = 0;
    for (;;) {
        uint8_t pressed = !(GPIOC->IDR & (1u << 13));
        if (!pressed)
            GPIOA->BRR = 1u << 6; /* Immediate OFF on release. */
        if (!(SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk))
            continue;
        ++ms;
        if (pressed != previous) {
            previous = pressed;
            changed = ms;
        }
        if ((uint32_t)(ms - changed) >= 30u) {
            stable = pressed;
            if (!pressed)
                armed = 1;
        }
        uint8_t high = (ms / 500u) & 1u;
        GPIOA->BSRR = high ? (1u << 5) : (1u << 21);
        GPIOA->BSRR = (armed && pressed && stable && high) ? (1u << 6) : (1u << 22);
    }
}
