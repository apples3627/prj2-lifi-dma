"""송수신 데이터 tab: receiver status (RX_STATUS) and per-board frame logs."""

from PySide6 import QtCore, QtWidgets

LISTS = (
    ("1tx", "#1 송신"),
    ("2rx", "#2 수신"),
)


def entry_text(key, e, now):
    age = f"{max(0, now - e['time']):5.1f}초 전"
    if key.endswith("tx"):
        return f"{age}  seq {e['seq']:>6}  {e['hex']}"
    flags = [
        "CRC OK" if e["crc_ok"] else "CRC 실패",
        "헤더 OK" if e["header_ok"] else "헤더 불일치",
    ]
    if e["match"] is not None:
        flags.append("일치" if e["match"] else "불일치")
    if e["stop"]:
        flags.append("정지 요청")
    if e["inverted"]:
        flags.append("극성 반전")
    if e["prbs"]:
        flags.append("PRBS")
    return f"{age}  seq {e['seq']:>6}  {e['hex']}  | {' · '.join(flags)}"


class LinkTab(QtWidgets.QWidget):
    def __init__(self):
        super().__init__()
        grid = QtWidgets.QGridLayout(self)
        self.cards = {}
        for col, (node, title) in enumerate(((2, "#2 수신 상태 (단방향 광 링크)"),)):
            card = QtWidgets.QGroupBox(title)
            box = QtWidgets.QVBoxLayout(card)
            code = QtWidgets.QLabel("상태 대기")
            code.setWordWrap(True)
            code.setStyleSheet("font-size: 22px; font-weight: bold")
            detail = QtWidgets.QLabel("RX_STATUS 수신 대기")
            detail.setWordWrap(True)
            box.addWidget(code)
            box.addWidget(detail)
            grid.addWidget(card, 0, 0, 1, 2)
            self.cards[node] = (code, detail)
        self.lists = {}
        mono = "font-family: Menlo, monospace; font-size: 12px"
        for i, (key, title) in enumerate(LISTS):
            card = QtWidgets.QGroupBox(title)
            box = QtWidgets.QVBoxLayout(card)
            widget = QtWidgets.QListWidget()
            widget.setStyleSheet(mono)
            box.addWidget(widget)
            grid.addWidget(card, 1, i)
            self.lists[key] = widget
        card = QtWidgets.QGroupBox("수신 상태 변화 이벤트")
        box = QtWidgets.QVBoxLayout(card)
        self.events = QtWidgets.QListWidget()
        box.addWidget(self.events)
        grid.addWidget(card, 2, 0, 1, 2)
        self.brake = QtWidgets.QLabel("브레이크 상태 대기")
        grid.addWidget(self.brake, 3, 0, 1, 2)
        grid.setRowStretch(1, 3)
        grid.setRowStretch(2, 1)

    @staticmethod
    def _fill(widget, lines):
        if [widget.item(i).text() for i in range(widget.count())] != lines:
            widget.clear()
            widget.addItems(lines)

    def update_readings(self, state, now):
        for node, (code, detail) in self.cards.items():
            st = state.rx_status.get(node)
            if st is None:
                code.setText("상태 대기")
                code.setStyleSheet("font-size: 22px; font-weight: bold")
                detail.setText("RX_STATUS 수신 대기")
                continue
            code.setText(f"{st['code']} · {st['code_text']}")
            color = "" if st["code"] == 0 else "color: #c0392b;"
            code.setStyleSheet(f"font-size: 22px; font-weight: bold; {color}")
            since = st["ms_since_last_ok"]
            since_text = "없음" if since is None else f"{since} ms 전"
            lines = [
                f"OK {st['frames_ok']} · CRC {st['crc_errors']} · "
                f"헤더 {st['header_errors']}"
            ]
            lines.append(
                f"contrast {st['contrast']} · level {st['level']} · peak {st['peak']}"
            )
            lines.append(f"마지막 정상 수신: {since_text}")
            lines.append(
                f"마지막 오류: {st['last_event_text']}"
                if st["last_event"]
                else "마지막 오류: 없음"
            )
            flags = [
                "빛 변화 있음" if st["light_changing"] else "빛 변화 없음",
                "포화" if st["saturated"] else None,
                "극성 반전" if st["inverted"] else None,
                "링크 OK" if st["link_ok"] else "링크 끊김",
            ]
            lines.append(" · ".join(f for f in flags if f))
            lines.append(f"갱신 {max(0, now - st['received_s']):.1f}초 전")
            detail.setText("\n".join(lines))
        for key, widget in self.lists.items():
            self._fill(
                widget,
                [entry_text(key, e, now) for e in reversed(state.link_log[key])],
            )
        rs = getattr(state, "rear_state", None)
        if rs is None:
            self.brake.setText("브레이크 상태 대기")
        else:
            rear = rs["rear_speed_x10"]
            rear_text = "-" if rear is None else f"{rear / 10:.1f}%"
            gap = rs.get("gap_m")
            self.brake.setText(
                f"뒷차 브레이크 {rs['brake_angle_x10'] / 10:.1f}°"
                + (" (해제 중)" if rs["releasing"] else "")
                + f" · 뒷차 속도 {rear_text}"
                + ("" if gap is None else f" · 간격 {gap:.1f} m")
                + ("" if rs.get("fresh", True) else " · 광 링크 끊김")
            )
        self._fill(
            self.events,
            [
                f"{max(0, now - e['time']):.1f}초 전 · #{e['node']} · "
                f"{e['code']} {e['text']}"
                for e in reversed(state.rx_events)
            ],
        )
