"""Run with python -m pc.dashboard --port PORT, or explicitly --simulate."""

import argparse, sys, time
from pathlib import Path
import numpy as np
from .controller import Controller
from .protocol import SET_MODE, SET_RATE, SET_AMC, CALIBRATE, DIAGNOSTIC


def available_ports():
    from serial.tools import list_ports

    return [f"{p.device} — {p.description}" for p in list_ports.comports()]


class Dashboard:
    def __init__(self, args):
        from PySide6 import QtCore, QtWidgets
        import pyqtgraph as pg

        self.args = args
        self.engine = Controller(args)
        self.qt = QtWidgets
        self.app = QtWidgets.QApplication.instance() or QtWidgets.QApplication(sys.argv)
        self.window = QtWidgets.QMainWindow()
        self.window.setWindowTitle(
            "PRJ2 Li-Fi | "
            + ("SIMULATED / SYNTHETIC" if args.simulate else "Live hardware")
        )
        self.window.resize(1440, 920)
        root = QtWidgets.QWidget()
        self.window.setCentralWidget(root)
        layout = QtWidgets.QVBoxLayout(root)
        self.banner = QtWidgets.QLabel(
            "SIMULATED / SYNTHETIC — 실제 하드웨어 성능이 아닙니다"
            if args.simulate
            else "NUCLEO ×3 → Uno → PC · 실제 시리얼 데이터"
        )
        self.banner.setStyleSheet(
            "font-size:18px;font-weight:bold;color:#ae4426"
            if args.simulate
            else "font-size:18px;font-weight:bold;color:#19607d"
        )
        layout.addWidget(self.banner)
        self.status = QtWidgets.QLabel()
        layout.addWidget(self.status)
        controls = QtWidgets.QHBoxLayout()
        layout.addLayout(controls)
        self.mode = QtWidgets.QComboBox()
        self.mode.addItems(["IRQ / DMA OFF", "DMA ON"])
        self.mode.setCurrentIndex(1)
        self.rate = QtWidgets.QComboBox()
        self.rate.addItems(["Low 1 kbit/s", "Mid 2 kbit/s", "High 4 kbit/s"])
        self.amc = QtWidgets.QCheckBox("Adaptive rate")
        controls.addWidget(self.mode)
        controls.addWidget(self.rate)
        controls.addWidget(self.amc)
        self.mode.currentIndexChanged.connect(lambda v: self.engine.manual(SET_MODE, v))
        self.rate.currentIndexChanged.connect(
            lambda v: self.engine.manual(SET_RATE, rate=v)
        )
        self.amc.toggled.connect(lambda v: self.engine.manual(SET_AMC, int(v)))
        for label, action in [
            ("자동 DMA/IRQ 비교", self.engine.start_auto),
            ("중단·부분 저장", self.engine.cancel),
            ("CPU 기준 보정", lambda: self.engine.manual(CALIBRATE)),
            ("지터 진단", lambda: self.engine.manual(DIAGNOSTIC)),
            ("보고서 저장", lambda: self.engine.save("manual-partial")),
        ]:
            button = QtWidgets.QPushButton(label)
            button.clicked.connect(lambda checked=False, fn=action: fn())
            controls.addWidget(button)
        plots = QtWidgets.QGridLayout()
        layout.addLayout(plots)
        self.wave = pg.PlotWidget(title="ADC waveform · 256 samples · 64 kS/s")
        self.wave.setLabel("bottom", "Time", "ms")
        self.wave.setLabel("left", "ADC code")
        self.wave_curve = self.wave.plot(pen="#2396c7")
        plots.addWidget(self.wave, 0, 0)
        self.fft = pg.PlotWidget(title="256-point FFT · periodic Hann · Fs/N = 250 Hz")
        self.fft.setLabel("bottom", "Frequency", "Hz")
        self.fft_curve = self.fft.plot(pen="#dd8f2d")
        plots.addWidget(self.fft, 0, 1)
        self.ber = pg.PlotWidget(
            title="Analyzer BER · aligned payload bits, including CRC failures"
        )
        self.ber.setLabel("bottom", "Report index")
        self.ber_curve = self.ber.plot(pen="#8a5bba", symbol="o", symbolSize=4)
        plots.addWidget(self.ber, 1, 0, 1, 2)
        self.quality = QtWidgets.QLabel("BER / bits / missing / coverage: N/A")
        layout.addWidget(self.quality)
        self.payload = QtWidgets.QLabel("Restored payload: N/A")
        layout.addWidget(self.payload)
        bars = QtWidgets.QHBoxLayout()
        layout.addLayout(bars)
        self.bars = []
        for n in (1, 2, 3):
            group = QtWidgets.QGroupBox(f"Node {n}: CPU busy estimate")
            box = QtWidgets.QVBoxLayout(group)
            bar = QtWidgets.QProgressBar()
            bar.setRange(0, 100)
            bar.setFormat("N/A — calibration required")
            box.addWidget(bar)
            bars.addWidget(group)
            self.bars.append(bar)
        self.loss = QtWidgets.QLabel()
        self.loss.setWordWrap(True)
        layout.addWidget(self.loss)
        self.files = QtWidgets.QLabel()
        self.files.setTextInteractionFlags(QtCore.Qt.TextSelectableByMouse)
        layout.addWidget(self.files)
        self.timer = QtCore.QTimer()
        self.timer.timeout.connect(self.tick)
        self.timer.start(20)
        self.app.aboutToQuit.connect(self.engine.close)
        self.window.show()

    def tick(self):
        self.engine.tick()
        state = self.engine.state
        self.status.setText(
            self.engine.status + " · nodes " + ",".join(map(str, sorted(state.hellos)))
        )
        for widget, value in ((self.mode, state.mode), (self.rate, state.rate)):
            if not self.engine.pending:
                widget.blockSignals(True)
                widget.setCurrentIndex(value)
                widget.blockSignals(False)
        self.amc.blockSignals(True)
        self.amc.setChecked(state.amc)
        self.amc.blockSignals(False)
        if state.wave:
            _, y, meta = state.wave
            self.wave_curve.setData(np.arange(len(y)) / meta["fs"] * 1000, y)
        if state.fft:
            _, y, meta = state.fft
            self.fft_curve.setData(np.arange(len(y)) * meta["fs"] / 256, y)
        for n, bar in enumerate(self.bars, 1):
            row = state.metrics.latest.get(n, {})
            value = row.get("cpu_busy_estimate_pct")
            bar.setValue(round(value) if value is not None else 0)
            bar.setFormat(
                "N/A — invalid/missing baseline"
                if value is None
                else f"{value:.1f}% · {row['mode_name']}"
            )
        rows = [
            r
            for r in state.metrics.windows[-3000:]
            if r["node_id"] == 3 and r.get("ber") is not None
        ]
        if rows:
            self.ber_curve.setData(np.arange(len(rows)), [r["ber"] for r in rows])
            r = rows[-1]
            self.quality.setText(
                f"BER {r['ber']:.3g} · bits {r['compared_bits']:,} · errors {r['error_bits']} · missing {r['missing_frames']} · coverage {r['coverage']} · zero-error 95% upper {r['ber_95_upper'] if r['ber_95_upper'] is not None else 'N/A'} · SNR {r['snr_db'] if r['snr_db'] is not None else 'N/A'} dB"
            )
        if state.payload:
            p = state.payload
            self.payload.setText(
                f"Restored {'TEST PRBS' if p['status'] & 16 else 'SENSOR'} payload · seq {p['seq']} · CRC {'OK' if p['status'] & 4 else 'FAIL'} · {p['raw']}"
                + (
                    f" · X/Y={p['sensors'][0]}/{p['sensors'][1]} TempADC={p['sensors'][2]} Encoder={p['sensors'][3]}"
                    if not p["status"] & 16
                    else ""
                )
            )
        r = state.metrics.latest.get(2, {})
        shown = lambda key: "N/A" if r.get(key) is None else f"{r[key]:.3g}"
        self.loss.setText(
            f"RX acquisition drop: {shown('acquisition_drop_pct')}% · consumer drop: {shown('consumer_drop_pct')}% · trigger jitter std: {shown('jitter_std_ns')} ns · wire parser errors: {self.engine.parser.errors}. N/A는 미측정/무효이며 0이 아닙니다."
        )
        if state.last_report:
            self.files.setText(str(state.last_report.resolve()))
        if (
            self.args.duration
            and time.monotonic() - self.engine.started >= self.args.duration
        ):
            self.app.quit()

    def run(self):
        return self.app.exec()


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port")
    parser.add_argument("--baud", type=int, default=500000)
    parser.add_argument("--list-ports", action="store_true")
    parser.add_argument("--simulate", action="store_true")
    parser.add_argument("--no-auto", action="store_true")
    parser.add_argument("--headless", action="store_true")
    parser.add_argument(
        "--fast-auto", action="store_true", help="accelerated synthetic test only"
    )
    parser.add_argument("--duration", type=float)
    parser.add_argument("--report-dir", default="reports")
    args = parser.parse_args(argv)
    if args.list_ports:
        print("\n".join(available_ports()))
        return 0
    if args.fast_auto and not args.simulate:
        parser.error("--fast-auto is only valid with --simulate")
    if args.simulate and args.port:
        parser.error("Choose simulation or a real serial port, not both")
    if not args.simulate and not args.port:
        parser.error("--port is required for hardware; use --list-ports")
    if args.duration is not None and args.duration <= 0:
        parser.error("--duration must be positive")
    if args.headless:
        engine = Controller(args)
        try:
            while True:
                engine.tick()
                if engine.failed:
                    break
                if engine.finished:
                    break
                if args.duration and time.monotonic() - engine.started >= args.duration:
                    break
                time.sleep(0.01)
        except KeyboardInterrupt:
            engine.cancel("Keyboard interrupt")
        finally:
            engine.close()
        print(("SIMULATED / SYNTHETIC — " if args.simulate else "") + engine.status)
        print(f"Report: {engine.state.last_report}")
        return 1 if engine.failed else 0
    return Dashboard(args).run()


if __name__ == "__main__":
    raise SystemExit(main())
