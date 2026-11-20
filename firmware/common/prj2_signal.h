#ifndef PRJ2_SIGNAL_H
#define PRJ2_SIGNAL_H
#include <stdbool.h>
#include <stdint.h>
#define P2_OPTICAL_BYTES 35
/* NRZ OOK: one laser chip per bit (ON = 1, OFF = 0), 280 data bits plus 8
 * dark guard chips. 1/2/4 kbit/s = 64/32/16 samples per bit at 64 kS/s. */
#define P2_OPTICAL_CHIPS 288
void p2_optical_packet(uint8_t *out, uint16_t run, uint16_t epoch, uint32_t seq, uint8_t rate,
                       uint8_t flags, const uint8_t *payload);
/* Line bits as transmitted: preamble/sync as is, the 29-byte body XORed with
 * PN9 so long runs of 0 or 1 in the payload stay short on the air. */
void p2_optical_chips(const uint8_t *packet, uint16_t *out, uint16_t on);
uint8_t p2_optical_line_bit(const uint8_t *packet, unsigned bit);
void p2_whiten(uint8_t *body29);
void p2_prbs_payload(uint8_t *out, uint32_t seq);
typedef struct {
    uint64_t shift;
    uint32_t start;
    uint8_t bytes[29], used, bit, active, inverted;
} p2_bit_decoder_t;
/* BPW34 + MCP6022 TIA receiver front-end (see docs/WIRING.md).
 * NRZ has no per-bit DC balance, so the slicer threshold is the mean over
 * 16 bits of whitened line data, taken around the decision point: a short
 * boxcar (spc/4 samples) at the centre of that window is compared with the
 * window mean, which also cancels linear ambient drift. One decoder per
 * sampling phase; the frame is reported from the centre of the phases that
 * decoded it. */
#ifndef P2_DEMOD_MEAN_BITS
#define P2_DEMOD_MEAN_BITS 16u
#endif
#define P2_DEMOD_HISTORY 1024u /* 16 bits at 64 samples/bit, power of two */
/* Minimum ADC swing (max-min of a 256-sample block) treated as a laser
 * signal. A laser aimed at the BPW34 swings ~1000-1500 counts; scattered
 * light or electrical coupling stays below ~100, so 150 keeps a blocked beam
 * from leaking frames. Override with RX_MIN_CONTRAST=... on the build. */
#ifndef P2_DEMOD_MIN_CONTRAST
#define P2_DEMOD_MIN_CONTRAST 150u
#endif
typedef struct {
    p2_bit_decoder_t states[64];
    uint32_t index, last_frame;
    uint16_t threshold, contrast;
    uint8_t samples_per_chip, box_length; /* samples per bit, boxcar length */
    bool have_frame, primed;
    uint8_t active_history; /* contrast gate of the last blocks, bit0 newest */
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
