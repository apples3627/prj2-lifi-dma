"""Live sensor readings from the existing telemetry frames."""

from PySide6 import QtCore, QtWidgets


DRIVE_MESSAGES = {1: "전진", 2: "후진", 3: "좌회전", 4: "우회전", 5: "정지"}


class SensorTab(QtWidgets.QWidget):
    def __init__(self):
        super().__init__()
        grid = QtWidgets.QGridLayout(self)
        grid.setColumnStretch(0, 1)
        grid.setColumnStretch(1, 1)
        self.values = {}
        message_card = QtWidgets.QGroupBox("광으로 받은 메시지")
        message_box = QtWidgets.QVBoxLayout(message_card)
        self.message = QtWidgets.QLabel("메시지 수신 대기")
        self.message.setAlignment(QtCore.Qt.AlignmentFlag.AlignCenter)
        self.message.setStyleSheet("font-size: 38px; font-weight: bold")
        self.message_info = QtWidgets.QLabel("슬라이더로 속도 조절 · B1으로 정지")
        self.message_info.setAlignment(QtCore.Qt.AlignmentFlag.AlignCenter)
        message_box.addWidget(self.message)
        message_box.addWidget(self.message_info)
        grid.addWidget(message_card, 0, 0, 1, 2)
        for index, (key, title) in enumerate(
            (
                ("light", "#3 조도 센서"),
                ("joystick", "#1 입력 · 슬라이드 가변저항 / 조이스틱"),
                ("flame", "#2 BPW34 수광부 · MCP6022 TIA"),
                ("emitter", "#1 광원 · D12 / PA6"),
                ("rear", "#2 뒷차 ACK · 역방향 광 (#2 D7 → #1 A2)"),
            )
        ):
            card = QtWidgets.QGroupBox(title)
            box = QtWidgets.QVBoxLayout(card)
            value = QtWidgets.QLabel("데이터 대기")
            value.setWordWrap(True)
            value.setMinimumHeight(72)
            value.setStyleSheet("font-size: 17px")
            box.addWidget(value)
            self.values[key] = value
            if key == "emitter":
                self.emitter = QtWidgets.QComboBox()
                self.emitter.addItems(["레이저 · 2N7000", "IR 송신기"])
                box.addWidget(self.emitter)
                box.addWidget(
                    QtWidgets.QLabel(
                        "광원 이름은 직접 선택합니다. 송신 상태는 수신 프레임으로 확인합니다."
                    )
                )
            box.addStretch()
            grid.addWidget(card, 1 + index // 2, index % 2)

    @staticmethod
    def age_label(now, received):
        age = max(0, now - received)
        return (
            f"{age:.1f}초 전" if age <= 4 else f"수신 끊김 · 마지막 값 {age:.0f}초 전"
        )

    def update_readings(self, state, metrics, now):
        speed = getattr(state, "speed", None)
        if speed is not None and (
            state.received_message is None or speed[4] >= state.received_message[2]
        ):
            percent, _, stop, seq, received = speed
            self.message.setText("정지" if stop else f"속도 {percent}%")
            self.message_info.setText(
                f"마지막 수신 · 프레임 {seq} · CRC OK · {max(0, now - received):.1f}초 전"
            )
        elif state.received_message is not None:
            code, seq, received = state.received_message
            self.message.setText(DRIVE_MESSAGES[code])
            self.message_info.setText(
                f"마지막 수신 · 프레임 {seq} · CRC OK · {max(0, now - received):.1f}초 전"
            )
        light = metrics.latest.get(3)
        if light is not None:
            self.values["light"].setText(
                f"ADC {light['ambient_adc']} / 4095\n"
                f"{self.age_label(now, light['received_s'])}"
            )
        else:
            self.values["light"].setText("#3 조도 데이터 대기")

        if speed is not None:
            percent, raw, stop, _, seen = speed
            self.values["joystick"].setText(
                f"속도 {percent}% · 슬라이더 ADC {raw} / 4095\n"
                + ("B1 정지 유지\n" if stop else "")
                + f"광 복조 CRC OK · {self.age_label(now, seen)}"
            )
        elif state.joystick is not None:
            x, y, pressed, seen = state.joystick
            self.values["joystick"].setText(
                f"X {x} / 4095    Y {y} / 4095\n"
                f"스위치 {'눌림' if pressed else '해제'} · 광 복조 CRC OK\n"
                f"{self.age_label(now, seen)}"
            )
        if state.payload and state.payload["status"] & 16:
            self.values["joystick"].setText("PRBS 시험 중 · 조이스틱 값 대기")
        elif state.joystick is None and speed is None:
            self.values["joystick"].setText("CRC를 통과한 #1 입력 프레임 대기")

        if state.wave is not None:
            _, samples, meta = state.wave
            low, high = int(samples.min()), int(samples.max())
            clipping = " · ADC 상한 도달" if high == 4095 else ""
            self.values["flame"].setText(
                f"최근 ADC {int(samples[-1])} / 4095\n"
                f"256점 범위 {low}~{high} · 변화폭 {high - low}{clipping}\n"
                f"{self.age_label(now, meta['received_s'])}"
            )
        else:
            self.values["flame"].setText("#2 ADC 파형 대기")

        evidence = []
        if state.last_tx_reference is not None:
            seq, seen = state.last_tx_reference
            evidence.append(f"#1 유선 송신 참조 {seq} · {self.age_label(now, seen)}")
        if state.last_optical_ok is not None:
            evidence.append(
                f"#2 광 수신 CRC OK · {self.age_label(now, state.last_optical_ok)}"
            )
        self.values["emitter"].setText(
            "\n".join(evidence) or "송신 참조 또는 광 수신 대기"
        )

        rear = getattr(state, "rear", None)
        if rear is None:
            self.values["rear"].setText("#1이 ACK를 받기 전")
        else:
            acked, match, stop, speed, seen = rear
            line1 = f"ACK 프레임 {acked} · " + (
                "보낸 값과 일치" if match else "보낸 값과 다름"
            )
            if stop:
                line2 = "정지 요청 (뒷차 B1)"
            elif speed is not None:
                line2 = f"뒷차가 받은 속도 {speed}%"
            else:
                line2 = "속도 프레임 아님"
            line3 = (
                f"일치 {getattr(state, 'rear_matches', 0)}/"
                f"{getattr(state, 'rear_frames', 0)} · {self.age_label(now, seen)}"
            )
            self.values["rear"].setText(f"{line1}\n{line2}\n{line3}")
