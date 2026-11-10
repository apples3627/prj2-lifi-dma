#include "prj2_metrics.h"
#include <limits.h>

prj2_cpu_result_t prj2_cpu_estimate(prj2_cpu_window_t b, prj2_cpu_window_t w) {
    prj2_cpu_result_t r = {false, 0};
    if (!b.idle_loops || !b.elapsed_cycles || !w.elapsed_cycles)
        return r;
    /* Normalize unequal window lengths before taking the ratio. */
    uint64_t num = (uint64_t)w.idle_loops * b.elapsed_cycles;
    uint64_t den = (uint64_t)b.idle_loops * w.elapsed_cycles;
    if (num > den)
        return r; /* Baseline drift; don't silently clamp to zero. */
    /* Avoid num*1000 overflow even for full-width inputs. Decimal long division
     * computes floor(1000*num/den) without a wide multiply. */
    uint16_t idle = 0;
    uint64_t rem = num;
    if (num == den)
        idle = 1000;
    else {
        /* 1000 = decimal 1 followed by three zeroes; remainder*10 could
         * overflow, so accumulate ten modular additions at each digit. */
        for (unsigned digit = 0; digit < 3; ++digit) {
            uint64_t next = 0;
            unsigned q = 0;
            for (unsigned k = 0; k < 10; ++k) {
                if (next >= den - rem) {
                    next -= den - rem;
                    ++q;
                } else
                    next += rem;
            }
            idle = (uint16_t)(idle * 10u + q);
            rem = next;
        }
    }
    r.valid = true;
    r.busy_permille = (uint16_t)(1000u - idle);
    return r;
}

void prj2_period_reset(prj2_period_stats_t *s) {
    *s = (prj2_period_stats_t){.min_error = INT32_MAX, .max_error = INT32_MIN, .valid = true};
}

void prj2_period_add(prj2_period_stats_t *s, uint32_t period, uint32_t nominal) {
    if (!s->valid)
        return;
    if (s->n >= 64000u || period > UINT16_MAX || !nominal || nominal > UINT16_MAX) {
        s->valid = false;
        return;
    }
    int32_t e = (int32_t)period - (int32_t)nominal;
    if (e < s->min_error)
        s->min_error = e;
    if (e > s->max_error)
        s->max_error = e;
    s->sum_error += e;
    s->sum_error_sq += (uint64_t)((int64_t)e * e);
    ++s->n;
}

prj2_sample_loss_t prj2_sample_loss(uint32_t e, uint32_t r, uint32_t c, bool valid) {
    prj2_sample_loss_t s = {valid && r <= e && c <= r, e, r, c, 0, 0};
    if (s.valid) {
        s.acquisition_missing = e - r;
        s.consumer_missing = r - c;
    }
    return s;
}

bool prj2_dma_cursor_init(prj2_dma_cursor_t *s, uint16_t cap, uint16_t remain, uint32_t now,
                          uint32_t period) {
    *s = (prj2_dma_cursor_t){cap, remain, now, 0, 0, false};
    if (cap < 2u || remain > cap || !period || period > UINT32_MAX / (cap - 1u))
        return false;
    s->max_poll_cycles = (cap - 1u) * period;
    s->valid = true;
    return true;
}

void prj2_dma_cursor_observe(prj2_dma_cursor_t *s, uint16_t remain, uint32_t now) {
    if (!s->valid)
        return;
    if (remain > s->capacity || (uint32_t)(now - s->last_cycles) >= s->max_poll_cycles) {
        s->valid = false;
        return;
    }
    uint32_t delta = s->remaining >= remain ? (uint32_t)(s->remaining - remain)
                                            : (uint32_t)s->remaining + s->capacity - remain;
    /* CNDTR zero and reloaded capacity represent the same circular phase. */
    if (delta == s->capacity)
        delta = 0;
    s->total += delta;
    s->remaining = remain;
    s->last_cycles = now;
}

void prj2_seq_reset(prj2_seq_t *s, uint32_t first) { *s = (prj2_seq_t){first, 0, 0, 0}; }

bool prj2_seq_accept(prj2_seq_t *s, uint32_t seq) {
    uint32_t delta = seq - s->next;
    if (delta >= UINT32_C(0x80000000)) {
        ++s->old_or_duplicate;
        return false;
    }
    s->gaps += delta;
    ++s->accepted;
    s->next = seq + 1u;
    return true;
}

void prj2_ber_reset(prj2_ber_t *s) { *s = (prj2_ber_t){0}; }

void prj2_ber_add(prj2_ber_t *s, const uint8_t *a, const uint8_t *b, size_t n, bool aligned,
                  bool crc_ok) {
    if (!aligned || !a || !b || !n) {
        ++s->unaligned_frames;
        return;
    }
    ++s->aligned_frames;
    if (!crc_ok)
        ++s->aligned_crc_bad;
    s->compared_bits += (uint64_t)n * 8u;
    for (size_t i = 0; i < n; ++i) {
        uint8_t v = a[i] ^ b[i];
        for (unsigned bit = 0; bit < 8; ++bit) {
            s->error_bits += v & 1u;
            v >>= 1;
        }
    }
}

uint8_t prj2_crc8(const uint8_t *data, size_t n) {
    uint8_t crc = 0;
    for (size_t i = 0; i < n; ++i) {
        crc ^= data[i];
        for (unsigned k = 0; k < 8; ++k)
            crc = (uint8_t)((crc & 0x80u) ? ((unsigned)crc << 1) ^ 0x07u : (unsigned)crc << 1);
    }
    return crc;
}

uint16_t prj2_crc16(const uint8_t *data, size_t n) {
    uint16_t crc = 0xffffu;
    for (size_t i = 0; i < n; ++i) {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (unsigned k = 0; k < 8; ++k)
            crc = (uint16_t)((crc & 0x8000u) ? ((unsigned)crc << 1) ^ 0x1021u : (unsigned)crc << 1);
    }
    return crc;
}
