/**
 * link-monitor.js - 송수신 데이터 메뉴용 프레임 해석기 (의존성 없음, ES module)
 *
 * 사용법 (사이트의 createUnoReader 안):
 *
 *   import { parseLinkFrame, createLinkLog } from './link-monitor.js';
 *   const linkLog = createLinkLog(50);
 *   ...
 *   // decodeFrame()이 성공해 raw(디코딩된 프레임 바이트)와 payload가 준비된 뒤:
 *   //   raw[0]=version, raw[1]=type, raw[2]=source, raw[3]=flags (bit2 = invalid)
 *   if (!(raw[3] & 4)) {                       // 기존처럼 invalid 플래그 프레임은 버린다
 *     const payload = new DataView(raw.buffer, raw.byteOffset + 20, raw.length - 22);
 *     const entry = parseLinkFrame(raw[1], raw[2], payload);
 *     if (entry) linkLog.push(entry, performance.now());
 *   }
 *
 * payload는 헤더(20 B)와 끝의 CRC16(2 B)을 뺀 프레임 payload를 가리키는 DataView다.
 * 광 링크는 단방향(#1 → #2)이다. 화면은 linkLog.streams['1tx'|'2rx'] (최신이 앞),
 * linkLog.status[2], linkLog.events, linkLog.rearState(뒷차 브레이크 상태)를 그리면 된다.
 *
 * 브레이크 명령 (웹 → #3 → #2):
 *   import { encodeBrakeCommand } from './link-monitor.js';
 *   const wire = encodeBrakeCommand({ id: commandId, run, epoch, value: 450 }); // 0..1000 (0.1 %)
 *   await writer.write(wire);   // COBS 프레임 + 끝 0x00, 그대로 시리얼에 쓴다
 */

export const RX_STATUS = 0x13;
export const REAR_STATE = 0x14;
const TX_REFERENCE = 0x10;
const RX_CANDIDATE = 0x11;

export const RX_ERROR_TEXT = {
  0: '정상 수신',
  1: '수신 데이터 없음 (빛 변화 없음 1초)',
  2: '빛은 있으나 프레임 없음 (3.5초)',
  3: '체크섬(CRC) 오류',
  4: '헤더 불일치 (run/epoch/속도)',
  6: '수광 포화 (ADC 최대)',
  7: '극성 반전 수신',
};

function bytesOf(view, offset, count) {
  const out = [];
  for (let i = 0; i < count; i++) out.push(view.getUint8(offset + i));
  return out;
}

export function parseLinkFrame(type, source, payload) {
  const n = payload.byteLength;
  if (type === RX_STATUS) {
    if (n !== 44) return null;
    const node = payload.getUint8(4);
    if (node !== 2) return null;
    const code = payload.getUint8(5);
    const flags = payload.getUint8(7);
    const since = payload.getUint32(32, true);
    return {
      kind: 'rxStatus',
      node,
      code,
      codeText: RX_ERROR_TEXT[code] ?? `알 수 없는 코드 ${code}`,
      lastEvent: payload.getUint8(6),
      flags: {
        signal: !!(flags & 1),
        saturated: !!(flags & 2),
        inverted: !!(flags & 4),
        linkOk: !!(flags & 8),
      },
      framesOk: payload.getUint32(8, true),
      crcErrors: payload.getUint32(12, true),
      headerErrors: payload.getUint32(16, true),
      msSinceOk: since === 0xffffffff ? null : since,
      contrast: payload.getUint16(36, true),
      level: payload.getUint16(38, true),
      peak: payload.getUint16(40, true),
    };
  }
  if (type === REAR_STATE && source === 2) {
    if (n !== 16) return null;
    const none = (v) => (v === 0xffff ? null : v);
    const flags = payload.getUint8(12);
    return {
      kind: 'rearState',
      frontSpeedX10: none(payload.getUint16(4, true)),
      brakeAngleX10: payload.getUint16(6, true),
      brakeTargetX10: payload.getUint16(8, true),
      rearSpeedX10: none(payload.getUint16(10, true)),
      linkOk: !!(flags & 1),
      moving: !!(flags & 2),
      frontStop: !!(flags & 4),
      buttonHeld: !!(flags & 8),
      source: payload.getUint8(13), // 0 없음, 1 B1, 2 명령
      forwardSeq: payload.getUint16(14, true),
    };
  }
  if (type === TX_REFERENCE && source === 1) {
    if (n !== 22 || payload.getUint8(5) !== 16) return null;
    return {
      kind: 'tx',
      node: 1,
      seq: payload.getUint32(0, true),
      rate: payload.getUint8(4),
      bytes: bytesOf(payload, 6, 16),
    };
  }
  if (type === RX_CANDIDATE && source === 2) {
    if (n !== 36) return null;
    const status = payload.getUint16(16, true);
    return {
      kind: 'rx',
      node: 2,
      seq: payload.getUint32(4, true),
      status,
      crcOk: !!(status & 4),
      headerOk: !!(status & 1),
      inverted: !!(status & 8),
      prbs: !!(status & 16),
      bytes: bytesOf(payload, 19, 16),
    };
  }
  return null;
}

export function createLinkLog(limit = 50) {
  const streams = { '1tx': [], '2rx': [] };
  const status = {};
  const events = [];
  let rearState = null;
  function unshift(list, item) {
    list.unshift(item);
    if (list.length > limit) list.length = limit;
  }
  function push(entry, at = Date.now()) {
    if (!entry) return;
    const stamped = { ...entry, at };
    if (entry.kind === 'rxStatus') {
      const old = status[entry.node];
      status[entry.node] = stamped;
      if (!old || old.code !== entry.code) {
        unshift(events, { at, node: entry.node, code: entry.code, text: entry.codeText });
      }
    } else if (entry.kind === 'rearState') {
      rearState = stamped;
    } else if (entry.kind === 'tx' || entry.kind === 'rx') {
      unshift(streams[`${entry.node}${entry.kind}`], stamped);
    }
  }
  return {
    push,
    streams,
    status,
    events,
    get rearState() {
      return rearState;
    },
  };
}

// ---- 브레이크 명령 인코더 (CONTROL opcode 11 SET_BRAKE) ----

export const SET_BRAKE = 11;

function crc16(bytes) {
  let crc = 0xffff;
  for (const b of bytes) {
    crc ^= b << 8;
    for (let i = 0; i < 8; i++) crc = crc & 0x8000 ? ((crc << 1) ^ 0x1021) & 0xffff : (crc << 1) & 0xffff;
  }
  return crc;
}

function cobsEncode(raw) {
  const out = [0];
  let codeIndex = 0;
  let code = 1;
  for (const b of raw) {
    if (b === 0) {
      out[codeIndex] = code;
      codeIndex = out.length;
      out.push(0);
      code = 1;
    } else {
      out.push(b);
      code++;
      if (code === 0xff) {
        out[codeIndex] = code;
        codeIndex = out.length;
        out.push(0);
        code = 1;
      }
    }
  }
  out[codeIndex] = code;
  return out;
}

/** value: 0..1000 (0.1 %, 1000 = 90°). 반환: COBS 인코딩 + 끝 0x00 프레임 (Uint8Array). */
export function encodeBrakeCommand({ id, run, epoch, value }) {
  const raw = new Uint8Array(20 + 10 + 2);
  const v = new DataView(raw.buffer);
  v.setUint8(0, 1); // version
  v.setUint8(1, 0x40); // CONTROL
  v.setUint8(2, 0); // source (web)
  v.setUint8(3, 0); // flags
  v.setUint16(4, run & 0xffff, true);
  v.setUint16(6, epoch & 0xffff, true);
  v.setUint32(8, id >>> 0, true); // seq = command id
  v.setUint32(12, 0, true); // timestamp
  v.setUint16(16, 10, true); // length
  v.setUint16(18, 0, true); // reserved
  v.setUint32(20, id >>> 0, true);
  v.setUint8(24, SET_BRAKE);
  v.setUint8(25, 0);
  v.setUint8(26, 0);
  v.setUint8(27, 0);
  v.setUint16(28, Math.max(0, Math.min(1000, Math.round(value))), true);
  v.setUint16(30, crc16(raw.subarray(0, 30)), true);
  const enc = cobsEncode(raw);
  enc.push(0);
  return Uint8Array.from(enc);
}
