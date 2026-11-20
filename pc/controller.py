"""Nonblocking experiment controller, usable with Qt or a headless event loop."""

from __future__ import annotations
import random, secrets, struct, time
from collections import deque
import numpy as np
from .protocol import *
from .core import AppState


class SimTransport:
    """Explicit synthetic device; exercises the same encoded wire and ACK path."""

    def __init__(self):
        self.parser = StreamParser()
        self.out = bytearray()
        self.mode = 1
        self.rate = 2
        self.run = 1
        self.epoch = 0
        self.seq = {}
        self.next_hello = 0
        self.next_metrics = 0
        self.started = time.monotonic()
        self.window = 0
        self.capture = 0
        self.cached = {}
        self.pending = []
        self.diag = False
        self.paused = False

    def emit(self, typ, node, payload, flags=None):
        key = (node, typ)
        seq = self.seq.get(key, 0)
        self.seq[key] = seq + 1
        self.out.extend(
            encode(
                Frame(
                    typ,
                    node,
                    self.mode if flags is None else flags,
                    self.run,
                    self.epoch,
                    seq,
                    int(time.monotonic() * 1e6) & 0xFFFFFFFF,
                    payload,
                )
            )
        )

    def write(self, data):
        for f in self.parser.feed(data, time.monotonic()):
            if f.type != CONTROL or len(f.data) != 10:
                continue
            cid, op, mode, rate, _, target = struct.unpack("<IBBBBH", f.data)
            key = (f.run, cid)
            if key in self.cached:
                self.out.extend(self.cached[key])
                continue
            self.run = f.run
            if op not in (GET_STATUS, STOP, START):
                self.epoch = target
                self.started = time.monotonic()
            if op == SET_MODE:
                self.mode = mode
            if op == SET_RATE:
                self.rate = rate
            if op == STOP:
                self.paused = True
            elif op != GET_STATUS:
                self.paused = False
            if op == DIAGNOSTIC:
                self.diag = True
            self.next_metrics = 0
            ack = encode(
                Frame(
                    ACK,
                    3,
                    self.mode,
                    self.run,
                    self.epoch,
                    cid,
                    0,
                    struct.pack("<IBBH", cid, 1, 0, self.epoch),
                )
            )
            self.cached[key] = ack
            self.pending.append((time.monotonic() + 0.04, ack))
        return len(data)

    def read(self, n):
        now = time.monotonic()
        for deadline, data in list(self.pending):
            if now >= deadline:
                self.out.extend(data)
                self.pending.remove((deadline, data))
        if now >= self.next_hello:
            self.next_hello = now + 1
            for node in (1, 2, 3, 4):
                self.emit(
                    HELLO,
                    node,
                    struct.pack(
                        "<IHHI", node, 1, 15, 16000000 if node == 4 else 72000000
                    ),
                )
        if now >= self.next_metrics:
            self.next_metrics = now + 0.1
            self.window += 1
            frames = max(1, int((now - self.started) * 10))
            bits = frames * 128
            errors = (frames // 12) * (1 if self.mode else 2)
            for node in (1, 2, 3):
                flags = (
                    0x1B
                    | (4 if self.diag and node == 2 else 0)
                    | (2 if node == 2 else 0)
                )
                prefix = struct.pack("<IBBBB", self.window, 0, 2, self.mode, node)
                values = [
                    7200000,
                    72000000,
                    78000 if self.mode else 50000,
                    1000000,
                    72000000,
                    frames * 6400 if node == 2 else 0,
                    frames * 6400 if node == 2 else 0,
                    frames * 6400 if node == 2 else 0,
                    0,
                    0,
                    0,
                    0,
                    0,
                    0,
                    flags,
                ]
                self.emit(
                    METRICS,
                    node,
                    prefix + struct.pack("<15I", *values),
                    self.mode | (2 if self.diag else 0),
                )
                values = [
                    frames if node == 3 else 0,
                    frames if node == 3 else 0,
                    bits if node == 3 else 0,
                    errors if node == 3 else 0,
                    errors if node == 3 else 0,
                    0,
                    0,
                    1500,
                    24000,
                    1 if node == 3 else 0,
                    1280 if self.diag and node == 2 else 0,
                    0,
                    0,
                    0,
                    0,
                    0,
                ]
                self.emit(
                    METRICS,
                    node,
                    struct.pack("<IBBBB", self.window, 1, 2, self.mode, node)
                    + struct.pack("<IIQQIIIIiIIiiqQI", *values),
                    self.mode | (2 if self.diag else 0),
                )
            self.diag = False
            if not self.paused:
                self.capture += 1
                x = (
                    1700
                    + 800 * np.sin(2 * np.pi * np.arange(256) * (4 << self.rate) / 256)
                ).astype("<u2")
                for off in range(0, 256, 43):
                    v = x[off : off + 43]
                    self.emit(
                        WAVE,
                        2,
                        struct.pack(
                            "<IIIHHBB",
                            self.capture,
                            frames * 256,
                            64000,
                            256,
                            off,
                            len(v),
                            0,
                        )
                        + v.tobytes(),
                    )
                y = (
                    np.abs(
                        np.fft.rfft((x.astype(float) - np.mean(x)) * np.hanning(256))
                    )
                    / 256
                ).astype("<u2")
                for off in range(0, 129, 44):
                    v = y[off : off + 44]
                    self.emit(
                        FFT,
                        3,
                        struct.pack(
                            "<IIHHBBH", self.capture, 64000, 256, off, len(v), 0, 0
                        )
                        + v.tobytes(),
                    )
        data = bytes(self.out[:n])
        del self.out[:n]
        return data

    def close(self):
        pass


class Controller:
    def __init__(self, args, transport=None):
        self.args = args
        self.state = AppState(secrets.randbelow(65534) + 1, args.simulate)
        self.parser = StreamParser()
        self.queue = deque()
        self.pending = None
        self.write_buffer = bytearray()
        self.transport = transport
        self.status = "Waiting for HELLO from nodes 1–4"
        self.epoch = 0
        self.command_id = 0
        self.started = time.monotonic()
        self.auto = False
        self.stage = "idle"
        self.deadline = 0
        self.finished = False
        self.failed = False
        self.trial = -1
        self.measure_start = 0
        self.measure_epoch = None
        self.auto_requested = not args.no_auto
        self.bound = False
        self.plan = []
        self.close_saved = False
        if self.transport is None:
            if args.simulate:
                self.transport = SimTransport()
            elif args.port:
                import serial

                self.transport = serial.Serial(
                    args.port, args.baud, timeout=0, write_timeout=0
                )
        if self.auto_requested:
            self.start_auto()

    def enqueue(self, op, mode=None, rate=None, done=None):
        if self.transport is None:
            raise RuntimeError("No serial connection")
        mode = self.state.mode if mode is None else mode
        rate = self.state.rate if rate is None else rate
        self.command_id += 1
        if op not in (STOP, GET_STATUS, START):
            self.epoch = (self.epoch + 1) & 65535
        cid = self.command_id
        f = Frame(
            CONTROL,
            0,
            0,
            self.state.run_id,
            self.epoch,
            cid,
            0,
            control_payload(cid, op, mode, rate, self.epoch),
        )
        self.queue.append(
            dict(frame=f, id=cid, op=op, mode=mode, rate=rate, done=done, attempt=0)
        )

    def _start_command(self, now):
        if self.pending or not self.queue:
            return
        self.pending = self.queue.popleft()
        self._retry(now)

    def _retry(self, now):
        p = self.pending
        p["attempt"] += 1
        p["deadline"] = now + (20 if p["op"] == CALIBRATE else 4)
        self.write_buffer.extend(encode(p["frame"]))

    def command_frame(self, f, now):
        if (
            f.type == CONTROL
            and f.source == 3
            and len(f.data) == 10
            and f.data[4] == 10
        ):
            if self.auto:
                self.cancel("Physical button canceled automatic test")
            else:
                self.start_auto()
            return
        if f.type != ACK or f.source != 3 or not self.pending:
            return
        cid, state, reason, applied = parse_ack(f.data)
        p = self.pending
        status_probe = p.get("status_probe", False)
        if not status_probe and f.run != self.state.run_id:
            return
        if cid != p["id"] or state == ACK_PENDING:
            return
        if state == ACK_FAILED:
            if reason == 1:
                # A firmware-initiated adaptive-rate change may be in flight.
                # Retry the same ID after it finishes, within the normal limit.
                p["deadline"] = now + 1.0
                self.status = "Coordinator busy; waiting to retry the same command"
                return
            self.abort(f"Command {cid} rejected (reason {reason})")
            return
        if state != ACK_APPLIED or (not status_probe and applied != p["frame"].epoch):
            return
        self.pending = None
        if status_probe:
            self.status = "#3 상태 조회 응답 수신"
            return
        self.bound = True
        if p["op"] == SET_MODE:
            self.state.mode = p["mode"]
        if p["op"] == SET_RATE:
            self.state.rate = p["rate"]
        if p["op"] == SET_AMC:
            self.state.amc = bool(p["mode"])
        if not self.auto:
            self.status = f"Live: {'DMA' if self.state.mode else 'IRQ'}, {1 << self.state.rate} kbit/s · command applied"
        callback = p["done"]
        if callback:
            callback()

    def start_auto(self):
        if self.auto:
            return
        if self.pending:
            # A transmitted command still belongs to the coordinator. Let it
            # finish before replacing its continuation with a new experiment.
            self.queue.clear()
            self.pending["done"] = self.start_auto
            self.status = "Waiting for the current command before starting comparison"
            return
        self.queue.clear()
        if self.state.metrics.windows:
            if self.state.last_report is None:
                self.save("before-new-comparison")
            # A rerun must not reuse the previous experiment's baseline rows.
            self.state.metrics = type(self.state.metrics)()
        self.state.errors = []
        self.state.context = {}
        self.auto = True
        self.finished = self.failed = False
        self.trial = self.state.trial = -1
        self.stage = "hello"
        self.deadline = time.monotonic() + 15
        self.state.phase = "startup"
        self.status = "Automatic comparison: waiting for four HELLO nodes"
        seed = secrets.randbits(32)
        rng = random.Random(seed)
        self.plan = [
            (rate, mode)
            for rate in range(3)
            for mode in ([1, 0, 0, 1] if rng.randrange(2) else [0, 1, 1, 0])
        ]
        self.state.context.update(
            seed=seed,
            plan=self.plan,
            fast_simulation=bool(self.args.fast_auto),
            workload="PRBS",
            amc_during_comparison=False,
        )

    def _configure(self):
        self.stage = "commands"
        self.enqueue(
            CALIBRATE,
            done=lambda: self.enqueue(
                SET_AMC,
                0,
                done=lambda: self.enqueue(SET_TEST, 1, done=self._first_trial),
            ),
        )

    def _first_trial(self):
        self.trial = -1
        self._next_trial()

    def _next_trial(self):
        self.trial += 1
        self.state.trial = self.trial
        if self.trial == len(self.plan):
            self.stage = "restore"
            self.state.phase = "final-calibration"
            self.enqueue(
                CALIBRATE,
                done=lambda: self.enqueue(
                    SET_TEST,
                    0,
                    done=lambda: self.enqueue(
                        SET_MODE,
                        1,
                        done=lambda: self.enqueue(SET_AMC, 1, done=self._restored),
                    ),
                ),
            )
            return
        rate, mode = self.plan[self.trial]
        self.stage = "commands"
        self.state.phase = "transition"
        self.status = f"Comparison {self.trial + 1}/12: {'DMA' if mode else 'IRQ'}, {1 << rate} kbit/s"
        self.enqueue(
            SET_MODE,
            mode,
            rate,
            done=lambda: self.enqueue(SET_RATE, mode, rate, done=self._settle),
        )

    def _settle(self):
        self.state.phase = "settle"
        self.stage = "settle"
        self.measure_epoch = self.epoch
        self.deadline = time.monotonic() + (0.05 if self.args.fast_auto else 0.5)

    def _stop_trial(self):
        self.state.phase = "tail"
        self.stage = "commands"
        valid = [
            r
            for r in self.state.metrics.windows
            if r["trial"] == self.trial
            and r["phase"] == "measurement"
            and r["epoch"] == self.measure_epoch
        ]
        present = {
            r["node_id"] for r in valid if r["cpu_busy_estimate_pct"] is not None
        }
        if present != {1, 2, 3}:
            self.abort(
                f"Trial {self.trial + 1}: missing valid CPU windows for nodes {sorted({1, 2, 3} - present)}"
            )
            return
        self.enqueue(STOP, done=self._tail_wait)

    def _tail_wait(self):
        self.stage = "tail"
        self.deadline = time.monotonic() + (0.1 if self.args.fast_auto else 1.2)

    def _final_data(self):
        self.stage = "commands"
        self.enqueue(
            GET_STATUS, done=lambda: self.enqueue(DIAGNOSTIC, done=self._next_trial)
        )

    def _restored(self):
        self.stage = "verify-baseline"
        self.deadline = time.monotonic() + (0.25 if self.args.fast_auto else 1.4)

    def _finish(self):
        drift = {}
        for node in (1, 2, 3):
            candidates = [
                r
                for r in self.state.metrics.windows
                if r["node_id"] == node
                and r["phase"] == "measurement"
                and r["baseline_cycles"]
            ]
            latest = self.state.metrics.latest.get(node, {})
            if (
                not candidates
                or not latest.get("baseline_cycles")
                or latest.get("epoch") != self.epoch
            ):
                self.abort(f"Final baseline verification missing for node {node}")
                return
            initial = candidates[0]["baseline_loops"] / candidates[0]["baseline_cycles"]
            final = latest["baseline_loops"] / latest["baseline_cycles"]
            drift[node] = abs(final / initial - 1) * 100 if initial else 100
        self.state.context["baseline_drift_pct"] = drift
        if any(v > 2 for v in drift.values()):
            self.abort("CPU baseline drift exceeds 2%; comparison invalid")
            return
        self.auto = False
        self.finished = True
        self.stage = "idle"
        self.state.phase = "live"
        self.save("complete-simulated" if self.args.simulate else "complete")
        self.status = (
            f"Comparison complete; DMA + AMC live. Report: {self.state.last_report}"
        )

    def manual(self, op, mode=None, rate=None):
        if self.auto:
            self.cancel("Manual control interrupted comparison", send_stop=False)
        self.enqueue(op, mode, rate)

    def probe_status(self):
        if (
            self.transport is None
            or (self.auto and self.stage != "hello")
            or self.pending
            or self.queue
        ):
            return
        self.enqueue(GET_STATUS)
        self.queue[-1]["status_probe"] = True
        self.status = "#3 상태 조회 중"

    def missing_hellos(self, now):
        return {
            node
            for node in (1, 2, 3, 4)
            if now - self.state.hellos.get(node, {}).get("seen", -float("inf")) > 4
        }

    def cancel(self, reason="Canceled by user", send_stop=True):
        self.auto = False
        self.stage = "idle"
        self.queue.clear()
        if self.pending:
            # Keep the ID, timeout/retry state and partially written frame.
            # Discard only the automatic continuation; STOP/manual waits in
            # the queue until this command receives its coordinator ACK.
            self.pending["done"] = None
        else:
            self.write_buffer.clear()
        self.state.phase = "canceled"
        self.state.errors.append(reason)
        self.status = reason
        self.save("canceled-partial")
        if send_stop:
            self.enqueue(STOP)

    def abort(self, reason):
        self.auto = False
        self.failed = True
        self.stage = "idle"
        self.queue.clear()
        self.pending = None
        self.write_buffer.clear()
        self.state.phase = "failed"
        self.state.errors.append(reason)
        self.status = reason
        self.save("failed-partial")

    def save(self, status):
        self.state.context.update(
            parser_errors=self.parser.errors,
            trial_completed=max(0, self.trial),
            planned_trials=len(self.plan),
        )
        return self.state.save_report(self.args.report_dir, status)

    def tick(self):
        now = time.monotonic()
        if self.transport:
            try:
                if self.write_buffer:
                    n = self.transport.write(bytes(self.write_buffer[:128]))
                    del self.write_buffer[:n]
                for f in self.parser.feed(self.transport.read(8192), now):
                    if (
                        self.auto
                        and self.bound
                        and f.type == HELLO
                        and f.source in (1, 2, 3)
                        and f.run != self.state.run_id
                    ):
                        self.abort(
                            f"Node {f.source} restarted or lost the experiment session"
                        )
                    if (
                        self.auto
                        and self.stage == "measure"
                        and f.type == METRICS
                        and f.source == 3
                        and f.epoch != self.measure_epoch
                    ):
                        self.abort("Mode/epoch changed outside the running experiment")
                    self.command_frame(f, now)
                    original = self.state.phase
                    if self.auto and f.type == METRICS and self.stage == "measure":
                        if f.epoch != self.measure_epoch:
                            self.state.phase = "stale-epoch"
                        elif now - self.measure_start < (
                            0.12 if self.args.fast_auto else 1.05
                        ):
                            self.state.phase = "settle-overlap"
                    try:
                        self.state.ingest(f, now, preview=not self.bound)
                    except (ValueError, struct.error) as e:
                        self.state.errors.append(str(e))
                        self.state.errors = self.state.errors[-200:]
                    self.state.phase = original
                    if (
                        f.type == METRICS
                        and f.source == 3
                        and not self.auto
                        and f.run == self.state.run_id
                    ):
                        self.state.mode = int(bool(f.flags & 1))
                        self.epoch = f.epoch
            except Exception as e:
                if e.__class__.__name__ != "SerialTimeoutException":
                    self.abort(f"Serial connection error: {e}")
                    self.transport.close()
                    self.transport = None
        if self.pending and now > self.pending["deadline"]:
            if self.pending["attempt"] >= 3:
                self.abort(
                    f"Command {self.pending['id']} timed out after three attempts"
                )
            else:
                self._retry(now)
        self._start_command(now)
        if self.auto:
            if self.stage == "hello":
                if not self.missing_hellos(now):
                    if any(
                        self.state.hellos[n]["clock_hz"]
                        != (16000000 if n == 4 else 72000000)
                        for n in (1, 2, 3, 4)
                    ):
                        self.abort("Unexpected clock reported by board")
                    else:
                        self._configure()
                elif now > self.deadline:
                    missing = ", ".join(map(str, sorted(self.missing_hellos(now))))
                    self.abort(
                        f"Missing HELLO from nodes {missing}: automatic experiment not started"
                    )
            elif self.stage == "settle" and now >= self.deadline:
                self.stage = "measure"
                self.state.phase = "measurement"
                self.measure_start = now
                self.deadline = now + (0.45 if self.args.fast_auto else 5)
            elif self.stage == "measure" and now >= self.deadline:
                self._stop_trial()
            elif self.stage == "tail" and now >= self.deadline:
                self._final_data()
            elif self.stage == "verify-baseline" and now >= self.deadline:
                self._finish()
        elif (
            self.args.no_auto
            and not self.bound
            and not self.pending
            and not self.queue
            and not self.missing_hellos(now)
        ):
            self.enqueue(SET_MODE, 1)

    def close(self):
        if self.auto:
            self.cancel("Program closed during experiment", send_stop=False)
        elif self.state.last_report is None:
            self.save("simulated-preview" if self.args.simulate else "live-partial")
        if self.transport:
            self.transport.close()
            self.transport = None
