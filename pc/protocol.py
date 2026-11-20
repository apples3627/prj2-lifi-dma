"""Wire protocol v1: COBS, CRC16-CCITT-FALSE, bounded streaming parser."""

from __future__ import annotations
from dataclasses import dataclass
import struct

VERSION = 1
MAX_PAYLOAD = 104
MAX_DECODED = 126
MAX_WIRE = 128
HEADER = struct.Struct("<BBBBHHIIHH")
HELLO = 1
TX_REFERENCE = 0x10
RX_CANDIDATE = 0x11
TX_DONE = 0x12
RX_STATUS = 0x13
REAR_STATE = 0x14
WAVE = 0x20
FFT = 0x21
METRICS = 0x30
LINK_QUALITY = 0x31
CONTROL = 0x40
ACK = 0x41
CREDIT = 0x42
ERROR = 0x7F
SET_MODE = 1
SET_RATE = 2
SET_AMC = 3
CALIBRATE = 4
SET_TEST = 5
DIAGNOSTIC = 6
GET_STATUS = 7
START = 8
STOP = 9
ACK_PENDING = 0
ACK_APPLIED = 1
ACK_FAILED = 2

RX_ERROR_TEXT = {
    0: "정상 수신",
    1: "수신 데이터 없음 (빛 변화 없음 1초)",
    2: "빛은 있으나 프레임 없음 (3.5초)",
    3: "체크섬(CRC) 오류",
    4: "헤더 불일치 (run/epoch/속도)",
    6: "수광 포화 (ADC 최대)",
    7: "극성 반전 수신",
}


@dataclass
class Frame:
    type: int
    source: int
    flags: int
    run: int
    epoch: int
    seq: int
    timestamp: int
    data: bytes


def crc16(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = (
                ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
            )
    return crc


def cobs_encode(raw: bytes) -> bytes:
    out = bytearray([0])
    code_i = 0
    code = 1
    for b in raw:
        if b == 0:
            out[code_i] = code
            code_i = len(out)
            out.append(0)
            code = 1
        else:
            out.append(b)
            code += 1
            if code == 255:
                out[code_i] = code
                code_i = len(out)
                out.append(0)
                code = 1
    out[code_i] = code
    return bytes(out)


def cobs_decode(data: bytes) -> bytes:
    if not data or 0 in data:
        raise ValueError("invalid COBS frame")
    out = bytearray()
    i = 0
    while i < len(data):
        code = data[i]
        if code == 0:
            raise ValueError("zero COBS code")
        i += 1
        end = i + code - 1
        if end > len(data):
            raise ValueError("truncated COBS block")
        out.extend(data[i:end])
        i = end
        if code != 255 and i < len(data):
            out.append(0)
    return bytes(out)


def encode(f: Frame) -> bytes:
    n = len(f.data)
    if n > MAX_PAYLOAD:
        raise ValueError("payload exceeds 104 bytes")
    raw = (
        HEADER.pack(
            VERSION, f.type, f.source, f.flags, f.run, f.epoch, f.seq, f.timestamp, n, 0
        )
        + f.data
    )
    raw += struct.pack("<H", crc16(raw))
    wire = cobs_encode(raw) + b"\0"
    if len(raw) > MAX_DECODED or len(wire) > MAX_WIRE:
        raise ValueError("frame too large")
    return wire


def decode(wire: bytes) -> Frame:
    raw = cobs_decode(wire)
    if len(raw) < HEADER.size + 2 or len(raw) > MAX_DECODED:
        raise ValueError("decoded length out of bounds")
    ver, typ, src, flags, run, epoch, seq, ts, n, res = HEADER.unpack_from(raw)
    if ver != VERSION or res != 0 or n > MAX_PAYLOAD or len(raw) != HEADER.size + n + 2:
        raise ValueError("header/length invalid")
    if struct.unpack_from("<H", raw, len(raw) - 2)[0] != crc16(raw[:-2]):
        raise ValueError("CRC16 mismatch")
    return Frame(typ, src, flags, run, epoch, seq, ts, raw[20:-2])


class StreamParser:
    def __init__(self, expiry_s=2.0):
        self.buf = bytearray()
        self.dropping = False
        self.started = 0.0
        self.expiry_s = expiry_s
        self.errors = 0
        self.expired = 0

    def feed(self, data: bytes, now: float):
        result = []
        for b in data:
            if self.buf and now - self.started > self.expiry_s:
                self.buf.clear()
                self.dropping = False
                self.errors += 1
                self.expired += 1
            if b == 0:
                if self.dropping:
                    self.dropping = False
                    self.buf.clear()
                    continue
                if self.buf:
                    try:
                        result.append(decode(bytes(self.buf)))
                    except ValueError:
                        self.errors += 1
                    self.buf.clear()
                continue
            if self.dropping:
                continue
            if not self.buf:
                self.started = now
            if len(self.buf) >= MAX_WIRE - 1:
                self.buf.clear()
                self.dropping = True
                self.errors += 1
            else:
                self.buf.append(b)
        return result


def control_payload(
    command_id: int, opcode: int, mode: int = 0, rate: int = 0, target_epoch: int = 0
) -> bytes:
    return struct.pack("<IBBBBH", command_id, opcode, mode, rate, 0, target_epoch)


def parse_ack(data: bytes):
    if len(data) < 8:
        raise ValueError("short ACK")
    return struct.unpack_from("<IBBH", data)


def parse_metrics(data: bytes):
    """Returns schema dict; validates exact fragment payload and reserved tails."""
    if len(data) not in (68, 88, 104):
        raise ValueError("METRICS payload length invalid")
    window, frag, total, mode, node = struct.unpack_from("<IBBBB", data)
    if (
        total != 2
        or frag not in (0, 1)
        or node not in (1, 2, 3)
        or mode not in (0, 1)
        or len(data) < (68 if frag == 0 else 88)
    ):
        raise ValueError("METRICS prefix invalid")
    v = data[8:]
    if frag == 0:
        names = (
            "elapsed_cycles",
            "core_hz",
            "idle_loops",
            "baseline_loops",
            "baseline_cycles",
            "expected_samples",
            "retrieved_samples",
            "consumed_samples",
            "half_overwrite_events",
            "dma_te",
            "uart_ore",
            "transport_crc_fail",
            "transport_gap",
            "scope_skipped",
            "validity_flags",
        )
        vals = struct.unpack("<15I", v[:60])
        tail = v[60:]
    else:
        names = (
            "confirmed_optical_tx",
            "aligned_frames",
            "compared_bits",
            "error_bits",
            "optical_crc_bad",
            "missing_frames",
            "unaligned_frames",
            "ambient_adc",
            "snr_mdb",
            "snr_valid",
            "capture_n",
            "capture_min_error",
            "capture_max_error",
            "capture_sum_error",
            "capture_sum_error_sq",
            "overcapture_events",
        )
        fmt = "<IIQQIIIIiIIiiqQI"
        vals = struct.unpack(fmt, v[:80])
        tail = v[80:]
    if any(tail):
        raise ValueError("METRICS reserved tail not zero")
    out = dict(zip(names, vals))
    out.update(window_id=window, fragment=frag, mode=mode, node_id=node)
    return out


def parse_rx_status(data: bytes) -> dict:
    """RX_STATUS (0x13) payload, 44 bytes little-endian."""
    if len(data) != 44:
        raise ValueError("RX_STATUS payload length invalid")
    (rid, node, code, last_event, flags, ok, crc, hdr, mism, tmo, tx, since,
     contrast, level, peak, _res) = struct.unpack("<IBBBBIIIIIIIHHHH", data)
    if node not in (1, 2):
        raise ValueError("RX_STATUS node invalid")
    return dict(
        report_id=rid,
        node=node,
        code=code,
        code_text=RX_ERROR_TEXT.get(code, f"알 수 없는 코드 {code}"),
        last_event=last_event,
        last_event_text=RX_ERROR_TEXT.get(last_event, f"알 수 없는 코드 {last_event}"),
        light_changing=bool(flags & 1),
        saturated=bool(flags & 2),
        inverted=bool(flags & 4),
        link_ok=bool(flags & 8),
        frames_ok=ok,
        crc_errors=crc,
        header_errors=hdr,
        ack_mismatch=mism,
        ack_timeouts=tmo,
        tx_frames=tx,
        ms_since_last_ok=None if since == 0xFFFFFFFF else since,
        contrast=contrast,
        level=level,
        peak=peak,
    )


def parse_rear_state(data: bytes) -> dict:
    """REAR_STATE (0x14) payload from #2, 16 bytes little-endian.

    The brake is automatic: source 0 none, 3 front brake pedal, 4 front STOP, 5 self test.
    flags bit0 = fresh optical link (frame within 1.5 s), bit1 moving, bit2 front STOP,
    bit3 releasing, bit4 = bytes [14..15] hold the gap (x10, 0.1 m). rear_speed_x10 is the
    simulated rear-car speed (0..1100, 1000 = 80 km/h; may exceed 100 %).
    """
    if len(data) != 16:
        raise ValueError("REAR_STATE payload length invalid")
    rid, front, angle, target, rear, flags, src, gap = struct.unpack("<IHHHHBBH", data)
    none = lambda v: None if v == 0xFFFF else v
    return dict(
        report_id=rid,
        front_speed_x10=none(front),
        brake_angle_x10=angle,
        brake_target_x10=target,
        rear_speed_x10=none(rear),
        link_ok=bool(flags & 1),
        moving=bool(flags & 2),
        front_stop=bool(flags & 4),
        releasing=bool(flags & 8),
        source=src,
        fresh=bool(flags & 1),
        gap_m=(gap / 10 if flags & 16 else None),
    )


def parse_speed_payload(data: bytes) -> dict:
    """16-byte speed frame payload (TX_REFERENCE data / RX_CANDIDATE data[19..34]).

    [0..1] slider ADC (brake pedal raw), [2..3] speed %, [4..5] brake x10,
    [6..7] speed x10, [8..9] flags (bit13 speed, bit14 STOP, bit15 brake/speed x10
    present), [10..11] seq, [12..15] ms. Without bit15 the x10 fields are unused:
    brake_x10 is None and speed_x10 = speed % * 10.
    """
    if len(data) != 16:
        raise ValueError("speed payload length invalid")
    adc, pct, brake, speed10, flags, _seq, _ms = struct.unpack("<HHHHHHI", data)
    has = bool(flags & 0x8000)
    return dict(
        slider_adc=adc,
        speed_pct=pct,
        brake_x10=brake if has else None,
        speed_x10=speed10 if has else pct * 10,
        front_stop=bool(flags & 0x4000),
        is_speed=bool(flags & 0x2000),
        code=(flags >> 8) & 7,
        has_brake=has,
    )
