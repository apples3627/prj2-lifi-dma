#ifndef PRJ2_PROTOCOL_H
#define PRJ2_PROTOCOL_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define P2_VERSION 1u
#define P2_PAYLOAD_MAX 104u
#define P2_CELL 128u
#define P2_HEADER 20u
enum {
    P2_HELLO = 1,
    P2_TX_REFERENCE = 0x10,
    P2_RX_CANDIDATE = 0x11,
    P2_TX_DONE = 0x12,
    P2_RX_STATUS = 0x13, /* #2 receiver error/status report */
    P2_REAR_STATE = 0x14, /* #2 brake angle and rear-car speed */
    P2_WAVE = 0x20,
    P2_FFT = 0x21,
    P2_METRICS = 0x30,
    P2_LINK_QUALITY = 0x31,
    P2_CONTROL = 0x40,
    P2_ACK = 0x41,
    P2_CREDIT = 0x42,
    P2_ERROR = 0x7f
};
enum {
    P2_SET_MODE = 1,
    P2_SET_RATE = 2,
    P2_SET_AMC = 3,
    P2_CALIBRATE = 4,
    P2_SET_TEST = 5,
    P2_DIAGNOSTIC = 6,
    P2_GET_STATUS = 7,
    P2_START = 8,
    P2_STOP = 9,
    /* 10 is #3 -> PC (button: start/cancel experiment). */
    P2_SET_BRAKE = 11 /* target_epoch field = brake 0..1000 (0.1 %), no epoch change */
};
enum { P2_ACK_PENDING = 0, P2_ACK_APPLIED = 1, P2_ACK_FAILED = 2 };
enum { P2_F_DMA = 1, P2_F_DIAG = 2, P2_F_INVALID = 4 };
typedef struct {
    uint8_t type, source, flags;
    uint16_t run, epoch;
    uint32_t seq, timestamp;
    uint16_t length;
    uint8_t data[P2_PAYLOAD_MAX];
} p2_frame_t;
typedef struct {
    uint8_t data[P2_CELL - 1];
    uint8_t used;
    bool dropping;
    uint32_t errors;
} p2_parser_t;
uint16_t p2_u16(const uint8_t *p);
uint32_t p2_u32(const uint8_t *p);
uint64_t p2_u64(const uint8_t *p);
void p2_put16(uint8_t *p, uint16_t v);
void p2_put32(uint8_t *p, uint32_t v);
void p2_put64(uint8_t *p, uint64_t v);
uint16_t p2_crc16(const uint8_t *p, size_t n);
/* Encode includes trailing delimiter; decode expects delimiter stripped.
 * SPI caller zero-pads encoded frame to exactly 128 bytes. */
size_t p2_encode(const p2_frame_t *f, uint8_t out[P2_CELL]);
bool p2_decode(const uint8_t *wire, size_t n, p2_frame_t *f);
bool p2_feed(p2_parser_t *p, uint8_t byte, p2_frame_t *f);
#endif
