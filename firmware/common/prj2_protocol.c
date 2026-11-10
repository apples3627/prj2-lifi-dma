#include "prj2_protocol.h"

uint16_t p2_u16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
uint32_t p2_u32(const uint8_t *p) { return (uint32_t)p2_u16(p) | ((uint32_t)p2_u16(p + 2) << 16); }
uint64_t p2_u64(const uint8_t *p) { return (uint64_t)p2_u32(p) | ((uint64_t)p2_u32(p + 4) << 32); }
void p2_put16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}
void p2_put32(uint8_t *p, uint32_t v) {
    p2_put16(p, (uint16_t)v);
    p2_put16(p + 2, (uint16_t)(v >> 16));
}
void p2_put64(uint8_t *p, uint64_t v) {
    p2_put32(p, (uint32_t)v);
    p2_put32(p + 4, (uint32_t)(v >> 32));
}
uint16_t p2_crc16(const uint8_t *p, size_t n) {
    uint16_t c = 0xffff;
    for (size_t i = 0; i < n; i++) {
        c ^= (uint16_t)p[i] << 8;
        for (unsigned b = 0; b < 8; b++)
            c = (uint16_t)((c & 0x8000) ? ((uint32_t)c << 1) ^ 0x1021 : ((uint32_t)c << 1));
    }
    return c;
}
/* Tiny bounded stack: encode/decode directly through local 126B packet.
 * AVR callers must budget this stack and use persistent frame/parser objects. */
size_t p2_encode(const p2_frame_t *f, uint8_t out[P2_CELL]) {
    if (!f || !out || f->length > P2_PAYLOAD_MAX)
        return 0;
    uint8_t raw[P2_HEADER + P2_PAYLOAD_MAX + 2];
    raw[0] = P2_VERSION;
    raw[1] = f->type;
    raw[2] = f->source;
    raw[3] = f->flags;
    p2_put16(raw + 4, f->run);
    p2_put16(raw + 6, f->epoch);
    p2_put32(raw + 8, f->seq);
    p2_put32(raw + 12, f->timestamp);
    p2_put16(raw + 16, f->length);
    p2_put16(raw + 18, 0);
    for (uint16_t i = 0; i < f->length; i++)
        raw[20 + i] = f->data[i];
    size_t n = 20u + f->length;
    p2_put16(raw + n, p2_crc16(raw, n));
    n += 2;
    size_t pos = 1, code_at = 0;
    uint8_t code = 1;
    for (size_t i = 0; i < n; i++) {
        if (raw[i] == 0) {
            out[code_at] = code;
            code_at = pos++;
            code = 1;
        } else {
            out[pos++] = raw[i];
            ++code;
        }
    }
    out[code_at] = code;
    out[pos++] = 0;
    return pos;
}
bool p2_decode(const uint8_t *wire, size_t n, p2_frame_t *f) {
    if (!wire || !f || !n || n >= P2_CELL)
        return false;
    uint8_t raw[P2_HEADER + P2_PAYLOAD_MAX + 2];
    size_t ri = 0, wi = 0;
    while (wi < n) {
        uint8_t c = wire[wi++];
        if (!c || wi + (size_t)c - 1u > n)
            return false;
        for (uint16_t k = 1; k < c; k++) {
            if (ri >= sizeof raw || wire[wi] == 0)
                return false;
            raw[ri++] = wire[wi++];
        }
        if (c != 255 && wi < n) {
            if (ri >= sizeof raw)
                return false;
            raw[ri++] = 0;
        }
    }
    if (ri < 22 || raw[0] != P2_VERSION || p2_u16(raw + 18) != 0)
        return false;
    uint16_t len = p2_u16(raw + 16);
    if (len > P2_PAYLOAD_MAX || ri != (size_t)len + 22u ||
        p2_crc16(raw, ri - 2) != p2_u16(raw + ri - 2))
        return false;
    f->type = raw[1];
    f->source = raw[2];
    f->flags = raw[3];
    f->run = p2_u16(raw + 4);
    f->epoch = p2_u16(raw + 6);
    f->seq = p2_u32(raw + 8);
    f->timestamp = p2_u32(raw + 12);
    f->length = len;
    for (uint16_t i = 0; i < len; i++)
        f->data[i] = raw[20 + i];
    return true;
}
bool p2_feed(p2_parser_t *p, uint8_t b, p2_frame_t *f) {
    if (!b) {
        if (p->dropping) {
            p->dropping = false;
            p->used = 0;
            return false;
        }
        if (!p->used)
            return false;
        bool ok = p2_decode(p->data, p->used, f);
        p->used = 0;
        if (!ok)
            ++p->errors;
        return ok;
    }
    if (p->dropping)
        return false;
    if (p->used >= sizeof p->data) {
        p->used = 0;
        p->dropping = true;
        ++p->errors;
        return false;
    }
    p->data[p->used++] = b;
    return false;
}
