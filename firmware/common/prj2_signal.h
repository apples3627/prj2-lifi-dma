#ifndef PRJ2_SIGNAL_H
#define PRJ2_SIGNAL_H
#include <stdbool.h>
#include <stdint.h>
#define P2_OPTICAL_BYTES 35
#define P2_OPTICAL_CHIPS 568
void p2_optical_packet(uint8_t *out, uint16_t run, uint16_t epoch, uint32_t seq, uint8_t rate,
                       uint8_t flags, const uint8_t *payload);
void p2_optical_chips(const uint8_t *packet, uint16_t *out, uint16_t on);
void p2_prbs_payload(uint8_t *out, uint32_t seq);
typedef struct {
    uint64_t shift;
    uint32_t start;
    uint8_t bytes[29], used, bit, active, inverted;
} p2_bit_decoder_t;
/* BPW34 + MCP6022 TIA receiver front-end (see docs/WIRING.md).
 * Each Manchester bit contains one ON and one OFF chip, so the mean over an
 * even number of chips is the eye midpoint regardless of ambient light or the
 * TIA DC offset. The slicer compares a short boxcar (spc/4 samples) taken at
 * the centre of that window with the window mean, so linear ambient drift
 * (lamp flicker, hand shadows) cancels. The frame is reported from the centre
 * of the chip phases that decoded it instead of the earliest (edge) phase. */
#define P2_DEMOD_MEAN_CHIPS 4u
#define P2_DEMOD_HISTORY 128u /* 4 chips at 32 samples/chip, power of two */
#define P2_DEMOD_MIN_CONTRAST 40u
typedef struct {
    p2_bit_decoder_t states[64];
    uint8_t previous[32], initialized[32];
    uint32_t index, last_frame;
    uint16_t threshold, contrast;
    uint8_t samples_per_chip, box_length;
    bool have_frame, primed, was_active;
    uint16_t history[P2_DEMOD_HISTORY];
    uint32_t history_sum, box_sum;
    uint16_t history_pos;
    /* Completed phase decoders of the frame being collected. */
    uint8_t group[64], group_n;
    bool group_open;
    uint32_t group_first;
} p2_demod_t;
typedef void (*p2_demod_callback)(const uint8_t body[29], uint32_t first_sample,
                                  uint8_t samples_per_chip, bool inverted, void *context);
void p2_demod_init(p2_demod_t *d, uint8_t rate);
void p2_demod_samples(p2_demod_t *d, const uint16_t *p, uint16_t n, p2_demod_callback callback,
                      void *context);
void p2_fft256(const uint16_t *in, uint16_t *magnitude);
/* Aligned ON/OFF sample groups; SNR in milli-dB, false for clipping/poor counts. */
bool p2_ook_snr(const uint16_t *wave, uint32_t wave_start, const uint8_t *packet,
                uint32_t frame_start, uint32_t chip_q16, int32_t *snr_mdb);
#endif
