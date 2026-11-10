#ifndef STM32F103_PROBE_H
#define STM32F103_PROBE_H

#include "prj2_metrics.h"

/* ONLY measurement support, not a board application or a startup file.
 * Build with -DSTM32F103xB and official CMSIS core + STM32F1 device headers.
 * Preconditions: HCLK/APB timers=72MHz, ADC clock=12MHz, no competing owner.
 */
typedef struct {
    uint32_t ms, cycles, idle_loops, trigger_count;
    bool counter_valid;
} prj2_probe_snapshot_t;

/* Exclusive ownership: resets/reconfigures SysTick and DWT CYCCNT.
 * Call once at startup before any application timing uses either counter. */
bool prj2_probe_init(uint32_t core_hz);
void prj2_probe_idle_once(void); /* same noinline call in calibration and A/B */
void prj2_probe_systick_hook(void); /* call once from real SysTick_Handler */
prj2_probe_snapshot_t prj2_probe_snapshot(void);

/* RX only: TIM2 consumes TIM3 TRGO via ITR2, not a CPU sample counter.
 * Call after all TIM3 UG initialization, with TIM3 stopped.
 * Occupies TIM2; other nodes must use their own trigger count source. */
void prj2_rx_trigger_counter_start(void);
void prj2_rx_trigger_counter_stop(void); /* first stop producer and drain ADC */

/* Quiesced ADC1 only. Caller stops external timer, disables EXTTRIG, waits for
 * final conversion, drains DR, services pending HT/TC, masks IRQs, clears NVIC
 * pending, then calls this. Does not calibrate/start ADC or enable NVIC.
 * count must be even; buffer must outlive DMA and be 2-byte aligned.
 * bool return rejects bad args or an active TIM3 RX trigger.
 * This helper is for RX, not TX multi-channel scan initialization. */
bool prj2_rx_adc_mover_config(prj2_mode_t mode, volatile uint16_t *buffer,
                              uint16_t count);

/* Diagnostic only: TIM3_CH1 PA6 -> PB7 TIM4_CH2 jumper required.
 * Captures EVERY rising trigger edge at 72MHz; capture ISR overhead is high.
 * Exclude diagnostic phase from normal CPU A/B windows.
 * Does not use a DMA channel. Input time is latched in CCR2 by hardware.
 * No proof of absolute oscillator jitter or ADC sample/hold aperture jitter.
 * Caller must first configure TIM3_CH1 PA6 AF push-pull, PWM rising edge
 * aligned to update/TRGO, at steady state. No TIM3 remap or TIM4 remap.
 * Timer/TIM4 IRQ exclusively owned by this module during diagnostic.
 * Rejects zero/>65535 ticks and an already-running diagnostic. */
bool prj2_trigger_diag_start(uint32_t nominal_ticks);
void prj2_trigger_diag_irq_hook(void); /* call from real TIM4_IRQHandler */
void prj2_trigger_diag_stop(void);
typedef struct {
    prj2_period_stats_t periods;
    uint32_t overcapture_events;
    bool valid;
} prj2_trigger_diag_result_t;
prj2_trigger_diag_result_t prj2_trigger_diag_result(void); /* after stop */

#endif
