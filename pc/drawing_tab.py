"""Draw only from joystick frames recovered by the optical receiver."""

from PySide6 import QtCore, QtGui, QtWidgets


class DrawingCanvas(QtWidgets.QWidget):
    def __init__(self):
        super().__init__()
        self.setMinimumSize(300, 300)
        self.paper = QtGui.QImage(768, 768, QtGui.QImage.Format.Format_RGB32)
        self.paper.fill(QtGui.QColor("#f8fafc"))
        self.previous = None
        self.last_frame = None

    def add_frame(self, run, epoch, seq, x, y, flags):
        key = (run, epoch, seq)
        if key == self.last_frame:
            return False
        if self.last_frame != (run, epoch, (seq - 1) & 0xFFFFFFFF):
            self.previous = None
        self.last_frame = key
        if flags & 1:
            self.paper.fill(QtGui.QColor("#f8fafc"))
            self.previous = None
        elif flags & (1 << 12):
            inset = 6
            scale = (self.paper.width() - 1 - 2 * inset) / 4095
            point = QtCore.QPointF(inset + x * scale, inset + (4095 - y) * scale)
            with QtGui.QPainter(self.paper) as painter:
                painter.setRenderHint(QtGui.QPainter.RenderHint.Antialiasing)
                pen = QtGui.QPen(QtGui.QColor("#146a92"), 5)
                pen.setCapStyle(QtCore.Qt.PenCapStyle.RoundCap)
                painter.setPen(pen)
                if self.previous is None:
                    painter.drawPoint(point)
                else:
                    painter.drawLine(self.previous, point)
            self.previous = point
        else:
            self.previous = None
        self.update()
        return True

    def paintEvent(self, event):
        size = min(self.width(), self.height()) - 4
        target = QtCore.QRect(
            (self.width() - size) // 2, (self.height() - size) // 2, size, size
        )
        with QtGui.QPainter(self) as painter:
            painter.setRenderHint(QtGui.QPainter.RenderHint.SmoothPixmapTransform)
            painter.drawImage(target, self.paper)
            painter.setPen(QtGui.QColor("#94a3b8"))
            painter.drawRect(target)


class DrawingTab(QtWidgets.QWidget):
    def __init__(self):
        super().__init__()
        layout = QtWidgets.QVBoxLayout(self)
        layout.addWidget(
            QtWidgets.QLabel(
                "스틱을 움직여 그리기 · 가운데로 놓으면 펜 떼기 · 스틱 클릭으로 지우기"
            )
        )
        self.status = QtWidgets.QLabel("#2에서 광 복조한 그림판 프레임 대기")
        layout.addWidget(self.status)
        self.canvas = DrawingCanvas()
        layout.addWidget(self.canvas, 1)

    def consume(self, frames):
        while frames:
            frame = frames.popleft()
            if not self.canvas.add_frame(*frame):
                continue
            _, _, seq, x, y, flags = frame
            action = (
                "초기화" if flags & 1 else "그리기" if flags & (1 << 12) else "펜 뗌"
            )
            self.status.setText(
                f"{action} · 광 수신 CRC OK · 프레임 {seq} · X {x} / Y {y}"
            )
