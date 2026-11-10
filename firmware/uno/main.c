#ifndef F_CPU
#define F_CPU 16000000UL
#endif
#include "../common/prj2_protocol.h"
#include <avr/interrupt.h>
#include <avr/io.h>
#include <stdbool.h>
#include <stdint.h>
#include <util/atomic.h>
/* No Arduino core. The master paces bytes every40us (562.5kHz inside byte).
 * This leaves >25us for the single-buffered SPI transmitter to load SPDR. */
#define TX_N 512u
#define RX_N 64u
static volatile uint8_t tx_ring[TX_N], rx_ring[RX_N], spi_rx[128], spi_tx[128];
static volatile uint16_t tx_head, tx_tail, ticks;
static volatile uint8_t rx_head, rx_tail, spi_pos, active, reserved, done, age;
static volatile uint16_t uart_errors, spi_errors;
static uint8_t pending[128];
static bool pending_valid;
static p2_parser_t parser;
static p2_frame_t frame;
static uint16_t run_id, epoch, last_hello, reported_uart, reported_spi;
static uint32_t seq;
static uint16_t now(void) {
    uint16_t t;
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) { t = ticks; }
    return t;
}
static uint16_t free_tx(void) {
    uint16_t h, t;
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        h = tx_head;
        t = tx_tail;
    }
    return TX_N - (uint16_t)(h - t);
}
static bool write_uart(const uint8_t *p, uint8_t n) {
    if (free_tx() < n)
        return false;
    uint16_t h;
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) { h = tx_head; }
    for (uint8_t i = 0; i < n; i++)
        tx_ring[(h + i) & (TX_N - 1u)] = p[i];
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        tx_head = h + n;
        UCSR0B |= _BV(UDRIE0);
    }
    return true;
}
ISR(USART_RX_vect) {
    uint8_t status = UCSR0A, b = UDR0;
    if (status & (_BV(FE0) | _BV(DOR0) | _BV(UPE0))) {
        uart_errors++;
        return;
    }
    if ((uint8_t)(rx_head - rx_tail) >= RX_N) {
        uart_errors++;
        return;
    }
    rx_ring[rx_head & (RX_N - 1u)] = b;
    rx_head++;
}
ISR(USART_UDRE_vect) {
    uint16_t t = tx_tail;
    if (t == tx_head) {
        UCSR0B &= (uint8_t)~_BV(UDRIE0);
        return;
    }
    UDR0 = tx_ring[t & (TX_N - 1u)];
    tx_tail = t + 1;
}
ISR(SPI_STC_vect) {
    uint8_t b = SPDR, i = spi_pos;
    if (!active)
        return;
    age = 0;
    if (i < 128) {
        spi_rx[i] = b;
        i++;
        spi_pos = i;
        if (i < 128)
            SPDR = spi_tx[i];
    } else
        spi_errors++;
}
ISR(PCINT0_vect) {
    if (!(PINB & _BV(PB2))) {
        PORTD &= (uint8_t)~_BV(PORTD2);
        if (active || !reserved)
            spi_errors++;
        active = 1;
        spi_pos = 0;
        age = 0;
    } else if (active) {
        /* SS has higher interrupt priority; a completed last byte may still be pending. */
        if (SPSR & _BV(SPIF)) {
            uint8_t b = SPDR;
            if (spi_pos < 128)
                spi_rx[spi_pos++] = b;
        }
        active = 0;
        if (spi_pos == 128)
            done = 1;
        else {
            spi_errors++;
            reserved = 0;
        }
    }
}
ISR(TIMER0_OVF_vect) {
    ticks++;
    if (active && ++age >= 40) {
        PORTD &= (uint8_t)~_BV(PORTD2);
        active = reserved = done = 0;
        spi_errors++;
    }
}
static bool status(uint8_t type, uint16_t code, uint16_t detail) {
    uint8_t wire[128];
    frame = (p2_frame_t){0};
    frame.type = type;
    frame.source = 4;
    frame.run = run_id;
    frame.epoch = epoch;
    frame.seq = seq++;
    frame.timestamp = (uint32_t)now() * 1024u;
    if (type == P2_HELLO) {
        frame.length = 12;
        p2_put32(frame.data, 1);
        p2_put16(frame.data + 4, 1);
        p2_put16(frame.data + 6, 1);
        p2_put32(frame.data + 8, F_CPU);
    } else {
        frame.length = 6;
        p2_put16(frame.data, code);
        p2_put32(frame.data + 2, detail);
    }
    size_t n = p2_encode(&frame, wire);
    return n && free_tx() >= n + (reserved ? 128u : 0u) && write_uart(wire, (uint8_t)n);
}
int main(void) {
    cli();
    DDRD |= _BV(DDD2);
    PORTD &= (uint8_t)~_BV(PORTD2);
    DDRB = _BV(DDB4);
    PORTB = _BV(PORTB2);
    SPCR = _BV(SPE) | _BV(SPIE);
    SPSR = 0;
    SPDR = 0;
    UCSR0A = _BV(U2X0);
    UBRR0 = 3;
    UCSR0C = _BV(UCSZ01) | _BV(UCSZ00);
    UCSR0B = _BV(RXEN0) | _BV(TXEN0) | _BV(RXCIE0);
    PCMSK0 = _BV(PCINT2);
    PCICR = _BV(PCIE0);
    TCCR0A = 0;
    TCCR0B = _BV(CS01) | _BV(CS00);
    TIMSK0 = _BV(TOIE0);
    sei();
    status(P2_HELLO, 0, 0);
    for (;;) {
        if (done) {
            /* READY remains low until this complete cell has been consumed. */
            unsigned n = 0;
            while (n < 128 && spi_rx[n])
                n++;
            /* Preserve end-to-end CRC: PC checks it. Avoid costly AVR decode/re-encode. */
            if (n && n < 128) {
                if (!write_uart((const uint8_t *)spi_rx, (uint8_t)(n + 1))) {
                    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) { spi_errors++; }
                }
            } else if (n) {
                ATOMIC_BLOCK(ATOMIC_RESTORESTATE) { spi_errors++; }
            }
            for (uint8_t i = 0; i < 128; i++)
                spi_tx[i] = 0; /* A command cell is sent once. */
            done = reserved = 0;
        }
        while (rx_tail != rx_head) {
            uint8_t b = rx_ring[rx_tail & (RX_N - 1u)];
            rx_tail++;
            if (p2_feed(&parser, b, &frame)) {
                if (frame.source != 0 || frame.type != P2_CONTROL || frame.length != 10) {
                    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) { uart_errors++; }
                    continue;
                }
                if (pending_valid) {
                    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) { uart_errors++; }
                    continue;
                } /* Host retries same command ID. */
                size_t n = p2_encode(&frame, pending);
                if (n) {
                    for (uint8_t i = (uint8_t)n; i < 128; i++)
                        pending[i] = 0;
                    pending_valid = true;
                    run_id = frame.run;
                    epoch = frame.epoch;
                }
            }
        }
        /* Do not edit a published cell while READY is high: master may start anytime. */
        if (!reserved && !active && !done && (PINB & _BV(PB2)) && free_tx() >= 128) {
            if (pending_valid) {
                for (uint8_t i = 0; i < 128; i++)
                    spi_tx[i] = pending[i];
                pending_valid = false;
            }
            SPDR = spi_tx[0];
            reserved = 1;
            PORTD |= _BV(PORTD2);
        }
        uint16_t t = now();
        /* Preserve at least128 bytes promised to the next SPI cell. */
        if (free_tx() >= 192) {
            if ((uint16_t)(t - last_hello) >= 977) {
                last_hello = t;
                status(P2_HELLO, 0, 0);
            }
            uint16_t ue, se;
            ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
                ue = uart_errors;
                se = spi_errors;
            }
            if (ue != reported_uart && status(P2_ERROR, 1, ue))
                reported_uart = ue;
            if (se != reported_spi && status(P2_ERROR, 2, se))
                reported_spi = se;
        }
    }
}
