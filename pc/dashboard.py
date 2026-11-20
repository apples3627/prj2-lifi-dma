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
        connections = QtWidgets.QHBoxLayout()
        layout.addLayout(connections)
        self.node_status = {}
        for node, name in enumerate(
            ("#1 송신", "#2 수신", "#3 분석", "Uno 게이트웨이"), 1
        ):
            card = QtWidgets.QGroupBox(name)
            box = QtWidgets.QVBoxLayout(card)
            label = QtWidgets.QLabel("수신 대기")
            label.setWordWrap(True)
            label.setMinimumHeight(38)
            box.addWidget(label)
            connections.addWidget(card, 1)
            self.node_status[node] = label
        self.probe = QtWidgets.QPushButton("#3 상태 조회")
        self.probe.clicked.connect(self.engine.probe_status)
        connections.addWidget(self.probe)
        controls = QtWidgets.QHBoxLayout()
        layout.addLayout(controls)
        self.mode = QtWidgets.QComboBox()
        self.mode.addItems(["IRQ / DMA OFF", "DMA ON"])
        self.mode.setCurrentIndex(1)
        self.rate = QtWidgets.QComboBox()
        self.rate.addItems(["Low 1 kbit/s", "Mid 2 kbit/s", "High 4 kbit/s"])
        self.amc = QtWidgets.QCheckBox("Adaptive rate")
        self.cluster_controls = [self.mode, self.rate, self.amc]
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
            if label in ("자동 DMA/IRQ 비교", "CPU 기준 보정", "지터 진단"):
                self.cluster_controls.append(button)
        from .drawing_tab import DrawingTab
        from .sensor_tab import SensorTab
        from .link_tab import LinkTab

        self.tabs = QtWidgets.QTabWidget()
        layout.addWidget(self.tabs, 1)
        analysis = QtWidgets.QWidget()
        layout = QtWidgets.QVBoxLayout(analysis)
        self.tabs.addTab(analysis, "통신 분석")
        self.sensor_tab = SensorTab()
        self.tabs.addTab(self.sensor_tab, "센서 및 광원")
        self.link_tab = LinkTab()
        self.tabs.addTab(self.link_tab, "송수신 데이터")
        self.drawing_tab = DrawingTab()
        self.tabs.addTab(self.drawing_tab, "광 조이스틱 그림판")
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
            reason = QtWidgets.QLabel("측정 데이터 대기")
            box.addWidget(reason)
            self.bars.append((bar, reason))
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
        self.drawing_tab.consume(state.drawing_frames)
        self.status.setText(self.engine.status)
        now = time.monotonic()
        live = {n for n, seen in state.last_frame.items() if now - seen <= 4}
        missing = self.engine.missing_hellos(now)
        ready = not missing and self.engine.transport is not None
        for control in self.cluster_controls:
            control.setEnabled(ready)
            control.setToolTip(
                "" if ready else "모든 보드의 시작 신호(HELLO)가 필요합니다."
            )
        self.probe.setEnabled(
            self.engine.transport is not None and not self.engine.pending
        )
        for n, label in self.node_status.items():
            age = now - state.last_frame[n] if n in state.last_frame else None
            if n in live:
                message = f"● 데이터 수신 · {age:.1f}초 전"
                if n in missing:
                    message += "\n시작 신호 대기"
            elif age is not None:
                message = f"◌ 최근 데이터 없음 · {age:.0f}초 전"
            else:
                message = "◌ 데이터 수신 대기"
            optical = state.last_optical_ok
            if n == 1 and n not in live and optical is not None and now - optical <= 4:
                message += "\n#2에서 광 프레임 CRC OK"
            label.setText(message)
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
        metrics = state.metrics if self.engine.bound else state.preview_metrics
        self.sensor_tab.update_readings(state, metrics, now)
        self.link_tab.update_readings(state, now)
        for n, (bar, reason) in enumerate(self.bars, 1):
            row = metrics.latest.get(n, {}) if n in live else {}
            value = row.get("cpu_busy_estimate_pct")
            bar.setValue(round(value) if value is not None else 0)
            bar.setFormat(
                "N/A" if value is None else f"{value:.1f}% · {row['mode_name']}"
            )
            if value is not None:
                reason.setText("CPU 점유율 추정")
            elif not row:
                reason.setText("측정 데이터 대기")
            elif not row["baseline_loops"]:
                reason.setText("CPU 기준 보정 필요")
            else:
                reason.setText("CPU 측정 무효")
        analyzer = metrics.latest.get(3, {}) if 3 in live else {}
        if analyzer.get("ber") is not None:
            rows = [
                r
                for r in metrics.windows[-3000:]
                if r["node_id"] == 3
                and r["run_id"] == analyzer["run_id"]
                and r["epoch"] == analyzer["epoch"]
                and r.get("ber") is not None
            ]
            self.ber_curve.setData(np.arange(len(rows)), [r["ber"] for r in rows])
            r = analyzer
            quality = f"BER {r['ber']:.3g} · 비교 {r['compared_bits']:,} bit · 오류 {r['error_bits']} · 누락 {r['missing_frames']}"
            if r["ber_95_upper"] is not None:
                quality += f" · 95% 상한 {r['ber_95_upper']:.3g}"
            if r["snr_db"] is not None:
                quality += f" · SNR {r['snr_db']:.1f} dB"
        else:
            self.ber_curve.setData([], [])
            if 1 not in live:
                quality = "BER 대기 · #1 유선 송신 참조 확인 필요"
            elif not analyzer:
                quality = "BER 대기 · #3 측정 데이터 확인 필요"
            elif not analyzer["validity_flags"] & 8:
                quality = "BER 무효 · #3 참조 데이터 또는 전송 오류 확인"
            else:
                quality = "BER 대기 · 비교할 광 수신 프레임 없음"
        if analyzer:
            quality += f" · #3 조도 ADC {analyzer['ambient_adc']}"
        self.quality.setText(quality)
        if state.payload:
            p = state.payload
            self.payload.setText(
                f"Restored {'TEST PRBS' if p['status'] & 16 else 'SENSOR'} payload · seq {p['seq']} · CRC {'OK' if p['status'] & 4 else 'FAIL'} · {p['raw']}"
                + (
                    f" · X/Y={p['sensors'][0]}/{p['sensors'][1]} TempADC={p['sensors'][2]} Encoder={p['sensors'][3]}"
                    if p["status"] & 4 and not p["status"] & 16
                    else ""
                )
            )
        r = metrics.latest.get(2, {}) if 2 in live else {}
        jitter = metrics.latest_diagnostic.get(2, {}).get("jitter_std_ns")
        shown = lambda key: "N/A" if r.get(key) is None else f"{r[key]:.3g}"
        self.loss.setText(
            f"RX acquisition drop: {shown('acquisition_drop_pct')}% · consumer drop: {shown('consumer_drop_pct')}% · 시리얼 파싱 오류 {self.engine.parser.errors}"
            + (
                f" · 트리거 지터 {jitter:.3g} ns"
                if jitter is not None
                else " · 트리거 지터 대기 · 지터 진단 필요"
            )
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
