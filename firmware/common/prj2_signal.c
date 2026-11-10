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
void p2_optical_chips(const uint8_t *p, uint16_t *out, uint16_t on) {
    unsigned j = 0;
    for (unsigned i = 0; i < 35; i++)
        for (int bit = 7; bit >= 0; --bit) {
            bool b = (p[i] >> bit) & 1;
            out[j++] = b ? on : 0;
            out[j++] = b ? 0 : on;
        }
    while (j < 568)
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
    d->samples_per_chip = (uint8_t)(32u >> (rate > 2 ? 0 : rate));
    d->threshold = 2048;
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
    if (high - low > 32)
        d->threshold = (uint16_t)((low + high) / 2);
    const uint64_t sync = UINT64_C(0x55555555d391), mask = UINT64_C(0xffffffffffff);
    for (unsigned i = 0; i < n; i++, d->index++) {
        unsigned phase = d->index % d->samples_per_chip;
        unsigned parity = (d->index / d->samples_per_chip) & 1u;
        uint8_t curr = p[i] > d->threshold, prev = d->previous[phase];
        d->previous[phase] = curr;
        if (!d->initialized[phase]) {
            d->initialized[phase] = 1;
            continue;
        }
        p2_bit_decoder_t *s = &d->states[phase * 2 + parity];
        uint8_t b = prev && !curr;
        bool pair = prev != curr;
        if (s->active) {
            b ^= s->inverted;
            s->bytes[s->used] = (uint8_t)((s->bytes[s->used] << 1) | b);
            if (++s->bit == 8) {
                s->bit = 0;
                if (++s->used == 29) {
                    if (!d->have_frame || (uint32_t)(s->start - d->last_frame) > 64u) {
                        d->last_frame = s->start;
                        d->have_frame = true;
                        cb(s->bytes, s->start, d->samples_per_chip, s->inverted, ctx);
                    }
                    s->active = 0;
                    s->shift = 0;
                }
            }
        } else if (pair) {
            s->shift = ((s->shift << 1) | b) & mask;
            if (s->shift == sync || s->shift == (sync ^ mask)) {
                s->inverted = s->shift != sync;
                s->active = 1;
                s->used = s->bit = 0;
                /* Estimate beginning of first chip from the sampled chip midpoint. */
                s->start = d->index - 95u * d->samples_per_chip;
                for (unsigned j = 0; j < 29; j++)
                    s->bytes[j] = 0;
            }
        } else
            s->shift = 0;
    }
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
        unsigned chip = (unsigned)(pos >> 16);
        unsigned fraction = pos & 65535u;
        if (chip >= 560 || fraction < 16384 || fraction > 49152)
            continue;
        unsigned bit = chip / 2;
        unsigned data = (packet[bit / 8] >> (7 - bit % 8)) & 1u;
        unsigned on = data ^ (chip & 1u);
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
