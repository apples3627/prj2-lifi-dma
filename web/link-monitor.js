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
 * 화면은 linkLog.streams['1tx'|'1rx'|'2rx'|'2tx'] (최신이 앞), linkLog.status[node],
 * linkLog.events 를 그리면 된다.
 */

export const RX_STATUS = 0x13;
const TX_REFERENCE = 0x10;
const RX_CANDIDATE = 0x11;

export const RX_ERROR_TEXT = {
  0: '정상 수신',
  1: '수신 데이터 없음 (빛 변화 없음 1초)',
  2: '빛은 있으나 프레임 없음 (3.5초)',
  3: '체크섬(CRC) 오류',
  4: '헤더 불일치 (run/epoch/속도)',
  5: 'ACK 내용 불일치',
  6: '수광 포화 (ADC 최대)',
  7: '극성 반전 수신',
  8: 'ACK 시간 초과 (1.5초)',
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
    if (node !== 1 && node !== 2) return null;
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
      ackMismatch: payload.getUint32(20, true),
      ackTimeouts: payload.getUint32(24, true),
      txFrames: payload.getUint32(28, true),
      msSinceOk: since === 0xffffffff ? null : since,
      contrast: payload.getUint16(36, true),
      level: payload.getUint16(38, true),
      peak: payload.getUint16(40, true),
    };
  }
  if (type === TX_REFERENCE && (source === 1 || source === 2)) {
    if (n !== 22 || payload.getUint8(5) !== 16) return null;
    return {
      kind: 'tx',
      node: source,
      seq: payload.getUint32(0, true),
      rate: payload.getUint8(4),
      bytes: bytesOf(payload, 6, 16),
    };
  }
  if (type === RX_CANDIDATE && (source === 1 || source === 2)) {
    if (n !== 36) return null;
    const status = payload.getUint16(16, true);
    return {
      kind: 'rx',
      node: source,
      seq: payload.getUint32(4, true),
      status,
      crcOk: !!(status & 4),
      headerOk: !!(status & 1),
      inverted: !!(status & 8),
      prbs: !!(status & 16),
      match: !!(status & 32),
      stop: !!(status & 64),
      bytes: bytesOf(payload, 19, 16),
    };
  }
  return null;
}

export function createLinkLog(limit = 50) {
  const streams = { '1tx': [], '1rx': [], '2rx': [], '2tx': [] };
  const status = {};
  const events = [];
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
    } else if (entry.kind === 'tx' || entry.kind === 'rx') {
      unshift(streams[`${entry.node}${entry.kind}`], stamped);
    }
  }
  return { push, streams, status, events };
}
