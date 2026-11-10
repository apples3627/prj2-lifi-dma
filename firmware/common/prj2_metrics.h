#ifndef PRJ2_METRICS_H
#define PRJ2_METRICS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { PRJ2_IRQ = 0, PRJ2_DMA = 1 } prj2_mode_t;

/* Functions are single-owner. Snapshot shared ISR counters atomically first. */
typedef struct { uint32_t idle_loops, elapsed_cycles; } prj2_cpu_window_t;
typedef struct { bool valid; uint16_t busy_permille; } prj2_cpu_result_t;
prj2_cpu_result_t prj2_cpu_estimate(prj2_cpu_window_t baseline,
                                     prj2_cpu_window_t measured);

/* Integer sufficient statistics; host calculates sqrt and units.
 * Up to 64000 periods/window, period<=65535 and 1<=nominal<=65535 ticks.
 * Invalid input/overflow budget sets valid=false (sticky until reset). */
typedef struct {
    uint32_t n;
    int32_t min_error, max_error;
    int64_t sum_error;
    uint64_t sum_error_sq;
    bool valid;
} prj2_period_stats_t;
void prj2_period_reset(prj2_period_stats_t *s);
void prj2_period_add(prj2_period_stats_t *s, uint32_t period_ticks,
                     uint32_t nominal_ticks);

typedef struct {
    bool valid;
    uint32_t expected, retrieved, consumed;
    uint32_t acquisition_missing, consumer_missing;
} prj2_sample_loss_t;
/* Same completed trigger interval; drained ADC; no incomplete final sample. */
prj2_sample_loss_t prj2_sample_loss(uint32_t expected, uint32_t retrieved,
                                  uint32_t consumed, bool count_trustworthy);

typedef struct {
    uint16_t capacity, remaining;
    uint32_t last_cycles, total, max_poll_cycles;
    bool valid;
} prj2_dma_cursor_t;
/* RX single ADC, constant Fs. Max observation gap must be shorter than a
 * complete circular lap, with one-sample margin. Never infer laps from HT/TC.
 * CNDTR and cycles must be sampled together by a single owner; no IRQ nesting.
 * Reset total every window/epoch so total cannot wrap. */
bool prj2_dma_cursor_init(prj2_dma_cursor_t *s, uint16_t capacity,
                           uint16_t remaining, uint32_t now_cycles,
                           uint32_t cycles_per_sample);
void prj2_dma_cursor_observe(prj2_dma_cursor_t *s, uint16_t remaining,
                             uint32_t now_cycles);

typedef struct {
    uint32_t next;
    uint64_t accepted, gaps, old_or_duplicate;
} prj2_seq_t;
/* Ordered link only, <2^31 outstanding sequence numbers, reset each epoch. */
void prj2_seq_reset(prj2_seq_t *s, uint32_t first_expected);
bool prj2_seq_accept(prj2_seq_t *s, uint32_t seq);

typedef struct {
    uint64_t compared_bits, error_bits;
    uint32_t aligned_frames, aligned_crc_bad, unaligned_frames;
} prj2_ber_t;
void prj2_ber_reset(prj2_ber_t *s);
/* Caller resolves run/epoch/optical_seq and equal length before aligned=true.
 * Missing frames are counted at TX_DONE/deadline, never passed as zero bytes.
 * Call once per optical frame after de-duplication. CRC-bad payloads count. */
void prj2_ber_add(prj2_ber_t *s, const uint8_t *expected, const uint8_t *received,
                  size_t n, bool aligned, bool crc_ok);

uint8_t prj2_crc8(const uint8_t *data, size_t n);
uint16_t prj2_crc16(const uint8_t *data, size_t n);

#endif
