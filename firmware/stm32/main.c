#include "board.h"
#include "prj2_metrics.h"
#include "prj2_signal.h"
static uint16_t run_id = 1, epoch;
/* Optical bit rate at power-up: 0 Low 1, 1 Mid 2, 2 High 4 kbit/s. High
 * keeps each frame at 72 ms; all three boards must use the same value. */
#ifndef P2_DEFAULT_RATE
#define P2_DEFAULT_RATE 2
#endif
static uint8_t rate_id = P2_DEFAULT_RATE, test_pattern, amc;
static bool paused;
static uint32_t sequences[128], last_hello, last_metrics, scope_skipped, window_id;
static prj2_cpu_window_t baseline;
static bool baseline_stable;
static prj2_probe_snapshot_t cpu_previous;
static prj2_trigger_diag_result_t diagnostic;
static p2_frame_t received;
static uint16_t block[256];
#if NODE == 3
static uint16_t sensor[1]; /* photoresistor ambient ADC */
#endif
static uint32_t command_id, last_applied_id, last_applied_run;
static p2_frame_t command;
static bool command_pending, local_started, local_finished;
static uint32_t command_started, cal_time, diag_time, control_tick;
static unsigned cal_index;
static prj2_cpu_window_t cal_samples[3];
static prj2_probe_snapshot_t cal_previous;
static uint8_t command_mask;
#if NODE == 3
/* #3 -> #1/#2 control is retried until each child ACKs it: a lost forward
 * or a lost child ACK otherwise stalls the switch until the 14 s timeout.
 * Children answer a repeated ID with PENDING or APPLIED, never re-applying. */
#define CHILD_RETRY_MS 300u
#define RESUME_WINDOW_MS 3000u
static uint32_t forward_at, resume_id, resume_at, resume_started;
static uint8_t child_seen; /* links that sent any ACK for the current command */
/* FAILED reasons after the 14 s timeout: 2 neither child answered,
 * 3 #1 (USART3) never answered, 4 #2 (USART1) never answered,
 * 5 every child answered but at least one never reached APPLIED. */
static uint8_t timeout_reason(void) {
    uint8_t silent = (uint8_t)(~child_seen & 3u);
    if (silent == 3u)
        return 2;
    if (silent == 2u)
        return 3;
    if (silent == 1u)
        return 4;
    return 5;
}
static uint8_t resume_mask;
static bool resume_active;
static p2_frame_t resume_frame;
static void forward_missing(const p2_frame_t *f, uint8_t acked) {
    for (unsigned link = 0; link < 2; link++)
        if (!(acked & (1u << link)))
            uart_send(link, f); /* a full queue is covered by the next retry */
}
static void resume_poll(void) {
    if (!resume_active || command_pending)
        return;
    if (resume_mask == 3 || board_ms - resume_started >= RESUME_WINDOW_MS) {
        resume_active = false;
        return;
    }
    if (board_ms - resume_at >= CHILD_RETRY_MS) {
        resume_at = board_ms;
        forward_missing(&resume_frame, resume_mask);
    }
}
#endif
static bool reference_valid = true;
/* Front-car dynamics, shared by #1 (drives) and #2 (models the follower):
 * full pedal slows at FRONT_DECEL %/s, release climbs at FRONT_ACCEL %/s,
 * 100 % = 80 km/h. */
#ifndef FRONT_DECEL
#define FRONT_DECEL 50
#endif
#ifndef FRONT_ACCEL
#define FRONT_ACCEL 12
#endif
static void process_frame(unsigned link, p2_frame_t *f);
static void send_metrics(bool is_diag);
static void frame_init(p2_frame_t *f, uint8_t type, uint16_t length) {
    *f = (p2_frame_t){0};
    f->type = type;
    f->source = NODE;
    f->flags = board_mode ? P2_F_DMA : 0;
    f->run = run_id;
    f->epoch = epoch;
    f->seq = sequences[type]++;
    f->timestamp = board_ms * 1000u;
    f->length = length;
}
static bool upstream(const p2_frame_t *f) {
    bool ok = NODE == 3 ? gateway_send(f) : uart_send(0, f);
    if (!ok)
        uart_errors++;
    return ok;
}
static void ack(uint32_t id, uint8_t state, uint8_t reason) {
    p2_frame_t f;
    frame_init(&f, P2_ACK, 8);
    p2_put32(f.data, id);
    f.data[4] = state;
    f.data[5] = reason;
    p2_put16(f.data + 6, epoch);
    upstream(&f);
}
static void hello(void) {
    p2_frame_t f;
    frame_init(&f, P2_HELLO, 12);
    p2_put32(f.data, *(volatile uint32_t *)0x1ffff7e8u);
    p2_put16(f.data + 4, 1);
    p2_put16(f.data + 6, 0x0f);
    p2_put32(f.data + 8, 72000000);
    upstream(&f);
    last_hello = board_ms;
}
#if NODE == 3
static void credit(unsigned link, uint8_t type, uint32_t seq) {
    p2_frame_t f;
    frame_init(&f, P2_CREDIT, 8);
    f.data[0] = type;
    p2_put16(f.data + 2, 1);
    p2_put32(f.data + 4, seq);
    uart_send(link, &f);
}
#endif

#if NODE == 1
/* #1 front car: KY-008 laser on D12/PA6 (forward data), slide potentiometer
 * on A0/PA0 (brake pedal), B1 = emergency STOP. One-way link. */
static uint8_t tx_packet[35], tx_payload[16];
static uint32_t optical_seq;
static bool was_emitting;
/* The front car cruises at 100 % (= 80 km/h on the web). The slide pot
 * (ELB030638, 0..5 V through 10k/15k to PA0) is its brake pedal 0..100 %:
 * while pressed the car slows at pedal x FRONT_DECEL (%/s, default 50 =
 * 80 -> 0 km/h in 2 s at full pedal); below 2 % it is released and the car
 * speeds back up at FRONT_ACCEL (%/s, default 12) to cruise. B1 latches an
 * emergency STOP (full brake) until the pedal moves by 3 %.
 * A frame is sent when the speed %, the pedal % or STOP changes, repeated
 * 300 ms later, then every 1 s as a keep-alive.
 * Payload: [0..1] filtered slider ADC, [2..3] speed % (0..100), [4..5]
 * brake x10 (0..1000, 1000 while STOP), [6..7] speed x10 (0..1000),
 * [8..9] flags SPEED_FRAME | BRAKE_FIELDS (+ SPEED_STOP and message code 5
 * while stopped), [10..11] seq, [12..15] ms. */
enum { SPEED_FRAME = 1u << 13, SPEED_STOP = 1u << 14, BRAKE_FIELDS = 1u << 15, DRIVE_STOP = 5 };
enum { SLIDER_LOW = 60u, SLIDER_SPAN = 3640u, SLIDER_HYSTERESIS = 12u, PEDAL_DEADBAND = 2u };
/* TX_INTERVAL_MS: longest pause between frames when nothing changes.
 * 0 (default) = frames back to back, so the laser looks steadily lit
 * instead of blinking once a second, and the rear car gets ~14 updates/s
 * at High. */
#ifndef TX_INTERVAL_MS
#define TX_INTERVAL_MS 0
#endif
enum { SPEED_REPEAT_MS = 300u, SPEED_KEEPALIVE_MS = TX_INTERVAL_MS, DRIVE_FULL = 1000000u };
static uint32_t slider_q4; /* IIR-filtered slider ADC, Q4 */
static bool slider_ready, speed_stopped, speed_repeat, sent_stopped;
static uint8_t speed = 0xff, stop_speed; /* "speed" = pedal position 0..100 % */
static uint8_t sent_pedal = 0xff, sent_drive_pct = 0xff;
static uint32_t speed_sent_at;
static uint32_t drive_u = DRIVE_FULL; /* vehicle speed, 1e-4 % (cruise at boot) */
static uint32_t drive_at;
static uint16_t brake_x10(void) {
    if (speed_stopped)
        return 1000u;
    return speed >= PEDAL_DEADBAND && speed <= 100u ? (uint16_t)(speed * 10u) : 0u;
}
/* Integrate the vehicle speed from the pedal (called every loop). */
static void drive_update(void) {
    uint32_t now = board_ms, dt = now - drive_at;
    drive_at = now;
    if (!dt || dt > 100u)
        return; /* first call or a long stall: skip the step */
    uint32_t brake = brake_x10();
    if (brake) {
        uint32_t dec = brake * FRONT_DECEL * dt / 100u; /* 1e-4 % */
        drive_u = dec >= drive_u ? 0u : drive_u - dec;
    } else {
        uint32_t inc = FRONT_ACCEL * 10u * dt;
        drive_u = drive_u + inc >= DRIVE_FULL ? DRIVE_FULL : drive_u + inc;
    }
}

static uint16_t slider_raw(void) { return (uint16_t)(slider_q4 >> 4); }
static uint16_t speed_centre(unsigned percent) {
    return (uint16_t)(SLIDER_LOW + (percent * SLIDER_SPAN + 50u) / 100u);
}
/* PA0 is sampled at 1 kS/s; one half buffer holds 16 samples (16 ms).
 * Average them, then a 1/4 IIR (~64 ms). */
static void slider_update(const uint16_t *samples, unsigned n) {
    uint32_t sum = 0;
    for (unsigned i = 0; i < n; i++)
        sum += samples[i];
    uint32_t sample_q4 = (sum << 4) / n;
    if (!slider_ready) {
        slider_q4 = sample_q4;
        slider_ready = true;
    } else
        slider_q4 = (uint32_t)((int32_t)slider_q4 + ((int32_t)sample_q4 - (int32_t)slider_q4) / 4);
    unsigned raw = slider_raw();
    unsigned target = raw <= SLIDER_LOW                 ? 0u
                      : raw >= SLIDER_LOW + SLIDER_SPAN ? 100u
                                                        : ((raw - SLIDER_LOW) * 100u + SLIDER_SPAN / 2u) / SLIDER_SPAN;
    if (speed > 100u) {
        speed = (uint8_t)target;
        return;
    }
    /* Leave the current 1 % step only past its edge plus hysteresis. */
    unsigned centre = speed_centre(speed);
    unsigned limit = SLIDER_SPAN / 200u + SLIDER_HYSTERESIS;
    unsigned delta = raw > centre ? raw - centre : centre - raw;
    if (target != speed && (delta > limit || target == 0u || target == 100u))
        speed = (uint8_t)target;
}

static bool stop_raw, stop_stable, stop_pressed;
static uint32_t stop_changed;
static void poll_stop_button(void) {
    bool raw = !(GPIOC->IDR & (1u << 13));
    if (raw != stop_raw) {
        stop_raw = raw;
        stop_changed = board_ms;
    }
    if (board_ms - stop_changed >= 25u && raw != stop_stable) {
        stop_stable = raw;
        if (raw)
            stop_pressed = true;
    }
}
static void make_reference(void) {
    p2_frame_t f;
    frame_init(&f, P2_TX_REFERENCE, 22);
    p2_put32(f.data, optical_seq);
    f.data[4] = rate_id;
    f.data[5] = 16;
    for (unsigned i = 0; i < 16; i++)
        f.data[6 + i] = tx_payload[i];
    upstream(&f);
}
static void tx_poll(void) {
    if (was_emitting && !optical_busy()) {
        p2_frame_t f;
        frame_init(&f, P2_TX_DONE, 4);
        p2_put32(f.data, optical_seq);
        upstream(&f);
        was_emitting = false;
        optical_seq++;
    }
    poll_stop_button();
    drive_update(); /* every loop, also while the laser is busy */
    if (paused || command_pending) {
        stop_pressed = false;
        return;
    }
    if (optical_busy())
        return;
    uint16_t field0 = 0, field1 = 0, field2 = 0, field3 = 0, flags = 0;
    if (test_pattern) {
        /* SET_TEST: PRBS frames back to back, so a DMA/IRQ comparison gets
         * enough bits for BER. */
        stop_pressed = false;
    } else {
        if (!slider_ready || speed > 100u)
            return;
        if (stop_pressed) {
            speed_stopped = true;
            stop_speed = speed;
        } else if (speed_stopped && (speed > stop_speed + 2u || speed + 2u < stop_speed))
            speed_stopped = false; /* moving the slider by 3 % or more resumes */
        stop_pressed = false;
        uint8_t pedal = (uint8_t)(brake_x10() / 10u);
        uint8_t drive_pct = (uint8_t)((drive_u + 5000u) / 10000u);
        bool changed = pedal != sent_pedal || drive_pct != sent_drive_pct ||
                       speed_stopped != sent_stopped;
        uint32_t wait = speed_repeat && SPEED_REPEAT_MS < SPEED_KEEPALIVE_MS ? SPEED_REPEAT_MS
                                                                             : SPEED_KEEPALIVE_MS;
        if (!changed && board_ms - speed_sent_at < wait)
            return;
        speed_repeat = changed; /* quick confirmation after a change, then keep-alive */
        speed_sent_at = board_ms;
        sent_pedal = pedal;
        sent_drive_pct = drive_pct;
        sent_stopped = speed_stopped;
        field0 = slider_raw();
        field1 = drive_pct;
        field2 = brake_x10();
        field3 = (uint16_t)(drive_u / 1000u);
        flags = SPEED_FRAME | BRAKE_FIELDS |
                (speed_stopped ? SPEED_STOP | ((uint16_t)DRIVE_STOP << 8) : 0u);
    }
    if (test_pattern)
        p2_prbs_payload(tx_payload, optical_seq);
    else {
        p2_put16(tx_payload, field0);
        p2_put16(tx_payload + 2, field1);
        p2_put16(tx_payload + 4, field2);
        p2_put16(tx_payload + 6, field3);
        p2_put16(tx_payload + 8, flags);
        p2_put16(tx_payload + 10, (uint16_t)optical_seq);
        p2_put32(tx_payload + 12, board_ms);
    }
    p2_optical_packet(tx_packet, run_id, epoch, optical_seq, rate_id,
                      (board_mode ? 1 : 0) | (test_pattern ? 2 : 0) | (amc ? 4 : 0), tx_payload);
    /* Best-effort analyzer reference. Optical timing is local to this board. */
    make_reference();
    optical_start(tx_packet, rate_id);
    was_emitting = true;
}
#endif
#if NODE == 2
static p2_demod_t demod;
static uint32_t candidate_id;
static uint16_t wave[256];
static uint32_t wave_start, wave_id, scope_time, wave_sent_at;
static uint16_t wave_offset;
static bool wave_active, wave_wait;
static unsigned wave_retry;
static p2_frame_t wave_frame;
/* Receiver error codes, reported in RX_STATUS (type 0x13) by #2:
 * 0 OK, 1 NO_SIGNAL (no light change for 1 s), 2 NO_FRAME (light but no
 * frame for 3.5 s), 3 CRC (checksum), 4 HEADER (run/epoch/rate mismatch),
 * 6 SATURATED (ADC at the top), 7 INVERTED (frames decode with reversed
 * polarity). 5 and 8 belonged to the removed two-way ACK link. */
enum {
    RXE_OK = 0,
    RXE_NO_SIGNAL = 1,
    RXE_NO_FRAME = 2,
    RXE_CRC = 3,
    RXE_HEADER = 4,
    RXE_SATURATED = 6,
    RXE_INVERTED = 7
};
enum { RX_SIGNAL_MS = 1000u, RX_LINK_MS = 3500u, RX_REPORT_MS = 1000u };
typedef struct {
    uint32_t ok, crc, header, report_id;
    uint32_t last_ok, last_signal, last_saturated, last_event_at, sent_at;
    uint16_t contrast, level, peak;
    uint8_t last_event, sent_code;
    bool seen_ok, seen_signal, seen_saturated, inverted;
} rx_stats_t;
static rx_stats_t rx;
static void rx_event(uint8_t code) {
    rx.last_event = code;
    rx.last_event_at = board_ms;
}
static void rx_block(const uint16_t *samples, unsigned n) {
    uint16_t peak = 0;
    for (unsigned i = 0; i < n; i++)
        if (samples[i] > peak)
            peak = samples[i];
    rx.peak = peak;
    rx.contrast = demod.contrast;
    rx.level = demod.threshold;
    if (demod.contrast >= P2_DEMOD_MIN_CONTRAST) {
        rx.last_signal = board_ms;
        rx.seen_signal = true;
    }
    if (peak >= 4090u) {
        rx.last_saturated = board_ms;
        rx.seen_saturated = true;
    }
}
static uint8_t rx_code(void) {
    uint32_t now = board_ms;
    bool recent_event = rx.last_event && now - rx.last_event_at < RX_LINK_MS;
    if (rx.seen_saturated && now - rx.last_saturated < RX_SIGNAL_MS)
        return RXE_SATURATED;
    if (!rx.seen_signal || now - rx.last_signal >= RX_SIGNAL_MS)
        return RXE_NO_SIGNAL;
    if (recent_event)
        return rx.last_event;
    if (!rx.seen_ok || now - rx.last_ok >= RX_LINK_MS)
        return RXE_NO_FRAME;
    return rx.inverted ? RXE_INVERTED : RXE_OK;
}
static void rx_reset(void) { rx = (rx_stats_t){.sent_code = 0xff}; }
/* RX_STATUS payload (44 B, little-endian): report_id u32, node u8 (2),
 * code u8, last_event u8, flags u8 (bit0 light changing, bit1 saturated,
 * bit2 inverted, bit3 link ok), frames_ok, crc_errors, header_errors, 0, 0,
 * 0, ms_since_last_ok (u32 each, 0xFFFFFFFF = never), contrast u16,
 * level u16, peak u16, reserved u16. The three zero words were the ACK
 * counters of the removed two-way link; the layout is kept for the web.
 * Sent every second and within 100 ms of a code change. */
static void rx_report_poll(void) {
    if (command_pending)
        return;
    uint8_t code = rx_code();
    uint32_t since = board_ms - rx.sent_at;
    if (since < RX_REPORT_MS && (code == rx.sent_code || since < 100u))
        return;
    uint32_t now = board_ms;
    uint8_t flags = (rx.seen_signal && now - rx.last_signal < RX_SIGNAL_MS ? 1u : 0) |
                    (rx.seen_saturated && now - rx.last_saturated < RX_SIGNAL_MS ? 2u : 0) |
                    (rx.inverted ? 4u : 0) |
                    (rx.seen_ok && now - rx.last_ok < RX_LINK_MS ? 8u : 0);
    p2_frame_t f;
    frame_init(&f, P2_RX_STATUS, 44);
    p2_put32(f.data, rx.report_id++);
    f.data[4] = NODE;
    f.data[5] = code;
    f.data[6] = rx.last_event;
    f.data[7] = flags;
    uint32_t values[7] = {rx.ok, rx.crc, rx.header, 0, 0, 0,
                          rx.seen_ok ? now - rx.last_ok : 0xffffffffu};
    for (unsigned i = 0; i < 7; i++)
        p2_put32(f.data + 8 + 4 * i, values[i]);
    p2_put16(f.data + 36, rx.contrast);
    p2_put16(f.data + 38, rx.level);
    p2_put16(f.data + 40, rx.peak);
    p2_put16(f.data + 42, 0);
    if (upstream(&f)) {
        rx.sent_at = now;
        rx.sent_code = code;
    }
}

/* ---- Rear-car brake: SBD-KH56KM2-901 with built-in driver ----
 * The stepper shows the rear car's brake strength, which follows the front
 * car's brake pedal received over light: angle = front brake % x 90 deg
 * (front STOP = 100 %). A higher value moves the motor at once. Like a real
 * following car, the rear keeps its brake applied until the front car drives
 * off again: the angle only comes back (to the current pedal) once the
 * received front speed rises. A lost link keeps the brake where it is. The
 * rear car's speed is the front speed it receives. Frames from older #1 firmware
 * without the brake field fall back to the speed drop rate
 * (BRAKE_FULL_DECEL %/s = 90 deg).
 * Module inputs (opto, COM): STP = D7/PA8, DIR = D6/PB10, EN = D5/PB4, all
 * 5 V tolerant. COM -> +5 V: open-drain, pulled low = active (default);
 * BRAKE_COM_GND=1: push-pull, active high. 90 deg = BRAKE_PULSES_90 pulses
 * (default 50 = full step, set it to the driver's microstep switch); the
 * motor covers 90 deg in ~0.4 s. EN stays inactive unless BRAKE_EN_FREE=1. */
#ifndef BRAKE_PULSES_90
#define BRAKE_PULSES_90 50
#endif
#ifndef BRAKE_DIR_INVERT
#define BRAKE_DIR_INVERT 0
#endif
#ifndef BRAKE_COM_GND
#define BRAKE_COM_GND 0
#endif
#ifndef BRAKE_EN_FREE
#define BRAKE_EN_FREE 0
#endif
#ifndef BRAKE_SELFTEST
/* 1: sweep 0 -> 90 -> 0 deg once after power-up. 2: motor test, sweep
 * slowly (2 s each way) forever and ignore the optical link. */
#define BRAKE_SELFTEST 1
#endif
#ifndef BRAKE_PULSE_US
#define BRAKE_PULSE_US 50 /* STP pulse width; opto inputs often need >= 10 us */
#endif
#ifndef BRAKE_FULL_DECEL
#define BRAKE_FULL_DECEL 100 /* %/s of front-speed drop that gives 90 deg */
#endif
enum { BRAKE_STEPS = BRAKE_PULSES_90, BRAKE_TRAVEL_MS = 400u };
/* 3 = front brake pedal (or, from old #1 firmware, its speed drop). */
enum { BRAKE_SRC_NONE = 0, BRAKE_SRC_DECEL = 3, BRAKE_SRC_STOP = 4, BRAKE_SRC_SELFTEST = 5 };
static int32_t brake_cmd; /* latest requested steps from the front brake */
/* Power-up self-test: checks the module wiring without an optical link. */
enum { SELFTEST_WAIT = 0, SELFTEST_UP, SELFTEST_DOWN, SELFTEST_DONE };
static uint8_t brake_selftest = BRAKE_SELFTEST ? SELFTEST_WAIT : SELFTEST_DONE;
enum { BRAKE_STP_PIN = 8, BRAKE_DIR_PIN = 10, BRAKE_EN_PIN = 4 }; /* PA8, PB10, PB4 */
static volatile int32_t brake_pos, brake_target;
/* Step engine: TIM1 drives STP. DMA ON: hardware bursts of up to
 * BRAKE_BURST pulses (one-pulse mode + repetition counter, no CPU per
 * step). DMA OFF: TIM1 update interrupt per pulse. */
enum { BRAKE_BURST = 32, BRAKE_RAMP_BURST = 4 };
static volatile bool stepping, step_irq_mode;
static volatile int8_t step_dir;
static uint8_t burst_n;
/* Trapezoid ramp: start/stop at 4x the cruise step period over the first and
 * last 10 % of the travel, so a loaded motor does not miss steps. */
static volatile uint32_t move_done, step_pmin;
static uint32_t ramp_period(uint32_t done, uint32_t left) {
    uint32_t pmin = step_pmin, pstart = 4u * pmin;
    uint32_t ramp = BRAKE_STEPS / 10 ? BRAKE_STEPS / 10 : 1u;
    uint32_t k = done < left ? done : left;
    if (k >= ramp)
        return pmin;
    return pstart - (pstart - pmin) * k / ramp;
}
static uint32_t brake_report_at;
static bool brake_dir_up;
static uint8_t brake_source;
/* Last valid forward speed frame: speed in 0.1 % (0xFFFF = none). */
static uint16_t forward_speed_x10 = 0xffffu;
static uint32_t forward_ok_at, forward_seq, forward_speed_at;
static bool forward_stop, forward_seen, brake_report_due;
static uint32_t rear_report_id;

/* Drive one driver input "active" (opto LED on) or inactive. */
static void brake_line(GPIO_TypeDef *port, unsigned pin, bool active) {
    bool high = BRAKE_COM_GND ? active : !active;
    port->BSRR = high ? (1u << pin) : (1u << (pin + 16));
}
static void brake_set_target(int32_t steps, uint8_t source) {
    if (steps < 0)
        steps = 0;
    if (steps > (int32_t)BRAKE_STEPS)
        steps = BRAKE_STEPS;
    brake_target = steps;
    brake_source = steps ? source : BRAKE_SRC_NONE;
    brake_report_due = true;
}
static uint16_t brake_angle_x10(int32_t steps) { return (uint16_t)(steps * 900 / BRAKE_STEPS); }
/* Peak-hold toward a requested angle: up at once, down after the hold. */
static void brake_request(int32_t steps, uint8_t source) {
    brake_cmd = steps;
    if (brake_selftest != SELFTEST_DONE)
        return;
    if (steps >= brake_target && (steps != brake_target || (steps && brake_source != source)))
        brake_set_target(steps, source); /* tighten at once; easing waits for drive-off */
}
/* ---- Rear-car model (#2 simulates the following car) ----
 * Automated emergency braking: when the front car brakes at x m/s^2 (from
 * the pedal it sends over light), the rear brakes at x (1 - e^(-k/d)), d =
 * gap in metres (REAR_K_M = k, default 100 m): close -> almost x, far ->
 * gentler, never more than x so hard braking does not cascade. Otherwise a
 * gentle gap controller (<= 2 m/s^2, up to 10 % over cruise to catch up)
 * keeps the REAR_GAP_M (32 m) gap. Without a fresh optical frame (1.5 s)
 * the rear knows nothing: it keeps its speed and does not brake, so a
 * blocked beam makes it run into the front car on the web.
 * Units: m/s, m/s^2, m. 100 % = 80 km/h = 22.22 m/s. */
#ifndef REAR_K_M
#define REAR_K_M 100
#endif
#ifndef REAR_GAP_M
#define REAR_GAP_M 32
#endif
#define V_CRUISE (80.0f / 3.6f)
#define A_FRONT_BRAKE (FRONT_DECEL / 100.0f * V_CRUISE)
#define A_FRONT_ACCEL (FRONT_ACCEL / 100.0f * V_CRUISE)
#define REAR_V_MAX (1.1f * V_CRUISE)
enum { REAR_FRESH_MS = 1500u, REAR_TICK_MS = 10u };
static float front_v = V_CRUISE, front_decel, rear_v = V_CRUISE, rear_gap = REAR_GAP_M, rear_decel;
static uint32_t rear_tick_at;
static bool rear_fresh;

/* e^-u for u >= 0 without libm: e^-u = (e^(-u/16))^16, 5-term series. */
static float exp_neg(float u) {
    if (u > 30.0f)
        return 0.0f;
    float y = u / 16.0f;
    float e = 1.0f - y + y * y / 2.0f - y * y * y / 6.0f + y * y * y * y / 24.0f;
    for (int i = 0; i < 4; i++)
        e *= e;
    return e;
}
/* A new speed frame arrived. brake_x10 = front pedal 0..1000, or 0xFFFF
 * when the frame has no brake field (older #1): use the speed drop rate. */
static void brake_on_speed(uint16_t speed_x10, uint16_t brake_x10_in) {
    uint32_t now = board_ms;
    bool had = forward_speed_x10 != 0xffffu && now - forward_speed_at < RX_LINK_MS;
    if (brake_x10_in != 0xffffu) {
        uint32_t b = brake_x10_in > 1000u ? 1000u : brake_x10_in;
        front_decel = b < 20u ? 0.0f : (float)b / 1000.0f * A_FRONT_BRAKE;
    } else if (had && speed_x10 < forward_speed_x10) {
        uint32_t dt = now - forward_speed_at;
        if (dt < 50u)
            dt = 50u;
        front_decel = (float)(forward_speed_x10 - speed_x10) / 1000.0f * V_CRUISE * 1000.0f / (float)dt;
    } else
        front_decel = 0.0f;
    /* Report a new front speed within 100 ms (stale REAR_STATE caused hits). */
    if (speed_x10 != forward_speed_x10)
        brake_report_due = true;
    front_v = (float)speed_x10 / 1000.0f * V_CRUISE;
    /* The front car drives off again: let the brake come back. */
    if (had && speed_x10 > forward_speed_x10 && !forward_stop && brake_selftest == SELFTEST_DONE &&
        brake_target > brake_cmd)
        brake_set_target(brake_cmd, BRAKE_SRC_DECEL);
    forward_speed_x10 = speed_x10;
    forward_speed_at = now;
}
static void rear_model_poll(void) {
    uint32_t now = board_ms;
    if (now - rear_tick_at < REAR_TICK_MS)
        return;
    float dt = (float)(now - rear_tick_at) / 1000.0f;
    rear_tick_at = now;
    if (dt > 0.1f)
        dt = 0.1f;
    rear_fresh = forward_seen && now - forward_ok_at < REAR_FRESH_MS;
    if (rear_fresh) { /* extrapolate the front between frames */
        if (front_decel > 0.0f)
            front_v = front_v > front_decel * dt ? front_v - front_decel * dt : 0.0f;
        else if (front_v < V_CRUISE && !forward_stop)
            front_v = front_v + A_FRONT_ACCEL * dt < V_CRUISE ? front_v + A_FRONT_ACCEL * dt : V_CRUISE;
    }
    rear_gap += (front_v - rear_v) * dt;
    if (rear_gap < 0.0f)
        rear_gap = 0.0f;
    float dec = 0.0f, acc = 0.0f;
    if (rear_fresh) {
        if (front_decel > 0.0f) {
            float d = rear_gap > 0.5f ? rear_gap : 0.5f;
            dec = front_decel * (1.0f - exp_neg((float)REAR_K_M / d));
        }
        float vt = front_v + 0.2f * (rear_gap - (float)REAR_GAP_M);
        vt = vt < 0.0f ? 0.0f : vt > REAR_V_MAX ? REAR_V_MAX : vt;
        float e = vt - rear_v;
        if (e < 0.0f) {
            float c = -e * 0.5f > 2.0f ? 2.0f : -e * 0.5f;
            if (c > dec)
                dec = c;
        } else if (dec == 0.0f)
            acc = e * 0.5f > 1.5f * A_FRONT_ACCEL ? 1.5f * A_FRONT_ACCEL : e * 0.5f;
    }
    rear_v += (acc - dec) * dt;
    rear_v = rear_v < 0.0f ? 0.0f : rear_v > REAR_V_MAX ? REAR_V_MAX : rear_v;
    rear_decel = dec;
    if (brake_selftest != SELFTEST_DONE || test_pattern)
        return; /* test mode: brake_poll sweeps the motor instead */
    if (!rear_fresh) { /* no information: the brake is not used */
        brake_cmd = 0;
        if (brake_target)
            brake_set_target(0, BRAKE_SRC_NONE);
        return;
    }
    /* Stepper angle = rear braking / full front braking x 90 deg. */
    float r = dec / A_FRONT_BRAKE;
    int32_t steps = (int32_t)(r * (float)BRAKE_STEPS + 0.5f);
    brake_request(steps > (int32_t)BRAKE_STEPS ? (int32_t)BRAKE_STEPS : steps,
                  forward_stop ? BRAKE_SRC_STOP : BRAKE_SRC_DECEL);
}
static uint16_t rear_speed_x10(void) { return (uint16_t)(rear_v / V_CRUISE * 1000.0f + 0.5f); }
static void rear_state_report(void) {
    bool moving = brake_pos != brake_target;
    static uint16_t reported_rear_x10;
    uint16_t rear_x10 = rear_speed_x10();
    bool rear_changed = rear_x10 > reported_rear_x10 + 4u || rear_x10 + 4u < reported_rear_x10;
    uint32_t period = (moving || brake_report_due || rear_decel > 0.0f || rear_changed) ? 100u : 1000u;
    if (command_pending || board_ms - brake_report_at < period)
        return;
    p2_frame_t f;
    frame_init(&f, P2_REAR_STATE, 16);
    p2_put32(f.data, rear_report_id++);
    p2_put16(f.data + 4, forward_speed_x10);
    p2_put16(f.data + 6, brake_angle_x10(brake_pos));
    p2_put16(f.data + 8, brake_angle_x10(brake_target));
    p2_put16(f.data + 10, rear_x10); /* may reach 1100 (catching up) */
    f.data[12] = (rear_fresh ? 1u : 0) | (moving ? 2u : 0) | (forward_stop ? 4u : 0) |
                 (moving && brake_target < brake_pos ? 8u : 0) | 16u /* [14..15] = gap */;
    f.data[13] = brake_source;
    p2_put16(f.data + 14, (uint16_t)(rear_gap * 10.0f + 0.5f)); /* gap 0.1 m */
    if (upstream(&f)) {
        brake_report_at = board_ms;
        reported_rear_x10 = rear_x10;
        brake_report_due = moving;
    }
}
static void brake_poll(void) {
    bool link = forward_seen && board_ms - forward_ok_at < RX_LINK_MS;
    if (brake_selftest == SELFTEST_WAIT && board_ms >= 500u) {
        brake_selftest = SELFTEST_UP;
        brake_set_target(BRAKE_STEPS, BRAKE_SRC_SELFTEST);
    } else if (brake_selftest == SELFTEST_UP && brake_pos == brake_target) {
        brake_selftest = SELFTEST_DOWN;
        brake_set_target(0, BRAKE_SRC_SELFTEST);
        brake_source = BRAKE_SRC_SELFTEST;
    } else if (brake_selftest == SELFTEST_DOWN && brake_pos == 0) {
        brake_selftest = BRAKE_SELFTEST >= 2 ? SELFTEST_UP : SELFTEST_DONE;
        if (BRAKE_SELFTEST >= 2)
            brake_set_target(BRAKE_STEPS, BRAKE_SRC_SELFTEST);
        else
            brake_source = BRAKE_SRC_NONE;
    }
    (void)link;
    rear_model_poll();
    /* DMA comparison (SET_TEST): PRBS frames carry no pedal, so sweep the
     * brake 0 <-> 90 deg to keep the motor load in both measured modes. */
    if (test_pattern && brake_selftest == SELFTEST_DONE && !stepping && brake_pos == brake_target)
        brake_set_target(brake_pos ? 0 : (int32_t)BRAKE_STEPS, BRAKE_SRC_SELFTEST);
    if (stepping && !step_irq_mode && !(TIM1->CR1 & TIM_CR1_CEN)) {
        brake_pos += step_dir * burst_n; /* hardware burst finished */
        move_done += burst_n;
        stepping = false;
        brake_report_due = true;
    }
    if (!stepping && brake_pos == brake_target)
        move_done = 0; /* at rest: the next move starts slowly again */
    if (!stepping && brake_pos != brake_target) {
        bool up = brake_target > brake_pos;
        if (up != brake_dir_up)
            move_done = 0; /* reversing: ramp up from the slow period */
        if (up != brake_dir_up) {
            brake_dir_up = up;
            brake_line(GPIOB, BRAKE_DIR_PIN, up != (BRAKE_DIR_INVERT != 0));
            board_delay_us(20); /* DIR setup before the step edge */
        }
        uint32_t travel_ms = BRAKE_SELFTEST >= 2 ? 2000u : BRAKE_TRAVEL_MS;
        uint32_t pmin = travel_ms * 1000u / BRAKE_STEPS; /* us */
        if (pmin < 2u * BRAKE_PULSE_US)
            pmin = 2u * BRAKE_PULSE_US;
        step_pmin = pmin;
        int32_t left = up ? brake_target - brake_pos : brake_pos - brake_target;
        uint32_t period = ramp_period(move_done, (uint32_t)left);
        bool ramping = period > pmin;
        step_dir = up ? 1 : -1;
        TIM1->CR1 = 0;
        TIM1->DIER = 0;
        TIM1->ARR = period - 1u;
        TIM1->CCR1 = period - BRAKE_PULSE_US; /* PWM2: pulse at the period end */
        TIM1->CNT = 0;
        if (board_mode) {
            int32_t cap = ramping ? BRAKE_RAMP_BURST : BRAKE_BURST;
            /* do not run a fast burst into the deceleration zone */
            int32_t ramp_left = left - (int32_t)(BRAKE_STEPS / 10);
            if (!ramping && ramp_left > 0 && ramp_left < cap)
                cap = ramp_left;
            burst_n = (uint8_t)(left > cap ? cap : left);
            TIM1->RCR = burst_n - 1u;
            TIM1->EGR = TIM_EGR_UG; /* load ARR/CCR1/RCR, URS keeps UIF clear */
            TIM1->SR = 0;
            step_irq_mode = false;
            stepping = true;
            TIM1->CR1 = TIM_CR1_URS | TIM_CR1_OPM | TIM_CR1_CEN;
        } else {
            TIM1->RCR = 0;
            TIM1->EGR = TIM_EGR_UG;
            TIM1->SR = 0;
            step_irq_mode = true;
            stepping = true;
            TIM1->DIER = TIM_DIER_UIE;
            TIM1->CR1 = TIM_CR1_URS | TIM_CR1_ARPE | TIM_CR1_CEN; /* ISR reshapes ARR */
        }
    }
    brake_line(GPIOB, BRAKE_EN_PIN, BRAKE_EN_FREE && brake_pos == 0 && brake_target == 0);
    rear_state_report();
}
/* DMA OFF: one interrupt per STP pulse; stop on target or reversal. */
void brake_step_irq(void) {
    if (!(TIM1->SR & TIM_SR_UIF))
        return;
    TIM1->SR = ~TIM_SR_UIF;
    if (!step_irq_mode || !stepping)
        return;
    brake_pos += step_dir;
    move_done++;
    brake_report_due = true;
    int32_t pos = brake_pos, target = brake_target;
    if (pos == target || (step_dir > 0) != (target > pos)) {
        TIM1->CR1 = 0; /* stopped right after an update: CNT = 0, line idle */
        TIM1->DIER = 0;
        stepping = false;
        return;
    }
    uint32_t left = (uint32_t)(step_dir > 0 ? target - pos : pos - target);
    uint32_t p = ramp_period(move_done, left); /* preloaded: next period */
    TIM1->ARR = p - 1u;
    TIM1->CCR1 = p - BRAKE_PULSE_US;
}
static void demodulated(const uint8_t *body, uint32_t start, uint8_t spc, bool inverse, void *ctx) {
    (void)ctx;
    p2_frame_t f;
    frame_init(&f, P2_RX_CANDIDATE, 36);
    p2_put32(f.data, candidate_id++);
    p2_put32(f.data + 4, p2_u32(body + 6));
    p2_put32(f.data + 8, start);
    p2_put32(f.data + 12, (uint32_t)spc << 16);
    bool header = body[0] == 1 && body[11] == 16 && p2_u16(body + 2) == run_id &&
                  p2_u16(body + 4) == epoch && body[10] == rate_id;
    uint16_t status = (header ? 1 : 0) | 2u | (prj2_crc8(body, 28) == body[28] ? 4u : 0) |
                      (inverse ? 8u : 0) | (test_pattern ? 16u : 0);
    p2_put16(f.data + 16, status);
    f.data[18] = 16;
    for (unsigned i = 0; i < 16; i++)
        f.data[19 + i] = body[12 + i];
    f.data[35] = body[28];
    upstream(&f);
    if (!(status & 4u)) {
        rx.crc++;
        rx_event(RXE_CRC);
    } else if (!header) {
        rx.header++;
        rx_event(RXE_HEADER);
    } else {
        rx.ok++;
        rx.last_ok = board_ms;
        rx.seen_ok = true;
        rx.inverted = inverse;
        forward_ok_at = board_ms;
        forward_seen = true;
        forward_seq = p2_u32(body + 6);
        /* Speed frame: payload flags (bytes 8..9) bit13, speed % at 2..3,
         * bit14 = front STOP. PRBS test frames carry no speed. */
        uint16_t flags = p2_u16(body + 12 + 8);
        if (!(body[1] & 2u) && (flags & (1u << 13))) {
            uint16_t pct = p2_u16(body + 12 + 2);
            forward_stop = (flags & (1u << 14)) != 0;
            if (flags & (1u << 15)) {
                /* bit15: [4..5] brake x10, [6..7] speed x10 */
                uint16_t sx10 = p2_u16(body + 12 + 6);
                brake_on_speed(sx10 > 1000u ? 1000u : sx10, p2_u16(body + 12 + 4));
            } else
                brake_on_speed((uint16_t)((forward_stop ? 0u : (pct > 100u ? 100u : pct)) * 10u),
                               0xffffu);
        }
    }
}
static void wave_poll(void) {
    if (paused || command_pending || !wave_active)
        return;
    if (wave_wait) {
        if (board_ms - wave_sent_at > 100) {
            if (++wave_retry > 3) {
                wave_active = wave_wait = false;
                scope_skipped++;
            } else if (uart_send(0, &wave_frame))
                wave_sent_at = board_ms;
        }
        return;
    }
    if (wave_offset >= 256) {
        wave_active = false;
        return;
    }
    unsigned n = 256 - wave_offset;
    if (n > 43)
        n = 43;
    frame_init(&wave_frame, P2_WAVE, 18 + 2 * n);
    p2_put32(wave_frame.data, wave_id);
    p2_put32(wave_frame.data + 4, wave_start);
    p2_put32(wave_frame.data + 8, 64000);
    p2_put16(wave_frame.data + 12, 256);
    p2_put16(wave_frame.data + 14, wave_offset);
    wave_frame.data[16] = n;
    for (unsigned i = 0; i < n; i++)
        p2_put16(wave_frame.data + 18 + 2 * i, wave[wave_offset + i]);
    if (uart_send(0, &wave_frame)) {
        wave_wait = true;
        wave_sent_at = board_ms;
        wave_retry = 0;
    }
}
#endif
#if NODE == 3
#define REFERENCES 32u
typedef struct {
    uint32_t seq, deadline;
    uint8_t payload[16], rate, flags;
    bool valid, done, matched, missing;
} reference_t;
static reference_t refs[REFERENCES];
static prj2_ber_t ber;
static uint32_t confirmed, missing, unaligned, reference_forwarded;
static uint16_t capture[256], magnitudes[129], capture_mask;
static uint32_t capture_id, capture_first, fft_id;
static unsigned capture_count;
static bool capture_valid;
static uint32_t last_candidate_start, last_candidate_chip;
static uint8_t last_packet[35];
static bool have_candidate;
static int32_t snr_mdb;
static bool snr_valid;
static uint32_t amc_at, amc_id = 0x80000000u;
static unsigned good_windows;
static unsigned fft_offset = 129;
/* Frames the PC needs promptly (wired reference of an input-driven frame and
 * optical candidates). If the gateway queue is full they wait here and are
 * retried before any new waveform chunk is accepted. */
static p2_frame_t pending_reference, pending_candidate;
static bool reference_waiting, candidate_waiting;
static bool priority_waiting(void) { return reference_waiting || candidate_waiting; }
static void priority_poll(void) {
    if (reference_waiting && gateway_send(&pending_reference)) {
        reference_waiting = false;
        reference_forwarded = board_ms;
    }
    if (candidate_waiting && gateway_send(&pending_candidate))
        candidate_waiting = false;
}
/* Speed (bit 13) or direction message (bits 8..10) payloads from the
 * TX_ON_INPUT builds: the PC compares them with the optical copy, so forward
 * each one instead of the 1 Hz sample used for continuous transmission. */
static bool reference_is_event(const p2_frame_t *f) {
    if (test_pattern)
        return false;
    uint16_t flags = p2_u16(f->data + 6 + 8);
    return (flags & ((1u << 13) | (7u << 8))) != 0;
}
static void analyze_candidate(p2_frame_t *f) {
    if (f->length != 36 || f->data[18] != 16)
        return;
    uint32_t seq = p2_u32(f->data + 4);
    reference_t *r = &refs[seq % REFERENCES];
    if (!r->valid || r->seq != seq || r->matched || r->missing) {
        unaligned++;
        return;
    }
    uint16_t status = p2_u16(f->data + 16);
    if ((status & 3u) != 3u) {
        unaligned++;
        return;
    }
    prj2_ber_add(&ber, r->payload, f->data + 19, 16, true, !!(status & 4));
    r->matched = true;
    last_candidate_start = p2_u32(f->data + 8);
    last_candidate_chip = p2_u32(f->data + 12);
    have_candidate = true;
    p2_optical_packet(last_packet, run_id, epoch, r->seq, r->rate, r->flags, r->payload);
    snr_valid = capture_valid && p2_ook_snr(capture, capture_first, last_packet,
                                            last_candidate_start, last_candidate_chip, &snr_mdb);
}
static void analyze_wave(p2_frame_t *f) {
    if (f->length < 18 || p2_u16(f->data + 12) != 256 || p2_u32(f->data + 8) != 64000)
        return;
    unsigned offset = p2_u16(f->data + 14), n = f->data[16];
    if (n > 43 || offset + n > 256 || f->length != 18 + 2 * n)
        return;
    uint32_t id = p2_u32(f->data);
    if (id != capture_id || offset == 0) {
        capture_id = id;
        capture_first = p2_u32(f->data + 4);
        capture_count = capture_mask = 0;
        capture_valid = false;
    }
    if (offset != capture_count)
        return;
    for (unsigned i = 0; i < n; i++)
        capture[offset + i] = p2_u16(f->data + 18 + 2 * i);
    capture_count += n;
    if (capture_count == 256) {
        capture_valid = true;
        if ((id & 1u) == 0 && fft_offset >= 129) {
            p2_fft256(capture, magnitudes);
            fft_id = id;
            fft_offset = 0;
        }
        snr_valid =
            have_candidate && p2_ook_snr(capture, capture_first, last_packet, last_candidate_start,
                                         last_candidate_chip, &snr_mdb);
    }
}
static void fft_poll(void) {
    if (fft_offset >= 129 || paused || command_pending)
        return;
    unsigned n = 129 - fft_offset;
    if (n > 44)
        n = 44;
    p2_frame_t f;
    frame_init(&f, P2_FFT, 16 + 2 * n);
    p2_put32(f.data, fft_id);
    p2_put32(f.data + 4, 64000);
    p2_put16(f.data + 8, 256);
    p2_put16(f.data + 10, fft_offset);
    f.data[12] = n;
    for (unsigned i = 0; i < n; i++)
        p2_put16(f.data + 16 + 2 * i, magnitudes[fft_offset + i]);
    if (gateway_send(&f))
        fft_offset += n;
}
static void references_reset(void) {
    for (unsigned i = 0; i < REFERENCES; i++)
        refs[i].valid = false;
    prj2_ber_reset(&ber);
    confirmed = missing = unaligned = 0;
    have_candidate = capture_valid = snr_valid = false;
    reference_waiting = candidate_waiting = false;
    fft_offset = 129;
    reference_valid = true;
}
static void references_poll(void) {
    for (unsigned i = 0; i < REFERENCES; i++) {
        reference_t *r = &refs[i];
        if (r->valid && r->done && !r->matched && !r->missing &&
            (int32_t)(board_ms - r->deadline) > 0) {
            r->missing = true;
            missing++;
        }
    }
}
#endif

static void reset_epoch(void) {
    for (unsigned i = 0; i < 128; i++)
        sequences[i] = 0;
    reference_valid = true;
    scope_skipped = 0;
    diagnostic.valid = false;
    cpu_previous = prj2_probe_snapshot();
    last_metrics = board_ms;
#if NODE == 1
    was_emitting = false;
    optical_seq = 0;
    stop_pressed = false;
    sent_pedal = sent_drive_pct = 0xff;
#elif NODE == 2
    p2_demod_init(&demod, rate_id);
    rx_reset();
    wave_active = wave_wait = false;
    wave_id = 0;
    scope_time = board_ms;
#else
    references_reset();
#endif
}
static void local_begin(void) {
    uint8_t op = command.data[4];
    paused = true;
    adc_stop();
    if (op == P2_STOP) {
        local_started = local_finished = true;
        return;
    }
    run_id = command.run;
    epoch = p2_u16(command.data + 8);
    uart_errors = dma_errors = protocol_errors = transport_gaps = 0;
    if (op == P2_SET_MODE)
        board_mode = command.data[5];
    if (op == P2_SET_RATE)
        rate_id = command.data[6];
    if (op == P2_SET_TEST)
        test_pattern = command.data[5] != 0;
    if (op == P2_SET_AMC)
        amc = command.data[5] != 0;
    uart_mode(board_mode);
    gateway_mode(board_mode);
    reset_epoch();
    local_started = true;
    if (op == P2_CALIBRATE) {
        quiet_calibration = true;
        cal_index = 0;
        cal_time = board_ms;
        cal_previous = prj2_probe_snapshot();
        return;
    }
    adc_start(board_mode);
    if (op == P2_DIAGNOSTIC && NODE == 2) {
        if (prj2_trigger_diag_start(1125)) {
            diag_time = board_ms;
            return;
        }
        diagnostic.valid = false;
    }
    local_finished = true;
}
static void receive_command(p2_frame_t *f) {
    if (f->length != 10 || f->data[4] < 1 || f->data[4] > 9 || f->data[5] > 1 || f->data[6] > 2)
        return;
    uint32_t id = p2_u32(f->data);
    if (last_applied_id == id && last_applied_run == f->run) {
        ack(id, P2_ACK_APPLIED, 0);
        return;
    }
    if (command_pending) {
        ack(id, id == command_id ? P2_ACK_PENDING : P2_ACK_FAILED, id == command_id ? 0 : 1);
        return;
    }
    if (f->data[4] == P2_GET_STATUS) {
        hello();
        send_metrics(false);
        ack(id, P2_ACK_APPLIED, 0);
        return;
    }
    if (f->data[4] == P2_START) {
        paused = false;
        last_applied_id = id;
        last_applied_run = f->run;
        ack(id, P2_ACK_APPLIED, 0);
        return;
    }
    command = *f;
    command_id = id;
    command_started = board_ms;
    command_pending = true;
    local_started = local_finished = false;
    command_mask = 0;
#if NODE == 3
    child_seen = 0;
#endif
#if NODE == 3
    command.source = 3;
    command.seq = sequences[P2_CONTROL]++;
    resume_active = false; /* a new command supersedes the previous resume */
    forward_missing(&command, 0);
    forward_at = board_ms;
#endif
    ack(id, P2_ACK_PENDING, 0);
}
static void command_poll(void) {
    if (!command_pending)
        return;
    if (board_ms - command_started > 14000) {
#if NODE == 3
        ack(command_id, P2_ACK_FAILED, timeout_reason());
#else
        ack(command_id, P2_ACK_FAILED, 2);
#endif
        command_pending = false;
        paused = true;
        optical_stop();
        return;
    }
    if (!local_started) {
        if (optical_busy() || !uart_idle() || !gateway_idle())
            return;
#if NODE == 1
        if (was_emitting)
            return;
#endif
#if NODE == 3
        if (command_mask != 3) {
            if (board_ms - forward_at >= CHILD_RETRY_MS) {
                forward_at = board_ms;
                forward_missing(&command, command_mask);
            }
            return;
        }
#elif NODE == 2
        if (board_ms - command_started < 320)
            return;
#endif
        local_begin();
    }
    uint8_t op = command.data[4];
    if (op == P2_CALIBRATE && !local_finished && board_ms - cal_time >= 1000) {
        prj2_probe_snapshot_t s = prj2_probe_snapshot();
        cal_samples[cal_index++] = (prj2_cpu_window_t){s.idle_loops - cal_previous.idle_loops,
                                                       s.cycles - cal_previous.cycles};
        cal_previous = s;
        cal_time = board_ms;
        if (cal_index == 3) {
            unsigned order[3] = {0, 1, 2};
            for (unsigned i = 0; i < 3; i++)
                for (unsigned j = i + 1; j < 3; j++)
                    if ((uint64_t)cal_samples[order[i]].idle_loops *
                            cal_samples[order[j]].elapsed_cycles >
                        (uint64_t)cal_samples[order[j]].idle_loops *
                            cal_samples[order[i]].elapsed_cycles) {
                        unsigned t = order[i];
                        order[i] = order[j];
                        order[j] = t;
                    }
            baseline = cal_samples[order[1]];
            uint64_t lo =
                (uint64_t)cal_samples[order[0]].idle_loops * cal_samples[order[2]].elapsed_cycles;
            uint64_t hi =
                (uint64_t)cal_samples[order[2]].idle_loops * cal_samples[order[0]].elapsed_cycles;
            baseline_stable = lo > 0 && hi - lo <= lo / 50u;
            quiet_calibration = false;
            adc_start(board_mode);
            cpu_previous = prj2_probe_snapshot();
            last_metrics = board_ms;
            local_finished = true;
        }
    }
    if (op == P2_DIAGNOSTIC && NODE == 2 && !local_finished && board_ms - diag_time >= 20) {
        prj2_trigger_diag_stop();
        diagnostic = prj2_trigger_diag_result();
        send_metrics(true);
        local_finished = true;
    }
    if (!local_finished)
        return;
    last_applied_id = command_id;
    last_applied_run = run_id;
    ack(command_id, P2_ACK_APPLIED, 0);
    command_pending = false;
#if NODE == 3
    paused = op == P2_STOP;
    if (!paused) {
        resume_frame = command;
        resume_id = command_id ^ 0x40000000u;
        p2_put32(resume_frame.data, resume_id);
        resume_frame.data[4] = P2_START;
        resume_frame.epoch = epoch;
        resume_frame.seq = sequences[P2_CONTROL]++;
        resume_mask = 0;
        resume_active = true;
        resume_started = resume_at = board_ms;
        forward_missing(&resume_frame, 0);
    }
#endif
}
static void process_frame(unsigned link, p2_frame_t *f) {
    if (f->type == P2_CONTROL) {
        receive_command(f);
        return;
    }
#if NODE == 2
    if (f->run == run_id && f->epoch == epoch && f->type == P2_CREDIT && f->length == 8 &&
        f->data[0] == P2_WAVE && wave_wait && p2_u32(f->data + 4) == wave_frame.seq) {
        wave_offset += wave_frame.data[16];
        wave_wait = false;
    }
#elif NODE == 3
    if (f->type == P2_ACK && f->length == 8 && command_pending && link < 2 &&
        p2_u32(f->data) == command_id)
        child_seen |= 1u << link;
    if (f->type == P2_ACK && f->length == 8 && f->data[4] == P2_ACK_APPLIED && link < 2) {
        uint32_t id = p2_u32(f->data);
        if (command_pending && id == command_id) {
            command_mask |= 1u << link;
            return;
        }
        if (resume_active && id == resume_id) {
            resume_mask |= 1u << link;
            return;
        }
    }
    if (f->type == P2_RX_STATUS || f->type == P2_REAR_STATE) {
        /* #2 receiver and brake reports: display only, no BER ledger. */
        gateway_send(f);
        return;
    }
    if (f->type == P2_HELLO || f->type == P2_METRICS || f->type == P2_ERROR) {
        if (f->type == P2_METRICS && (f->source == 1 || f->source == 2) && f->run == run_id &&
            f->epoch == epoch && f->length >= 68 && f->data[4] == 0 &&
            !(p2_u32(f->data + 64) & 8))
            reference_valid = false;
        if (!gateway_send(f))
            scope_skipped++;
        return;
    }
    if (f->run != run_id || f->epoch != epoch)
        return;
    if (f->type == P2_TX_REFERENCE && f->length == 22) {
        uint32_t seq = p2_u32(f->data);
        reference_t *r = &refs[seq % REFERENCES];
        if (!r->valid || r->seq != seq) {
            *r = (reference_t){.valid = true,
                               .seq = seq,
                               .rate = f->data[4],
                               .flags =
                                   (board_mode ? 1 : 0) | (test_pattern ? 2 : 0) | (amc ? 4 : 0)};
            for (unsigned i = 0; i < 16; i++)
                r->payload[i] = f->data[6 + i];
        }
        if (!paused && !command_pending)
            credit(link, P2_TX_REFERENCE, seq); /* Compatibility with older TX firmware. */
        if (reference_is_event(f) || board_ms - reference_forwarded >= 1000) {
            if (gateway_send(f))
                reference_forwarded = board_ms;
            else if (reference_is_event(f)) {
                pending_reference = *f; /* newest event wins */
                reference_waiting = true;
            }
        }
    } else if (f->type == P2_TX_DONE && f->length == 4) {
        uint32_t seq = p2_u32(f->data);
        reference_t *r = &refs[seq % REFERENCES];
        if (!r->valid || r->seq != seq) {
            reference_valid = false;
        } else if (!r->done) {
            r->done = true;
            r->deadline = board_ms + 1000;
            confirmed++;
        }
    } else if (f->type == P2_RX_CANDIDATE) {
        analyze_candidate(f);
        if (!gateway_send(f)) {
            pending_candidate = *f;
            candidate_waiting = true;
        }
    } else if (f->type == P2_WAVE) {
        /* Without a credit #2 retries this chunk 100 ms later. */
        if (!priority_waiting() && gateway_send(f)) {
            analyze_wave(f);
            credit(link, P2_WAVE, f->seq);
        }
    }
#endif
    (void)link;
}
static void send_metrics(bool is_diag) {
    prj2_probe_snapshot_t s = prj2_probe_snapshot();
    prj2_cpu_window_t w = {s.idle_loops - cpu_previous.idle_loops, s.cycles - cpu_previous.cycles};
    prj2_cpu_result_t c = prj2_cpu_estimate(baseline, w);
    uint32_t e = adc_expected(), r = adc_retrieved(), consumed = adc_consumed;
    if (NODE == 2 && r <= e) {
        /* An incomplete current half is buffered work, not consumer loss.
         * Only report after completed halves have been handled; trim the
         * same in-flight suffix from E and R, retaining acquisition loss. */
        uint32_t in_flight = r % 256u;
        e -= in_flight;
        r -= in_flight;
    }
    bool countvalid = adc_counts_valid() && adc_report_ready() && r <= e && consumed <= r;
    uint32_t flags =
        (c.valid ? 1u : 0) | (countvalid ? 2u : 0) | (is_diag && diagnostic.valid ? 4u : 0) |
        (reference_valid && uart_errors == 0 && protocol_errors == 0 && transport_gaps == 0 ? 8u
                                                                                            : 0) |
        (baseline_stable ? 16u : 0);
    p2_frame_t f;
    frame_init(&f, P2_METRICS, 68);
    if (is_diag)
        f.flags |= P2_F_DIAG;
    p2_put32(f.data, window_id);
    f.data[4] = 0;
    f.data[5] = 2;
    f.data[6] = board_mode;
    f.data[7] = NODE;
    uint32_t values[15] = {w.elapsed_cycles,
                           72000000,
                           w.idle_loops,
                           baseline.idle_loops,
                           baseline.elapsed_cycles,
                           e,
                           r,
                           consumed,
                           adc_overwrite,
                           dma_errors,
                           uart_errors,
                           protocol_errors,
                           transport_gaps,
                           scope_skipped,
                           flags};
    for (unsigned i = 0; i < 15; i++)
        p2_put32(f.data + 8 + 4 * i, values[i]);
    upstream(&f);
    frame_init(&f, P2_METRICS, 88);
    if (is_diag)
        f.flags |= P2_F_DIAG;
    p2_put32(f.data, window_id++);
    f.data[4] = 1;
    f.data[5] = 2;
    f.data[6] = board_mode;
    f.data[7] = NODE;
#if NODE == 3
    p2_put32(f.data + 8, confirmed);
    p2_put32(f.data + 12, ber.aligned_frames);
    p2_put64(f.data + 16, ber.compared_bits);
    p2_put64(f.data + 24, ber.error_bits);
    p2_put32(f.data + 32, ber.aligned_crc_bad);
    p2_put32(f.data + 36, missing);
    p2_put32(f.data + 40, unaligned);
    p2_put32(f.data + 44, sensor[0]);
    p2_put32(f.data + 48, (uint32_t)snr_mdb);
    p2_put32(f.data + 52, snr_valid);
#endif
    if (is_diag) {
        p2_put32(f.data + 56, diagnostic.periods.n);
        p2_put32(f.data + 60, diagnostic.periods.min_error);
        p2_put32(f.data + 64, diagnostic.periods.max_error);
        p2_put64(f.data + 68, (uint64_t)diagnostic.periods.sum_error);
        p2_put64(f.data + 76, diagnostic.periods.sum_error_sq);
        p2_put32(f.data + 84, diagnostic.overcapture_events);
    }
    upstream(&f);
    cpu_previous = s;
    last_metrics = board_ms;
}
#if NODE == 3
static void automatic_rate(void) {
    if (!amc || paused || command_pending || board_ms - amc_at < 2000)
        return;
    amc_at = board_ms;
    uint8_t target = rate_id;
    bool bad = (ber.compared_bits && ber.error_bits * 100 > ber.compared_bits) ||
               (confirmed && missing * 20 > confirmed) || sensor[0] > 4080;
    if (bad) {
        good_windows = 0;
        if (target)
            target--;
    } else if (ber.compared_bits >= 4096 && ber.error_bits * 1000 < ber.compared_bits && !missing) {
        if (++good_windows >= 3 && target < 2) {
            target++;
            good_windows = 0;
        }
    }
    if (target != rate_id) {
        p2_frame_t f;
        frame_init(&f, P2_CONTROL, 10);
        p2_put32(f.data, ++amc_id);
        f.data[4] = P2_SET_RATE;
        f.data[5] = board_mode;
        f.data[6] = target;
        p2_put16(f.data + 8, epoch + 1);
        receive_command(&f);
    }
}
static void button_poll(void) {
    static uint32_t changed, down;
    static bool raw_previous, stable, long_sent;
    bool raw = !(GPIOC->IDR & (1u << 13));
    if (raw != raw_previous) {
        raw_previous = raw;
        changed = board_ms;
    }
    if (board_ms - changed < 30)
        return;
    if (raw != stable) {
        stable = raw;
        if (raw) {
            down = board_ms;
            long_sent = false;
        } else if (!long_sent && !command_pending) {
            p2_frame_t f;
            frame_init(&f, P2_CONTROL, 10);
            p2_put32(f.data, ++amc_id);
            f.data[4] = P2_SET_MODE;
            f.data[5] = !board_mode;
            f.data[6] = rate_id;
            p2_put16(f.data + 8, epoch + 1);
            receive_command(&f);
        }
    }
    if (stable && !long_sent && board_ms - down >= 1500) {
        long_sent = true;
        p2_frame_t f;
        frame_init(&f, P2_CONTROL, 10);
        p2_put32(f.data, ++amc_id);
        f.data[4] = 10;
        upstream(&f); /* UI starts/cancels its experiment. */
    }
}
#endif
int main(void) {
    if (!board_init())
        board_error(1);
    cpu_previous = prj2_probe_snapshot();
#if NODE == 2
    p2_demod_init(&demod, rate_id);
#endif
    hello();
    for (;;) {
        bool worked = false;
        board_poll();
        for (unsigned link = 0; link < (NODE == 3 ? 2u : 1u); link++)
            while (uart_receive(link, &received)) {
                process_frame(link, &received);
                worked = true;
            }
        if (NODE == 3 && gateway_receive(&received)) {
            if (received.source == 0 && received.type == P2_CONTROL)
                receive_command(&received);
            worked = true;
        }
        uint32_t first;
        if ((!command_pending || !local_started) && adc_half(block, &first)) {
#if NODE == 1
            slider_update(block, 16);
#elif NODE == 2
            if (demod.index != first) {
                p2_demod_init(&demod, rate_id);
                demod.index = first;
                reference_valid = false;
            }
            p2_demod_samples(&demod, block, 256, demodulated, 0);
            rx_block(block, 256);
            if (board_ms - scope_time >= 50) {
                scope_time = board_ms;
                if (!wave_active) {
                    for (unsigned i = 0; i < 256; i++)
                        wave[i] = block[i];
                    wave_start = first;
                    wave_id++;
                    wave_offset = 0;
                    wave_active = true;
                } else
                    scope_skipped++;
            }
#else
            sensor[0] = block[15];
#endif
            worked = true;
        }
        if (board_ms != control_tick) {
            control_tick = board_ms;
            command_poll();
        }
#if NODE == 2
        rx_report_poll();
#endif
#if NODE == 1
        tx_poll();
        GPIOB->BSRR = board_mode ? (1u << 8) : (1u << (8 + 16));
#elif NODE == 2
        wave_poll();
        brake_poll();
#else
        priority_poll();
        resume_poll();
        references_poll();
        fft_poll();
        automatic_rate();
        button_poll();
#endif
        if (!command_pending) {
            if (board_ms - last_hello >= 1000)
                hello();
            if (!paused && board_ms - last_metrics >= 1000 && (NODE != 2 || adc_report_ready()))
                send_metrics(false);
        }
        if (!worked)
            prj2_probe_idle_once();
    }
}
