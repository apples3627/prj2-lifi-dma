"""Live sensor readings from the existing telemetry frames."""

from PySide6 import QtCore, QtWidgets


DRIVE_MESSAGES = {5: "정지"}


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
        self.message_info = QtWidgets.QLabel("기본 80 km/h 주행 · 슬라이더 = 브레이크 · B1 비상정지")
        self.message_info.setAlignment(QtCore.Qt.AlignmentFlag.AlignCenter)
        message_box.addWidget(self.message)
        message_box.addWidget(self.message_info)
        grid.addWidget(message_card, 0, 0, 1, 2)
        for index, (key, title) in enumerate(
            (
                ("light", "#3 조도 센서"),
                ("slider", "#1 앞차 (브레이크 페달 = 슬라이드 가변저항)"),
                ("flame", "#2 BPW34 수광부 · MCP6022 TIA"),
                ("emitter", "#1 광원 · D12 / PA6"),
                ("rear", "#2 뒷차 브레이크 (스텝모터, 자동)"),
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
                self.emitter.addItems(["레이저", "IR 송신기"])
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
            percent, _, stop, seq, received, speed10, _brake = speed
            self.message.setText(
                "정지" if stop else f"속도 {speed10 * 0.08:.1f} km/h"
            )
            self.message_info.setText(
                f"마지막 수신 · 프레임 {seq} · CRC OK · {max(0, now - received):.1f}초 전"
            )
        elif state.received_message is not None:
            code, seq, received = state.received_message
            self.message.setText(DRIVE_MESSAGES.get(code, f"메시지 {code}"))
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
            _, raw, stop, _, seen, speed10, brake10 = speed
            if brake10 is None:
                brake_text = "브레이크 페달 -"
            else:
                brake_text = f"브레이크 페달 {brake10 / 10:.1f}%"
            self.values["slider"].setText(
                f"속도 {speed10 * 0.08:.1f} km/h · {brake_text}"
                + (" · STOP" if stop else "")
                + f"\n슬라이더 ADC {raw} / 4095 · "
                + f"광 복조 CRC OK · {self.age_label(now, seen)}"
            )
        if state.payload and state.payload["status"] & 16:
            self.values["slider"].setText("PRBS 시험 중 · 슬라이더 값 대기")
        elif speed is None:
            self.values["slider"].setText("CRC를 통과한 #1 속도 프레임 대기")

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

        rs = getattr(state, "rear_state", None)
        if rs is None:
            self.values["rear"].setText("브레이크 상태 대기")
        else:
            def pct(v):
                return "-" if v is None else f"{v / 10:.1f}%"

            front, rear = rs["front_speed_x10"], rs["rear_speed_x10"]
            kmh = "-" if rear is None else f"{rear * 0.08:.1f} km/h"
            gap = rs.get("gap_m")
            gap_text = "-" if gap is None else f"{gap:.1f} m"
            link_text = "광 링크 정상(1.5초)" if rs.get("fresh") else "광 링크 끊김(1.5초)"
            if rs["releasing"]:
                motion = "해제 중"
            elif rs["moving"]:
                motion = "모터 움직임"
            elif rs["brake_angle_x10"]:
                motion = "브레이크 유지"
            else:
                motion = "브레이크 해제"
            extra = [motion]
            if rs["front_stop"]:
                extra.append("앞차 정지")
            source = {0: "없음", 3: "앞차 브레이크", 4: "앞차 정지", 5: "전원 자가 점검"}.get(rs["source"], str(rs["source"]))
            self.values["rear"].setText(
                f"앞차 속도 {pct(front)} · 뒷차 속도 {pct(rear)} ({kmh}) · 간격 {gap_text}\n"
                f"{link_text} · "
                f"각도 {rs['brake_angle_x10'] / 10:.1f}° / 목표 "
                f"{rs['brake_target_x10'] / 10:.1f}°\n"
                + " · ".join(extra)
                + f" · 출처 {source}\n"
                + self.age_label(now, rs["received_s"])
            )
