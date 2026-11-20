#include <stddef.h>
#include <stdint.h>
extern uint32_t _estack, _sidata, _sdata, _edata, _sbss, _ebss;
extern int main(void);
void Default_Handler(void) {
    for (;;)
        __asm volatile("wfi");
}
void Reset_Handler(void) {
    uint32_t *s = &_sidata, *d = &_sdata;
    while (d < &_edata)
        *d++ = *s++;
    for (d = &_sbss; d < &_ebss;)
        *d++ = 0;
    main();
    for (;;)
        ;
}
#define WEAK(x) void x(void) __attribute__((weak, alias("Default_Handler")))
WEAK(NMI_Handler);
WEAK(HardFault_Handler);
WEAK(MemManage_Handler);
WEAK(BusFault_Handler);
WEAK(UsageFault_Handler);
WEAK(SVC_Handler);
WEAK(DebugMon_Handler);
WEAK(PendSV_Handler);
extern void SysTick_Handler(void), DMA1_Channel1_IRQHandler(void), DMA1_Channel2_IRQHandler(void),
    DMA1_Channel3_IRQHandler(void), DMA1_Channel4_IRQHandler(void), DMA1_Channel5_IRQHandler(void),
    DMA1_Channel6_IRQHandler(void), DMA1_Channel7_IRQHandler(void), ADC1_2_IRQHandler(void),
    TIM3_IRQHandler(void), TIM4_IRQHandler(void), SPI1_IRQHandler(void), USART1_IRQHandler(void),
    USART3_IRQHandler(void), TIM1_UP_IRQHandler(void);
typedef void (*handler)(void);
__attribute__((section(".isr_vector"), used)) const handler vectors[] = {(handler)&_estack,
                                                                         Reset_Handler,
                                                                         NMI_Handler,
                                                                         HardFault_Handler,
                                                                         MemManage_Handler,
                                                                         BusFault_Handler,
                                                                         UsageFault_Handler,
                                                                         0,
                                                                         0,
                                                                         0,
                                                                         0,
                                                                         SVC_Handler,
                                                                         DebugMon_Handler,
                                                                         0,
                                                                         PendSV_Handler,
                                                                         SysTick_Handler,
                                                                         Default_Handler,
                                                                         Default_Handler,
                                                                         Default_Handler,
                                                                         Default_Handler,
                                                                         Default_Handler,
                                                                         Default_Handler,
                                                                         Default_Handler,
                                                                         Default_Handler,
                                                                         Default_Handler,
                                                                         Default_Handler,
                                                                         Default_Handler,
                                                                         DMA1_Channel1_IRQHandler,
                                                                         DMA1_Channel2_IRQHandler,
                                                                         DMA1_Channel3_IRQHandler,
                                                                         DMA1_Channel4_IRQHandler,
                                                                         DMA1_Channel5_IRQHandler,
                                                                         DMA1_Channel6_IRQHandler,
                                                                         DMA1_Channel7_IRQHandler,
                                                                         ADC1_2_IRQHandler,
                                                                         Default_Handler,
                                                                         Default_Handler,
                                                                         Default_Handler,
                                                                         Default_Handler,
                                                                         Default_Handler,
                                                                         Default_Handler,
                                                                         TIM1_UP_IRQHandler,
                                                                         Default_Handler,
                                                                         Default_Handler,
                                                                         Default_Handler,
                                                                         TIM3_IRQHandler,
                                                                         TIM4_IRQHandler,
                                                                         Default_Handler,
                                                                         Default_Handler,
                                                                         Default_Handler,
                                                                         Default_Handler,
                                                                         SPI1_IRQHandler,
                                                                         Default_Handler,
                                                                         USART1_IRQHandler,
                                                                         Default_Handler,
                                                                         USART3_IRQHandler,
                                                                         Default_Handler,
                                                                         Default_Handler,
                                                                         Default_Handler};
void *memcpy(void *d, const void *s, size_t n) {
    unsigned char *a = d;
    const unsigned char *b = s;
    while (n--)
        *a++ = *b++;
    return d;
}
void *memset(void *d, int c, size_t n) {
    unsigned char *a = d;
    while (n--)
        *a++ = (unsigned char)c;
    return d;
}
