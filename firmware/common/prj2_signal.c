#include "prj2_signal.h"
#include "prj2_metrics.h"
#include "prj2_protocol.h"

void p2_optical_packet(uint8_t *p, uint16_t run, uint16_t epoch, uint32_t seq, uint8_t rate,
                       uint8_t flags, const uint8_t *payload) {
    for (unsigned i = 0; i < 4; i++)
        p[i] = 0x55;
    p[4] = 0xd3;
    p[5] = 0x91;
    p[6] = 1;
    p[7] = flags;
    p2_put16(p + 8, run);
    p2_put16(p + 10, epoch);
    p2_put32(p + 12, seq);
    p[16] = rate;
    p[17] = 16;
    for (unsigned i = 0; i < 16; i++)
        p[18 + i] = payload[i];
    p[34] = prj2_crc8(p + 6, 28);
}
/* PN9 (x^9 + x^5 + 1, seed 0x1FF) byte stream, the CC1101 data whitening. */
static const uint8_t pn9[29] = {0xff, 0xe1, 0x1d, 0x9a, 0xed, 0x85, 0x33, 0x24, 0xea, 0x7a,
                                0xd2, 0x39, 0x70, 0x97, 0x57, 0x0a, 0x54, 0x7d, 0x2d, 0xd8,
                                0x6d, 0x0d, 0xba, 0x8f, 0x67, 0x59, 0xc7, 0xa2, 0xbf};
void p2_whiten(uint8_t *body) {
    for (unsigned i = 0; i < 29; i++)
        body[i] ^= pn9[i];
}
uint8_t p2_optical_line_bit(const uint8_t *p, unsigned bit) {
    unsigned byte = bit / 8u;
    uint8_t v = p[byte];
    if (byte >= 6u)
        v ^= pn9[byte - 6u];
    return (uint8_t)((v >> (7u - bit % 8u)) & 1u);
}
void p2_optical_chips(const uint8_t *p, uint16_t *out, uint16_t on) {
    unsigned j = 0;
    for (; j < P2_OPTICAL_BYTES * 8u; j++)
        out[j] = p2_optical_line_bit(p, j) ? on : 0;
    while (j < P2_OPTICAL_CHIPS)
        out[j++] = 0;
}
void p2_prbs_payload(uint8_t *p, uint32_t seq) {
    uint32_t x = seq ^ 0x9e3779b9u;
    for (unsigned i = 0; i < 16; i++) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        p[i] = (uint8_t)x;
    }
}
void p2_demod_init(p2_demod_t *d, uint8_t rate) {
    *d = (p2_demod_t){0};
    d->samples_per_chip = (uint8_t)(64u >> (rate > 2 ? 0 : rate));
    d->box_length = (uint8_t)(d->samples_per_chip / 4u);
    d->threshold = 2048;
}
static unsigned demod_window(const p2_demod_t *d) {
    return P2_DEMOD_MEAN_BITS * d->samples_per_chip;
}
/* Samples between the newest one and the newest sample of the boxcar. */
static unsigned demod_delay(const p2_demod_t *d) {
    return demod_window(d) / 2u - d->box_length / 2u;
}
static void demod_prime(p2_demod_t *d, uint16_t v) {
    unsigned window = demod_window(d);
    for (unsigned i = 0; i < window; i++)
        d->history[i] = v;
    d->history_sum = (uint32_t)v * window;
    d->box_sum = (uint32_t)v * d->box_length;
    d->history_pos = 0;
    d->primed = true;
}
static bool demod_crc_ok(const p2_bit_decoder_t *s) { return prj2_crc8(s->bytes, 28) == s->bytes[28]; }
/* All phases of one frame complete within one bit period. Report the centre
 * phase of the CRC-valid run (or of all phases when none passed), so the
 * decision is taken away from bit edges. */
static void demod_emit(p2_demod_t *d, p2_demod_callback cb, void *ctx) {
    uint8_t chosen[64];
    unsigned n = 0;
    for (unsigned i = 0; i < d->group_n; i++)
        if (demod_crc_ok(&d->states[d->group[i]]))
            chosen[n++] = d->group[i];
    if (!n)
        for (unsigned i = 0; i < d->group_n; i++)
            chosen[n++] = d->group[i];
    d->group_open = false;
    d->group_n = 0;
    const p2_bit_decoder_t *centre = &d->states[chosen[n / 2]];
    uint32_t first = d->states[chosen[0]].start, last = d->states[chosen[n - 1]].start;
    /* Without noise the usable phases span [L/2, spc-1] after bit start,
     * where L is the boxcar length. */
    uint32_t start = first + (last - first) / 2u - demod_delay(d) -
                     (d->box_length / 2u + d->samples_per_chip - 1u) / 2u;
    if (!d->have_frame || (uint32_t)(start - d->last_frame) > 4u * d->samples_per_chip) {
        d->last_frame = start;
        d->have_frame = true;
        cb(centre->bytes, start, d->samples_per_chip, centre->inverted, ctx);
    }
}
void p2_demod_samples(p2_demod_t *d, const uint16_t *p, uint16_t n, p2_demod_callback cb,
                      void *ctx) {
    uint16_t low = 4095, high = 0;
    for (unsigned i = 0; i < n; i++) {
        if (p[i] < low)
            low = p[i];
        if (p[i] > high)
            high = p[i];
    }
    d->contrast = n ? (uint16_t)(high - low) : 0;
    /* Dark or steady blocks carry no OOK edges; keep the slicer quiet. The
     * slicer lags by half the mean window (up to 504 samples, two 256-sample
     * blocks), so the two previous blocks count too. */
    bool now_active = d->contrast >= P2_DEMOD_MIN_CONTRAST;
    d->active_history = (uint8_t)((d->active_history << 1) | (now_active ? 1u : 0u));
    bool active = (d->active_history & 7u) != 0; /* this block and the two before */
    if (n && !d->primed)
        demod_prime(d, p[0]);
    const unsigned window = demod_window(d), box = d->box_length, mask_w = window - 1u;
    const unsigned delay = demod_delay(d), spc = d->samples_per_chip;
    const uint64_t sync = UINT64_C(0x55555555d391), mask = UINT64_C(0xffffffffffff);
    for (unsigned i = 0; i < n; i++, d->index++) {
        if (d->group_open && (uint32_t)(d->index - d->group_first) > spc)
            demod_emit(d, cb, ctx);
        uint16_t v = p[i];
        unsigned pos = d->history_pos;
        d->history_sum += v - d->history[pos];
        d->history[pos] = v;
        /* Boxcar of the samples [delay, delay+box) behind the newest one. */
        d->box_sum += d->history[(pos - delay) & mask_w] - d->history[(pos - delay - box) & mask_w];
        d->history_pos = (uint16_t)((pos + 1u) & mask_w);
        unsigned phase = d->index % spc;
        /* box_sum/box > history_sum/window, kept in integers. */
        uint8_t b = active && d->box_sum * window > d->history_sum * box;
        p2_bit_decoder_t *s = &d->states[phase];
        if (s->active) {
            b ^= s->inverted;
            s->bytes[s->used] = (uint8_t)((s->bytes[s->used] << 1) | b);
            if (++s->bit == 8) {
                s->bit = 0;
                if (++s->used == 29) {
                    s->active = 0;
                    s->shift = 0;
                    p2_whiten(s->bytes);
                    if (!d->group_open) {
                        d->group_open = true;
                        d->group_first = d->index;
                        d->group_n = 0;
                    }
                    if (d->group_n < sizeof d->group)
                        d->group[d->group_n++] = (uint8_t)phase;
                }
            }
        } else {
            s->shift = ((s->shift << 1) | b) & mask;
            if (s->shift == sync || s->shift == (sync ^ mask)) {
                s->inverted = s->shift != sync;
                s->active = 1;
                s->used = s->bit = 0;
                /* Phase-local start of the first bit; refined in demod_emit. */
                s->start = d->index - 47u * spc;
                for (unsigned j = 0; j < 29; j++)
                    s->bytes[j] = 0;
            }
        }
    }
    d->threshold = (uint16_t)(d->history_sum / window);
}

/* Q15 sin/cos table is generated at build-independent source time.
 * 128 twiddles for exp(-2*pi*i/256), Hann = (1-cos(2*pi*i/256))/2.
 * Periodic Hann is suitable for spectral snapshots. */
#include "prj2_twiddle.inc"
static uint32_t root64(uint64_t x) {
    uint64_t bit = UINT64_C(1) << 62, r = 0;
    while (bit > x)
        bit >>= 2;
    while (bit) {
        if (x >= r + bit) {
            x -= r + bit;
            r = (r >> 1) + bit;
        } else
            r >>= 1;
        bit >>= 2;
    }
    return (uint32_t)r;
}
void p2_fft256(const uint16_t *input, uint16_t *mag) {
    int32_t re[256], im[256], sum = 0;
    for (unsigned i = 0; i < 256; i++)
        sum += input[i];
    int32_t mean = sum / 256;
    for (unsigned i = 0; i < 256; i++) {
        int32_t co = i < 128 ? tw_re[i] : -tw_re[i - 128];
        int32_t window = (32767 - co) / 2;
        unsigned rev = 0, x = i;
        for (unsigned k = 0; k < 8; k++) {
            rev = (rev << 1) | (x & 1);
            x >>= 1;
        }
        re[rev] = ((int32_t)input[i] - mean) * window / 32768;
        im[rev] = 0;
    }
    for (unsigned len = 2; len <= 256; len <<= 1) {
        unsigned half = len / 2, step = 256 / len;
        for (unsigned base = 0; base < 256; base += len)
            for (unsigned j = 0; j < half; j++) {
                unsigned k = j * step, a = base + j, b = a + half;
                int32_t tr = (re[b] * tw_re[k] - im[b] * tw_im[k]) / 32768;
                int32_t ti = (re[b] * tw_im[k] + im[b] * tw_re[k]) / 32768;
                re[b] = (re[a] - tr) / 2;
                im[b] = (im[a] - ti) / 2;
                re[a] = (re[a] + tr) / 2;
                im[a] = (im[a] + ti) / 2;
            }
    }
    for (unsigned i = 0; i <= 128; i++) {
        uint32_t v = root64((int64_t)re[i] * re[i] + (int64_t)im[i] * im[i]);
        mag[i] = (uint16_t)(v > 65535 ? 65535 : v);
    }
}
static int32_t log2q12(uint64_t x) {
    int32_t whole = 0;
    if (!x)
        return -131072;
    while (x >= UINT64_C(1) << 31) {
        x >>= 1;
        whole++;
    }
    while (x < UINT64_C(1) << 30) {
        x <<= 1;
        whole--;
    }
    /* x Q30 in[1,2); original exponent is whole+30. */
    int32_t frac = 0;
    for (unsigned i = 0; i < 12; i++) {
        x = (x * x) >> 30;
        frac <<= 1;
        if (x >= UINT64_C(1) << 31) {
            x >>= 1;
            frac |= 1;
        }
    }
    return (whole + 30) * 4096 + frac;
}
bool p2_ook_snr(const uint16_t *w, uint32_t start, const uint8_t *packet, uint32_t frame,
                uint32_t chipq, int32_t *snr) {
    if (!chipq || !snr)
        return false;
    uint32_t n[2] = {0}, sum[2] = {0};
    uint64_t sq[2] = {0};
    for (unsigned i = 0; i < 256; i++) {
        uint32_t relative = start + i - frame;
        if (relative > 64000u)
            continue;
        uint64_t pos = ((uint64_t)relative << 32) / chipq;
        unsigned bit = (unsigned)(pos >> 16);
        unsigned fraction = pos & 65535u;
        if (bit >= P2_OPTICAL_BYTES * 8u || fraction < 16384 || fraction > 49152)
            continue;
        unsigned on = p2_optical_line_bit(packet, bit);
        uint16_t v = w[i];
        if (v < 4 || v > 4091)
            return false;
        n[on]++;
        sum[on] += v;
        sq[on] += (uint32_t)v * v;
    }
    if (n[0] < 8 || n[1] < 8)
        return false;
    int64_t diff = (int64_t)sum[1] * n[0] - (int64_t)sum[0] * n[1];
    uint64_t var0 = sq[0] * n[0] - (uint64_t)sum[0] * sum[0],
             var1 = sq[1] * n[1] - (uint64_t)sum[1] * sum[1];
    uint64_t signal = (uint64_t)(diff * diff),
             noise = 2u * (var0 * n[1] * n[1] + var1 * n[0] * n[0]);
    if (!noise || !signal)
        return false;
    *snr = (int32_t)(((int64_t)(log2q12(signal) - log2q12(noise)) * 3010) / 4096);
    return true;
}
