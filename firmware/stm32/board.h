#ifndef P2_BOARD_H
#define P2_BOARD_H
#include "prj2_protocol.h"
#include "stm32f103_probe.h"
#include "stm32f1xx.h"
#define ADC_COUNT 512u
/* Two-way speed build: #1 also receives the rear car's laser on PA4 (A2).
 * ADC1 (PA4, receiver) and ADC2 (PA0, slider) run in regular simultaneous
 * mode at 64 kS/s; adc_half() returns PA4 and leaves the PA0 sum here. */
#if NODE == 1 && defined(PRJ2_TX_SPEED)
#define P2_DUAL_RX 1
extern uint32_t adc_aux_sum;
#endif
#define UART_QUEUE 8u
extern volatile uint32_t board_ms, adc_irq_total, adc_consumed, adc_overwrite, dma_errors,
    uart_errors, protocol_errors, transport_gaps;
extern volatile uint16_t adc_samples[ADC_COUNT];
extern uint8_t board_mode;
extern bool quiet_calibration;
bool board_init(void);
void board_poll(void);
void board_delay_us(uint32_t us);
void gpio_config(GPIO_TypeDef *g, unsigned pin, unsigned config);
bool uart_send(unsigned link, const p2_frame_t *f);
bool uart_receive(unsigned link, p2_frame_t *f);
bool uart_idle(void);
unsigned uart_free(unsigned link);
void uart_mode(uint8_t mode);
bool gateway_send(const p2_frame_t *f);
bool gateway_receive(p2_frame_t *f);
void gateway_poll(void);
bool gateway_idle(void);
void gateway_mode(uint8_t mode);
void adc_start(uint8_t mode);
void adc_stop(void);
bool adc_half(uint16_t *out, uint32_t *first);
uint32_t adc_retrieved(void);
uint32_t adc_expected(void);
bool adc_counts_valid(void);
bool adc_report_ready(void);
void optical_start(const uint8_t *packet, uint8_t rate);
bool optical_busy(void);
void optical_stop(void);
void board_error(uint32_t reason);
#endif
