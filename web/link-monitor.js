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
 * 브레이크는 자동이다(앞차 브레이크 페달 % x 90°, 앞차가 다시 속도를 낼 때까지 유지, 링크 끊겨도 유지). 명령 인코더는 없다.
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

/**
 * 속도 프레임 payload(16 B, TX_REFERENCE의 data / RX_CANDIDATE의 data[19..34]) 해석.
 * [0..1] 슬라이더 ADC(앞차 브레이크 페달 원시값), [2..3] 속도 %(정수),
 * [4..5] 브레이크 x10 (0..1000, STOP이면 1000), [6..7] 속도 x10 (0..1000),
 * [8..9] flags (bit13 속도 프레임, bit14 앞차 STOP, bit15 브레이크/속도 x10 필드 있음),
 * [10..11] seq, [12..15] ms. km/h = % * 0.8.
 * bit15가 없으면 brakeX10 = null, speedX10 = speedPct * 10.
 */
export function parseSpeedPayload(bytes) {
  const v = new DataView(bytes.buffer, bytes.byteOffset, 16);
  const flags = v.getUint16(8, true);
  const hasBrake = !!(flags & 0x8000);
  const speedPct = v.getUint16(2, true);
  return {
    sliderAdc: v.getUint16(0, true),
    speedPct,
    brakeX10: hasBrake ? v.getUint16(4, true) : null,
    speedX10: hasBrake ? v.getUint16(6, true) : speedPct * 10,
    frontStop: !!(flags & 0x4000),
    hasBrake,
  };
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
      releasing: !!(flags & 8), // 모터가 0°로 돌아가는 중 (rearSpeedX10은 0..1100까지 올 수 있다)
      source: ({ 3: 'brake', 4: 'stop', 5: 'selftest' })[payload.getUint8(13)] ?? null, // 0 없음(null), 3 앞차 브레이크(페달), 4 앞차 정지, 5 전원 자가 점검
      fresh: !!(flags & 1), // 1.5초 안에 광 프레임이 있었다
      gapM: flags & 16 ? payload.getUint16(14, true) / 10 : null, // bit4: [14..15] = #2 추정 간격(0.1 m)
    };
  }
  if (type === TX_REFERENCE && source === 1) {
    if (n !== 22 || payload.getUint8(5) !== 16) return null;
    const bytes = bytesOf(payload, 6, 16);
    return {
      kind: 'tx',
      node: 1,
      speed: parseSpeedPayload(Uint8Array.from(bytes)),
      seq: payload.getUint32(0, true),
      rate: payload.getUint8(4),
      bytes,
    };
  }
  if (type === RX_CANDIDATE && source === 2) {
    if (n !== 36) return null;
    const status = payload.getUint16(16, true);
    const bytes = bytesOf(payload, 19, 16);
    return {
      kind: 'rx',
      node: 2,
      speed: parseSpeedPayload(Uint8Array.from(bytes)),
      seq: payload.getUint32(4, true),
      status,
      crcOk: !!(status & 4),
      headerOk: !!(status & 1),
      inverted: !!(status & 8),
      prbs: !!(status & 16),
      bytes,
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
