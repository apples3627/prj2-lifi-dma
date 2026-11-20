# 웹 개발자에게 붙여넣을 프롬프트 (Little Highway 업데이트)

아래 `---` 사이의 내용을 그대로 복사해서 전달한다. 이 문서만으로 작업할 수 있도록 작성했다. 첨부로 `web/link-monitor.js`(이 저장소)를 함께 준다.

---

# 요청: Little Highway 사이트를 "단방향 광 링크 + 뒷차 브레이크" 하드웨어에 맞게 수정

PRJ2 하드웨어(STM32 Li-Fi 자동차)가 바뀌었다. 기존 사이트(Web Serial로 Uno 포트를 500,000 baud, 8N1로 연다, 프레임은 COBS + CRC16-CCITT-FALSE, 헤더 `<BBBBHHIIHH>`)는 그대로 쓰고, 아래 네 가지를 바꿔 달라. 첨부한 `link-monitor.js`는 ES module이며 프레임 해석과 브레이크 명령 인코더가 이미 들어 있다. 이 파일을 `prj2.js` 옆에 두고 import해서 쓴다.

## 1. 광 링크가 단방향(#1 앞차 → #2 뒷차)으로 바뀜: 제거할 것

- **source 1인 RX_CANDIDATE(type 0x11)** — 예전 뒷차 ACK(echo)다. 더 이상 오지 않는다. 처리·표시 코드를 모두 지운다 (ACK seq, 일치 여부, 뒷차 정지 요청, "뒷차가 받은 속도"로 쓰던 부분 포함).
- **source 2인 TX_REFERENCE(type 0x10)** — 예전 ACK 송신 기록이다. 더 이상 오지 않는다. 지운다. TX_REFERENCE는 **source 1만** 쓴다(앞차 속도의 출처, 아래 2번).
- **"#1 수신 상태" 카드/목록, "#1 수신(ACK)" 목록, "#2 송신(ACK)" 목록**을 지운다.
- **RX_STATUS(type 0x13)는 이제 #2(source 2, payload의 node = 2)만** 온다. 그리고 payload의 `ack_mismatch`, `ack_timeouts`, `tx_frames` 필드는 항상 0이다. 오류 코드 5(ACK 내용 불일치)와 8(ACK 시간 초과)은 더 이상 나오지 않는다. 표시하지 않아도 된다.
- 결과적으로 "송수신 데이터" 메뉴는 **#1 송신 / #2 수신 두 목록 + #2 수신 상태 카드 + 오류 이벤트 목록**만 남는다. `link-monitor.js`의 `createLinkLog()`는 이미 이렇게 바뀌어 있다: `log.streams['1tx'|'2rx']`, `log.status[2]`, `log.events`, `log.rearState`.

## 2. 뒷차 속도는 REAR_STATE에서 가져오기

- 앞차 속도: **지금처럼** source 1 TX_REFERENCE에서 가져온다(변경 없음). 0~100 % → 0~120 km/h (km/h = % × 1.2).
- 뒷차 속도: 새 프레임 **REAR_STATE(type 0x14, source 2, payload 16 B)** 의 `rear_speed_x10 / 10` (%) × 1.2 = km/h. 이 값은 이미 **브레이크가 반영된 값**이다(`앞차 속도 × (1 − 브레이크각도/90°)`). 값이 `null`(0xFFFF, 아직 없음)이거나 REAR_STATE가 3.5초 넘게 안 오면 기존 방식(source 2 RX_CANDIDATE에서 CRC를 통과한 속도 프레임으로 뒷차 속도 계산)으로 대체한다.
- 앞차가 STOP이면 `front_speed_x10`은 0이고 flags bit2가 켜진다. 기존 STOP 표시 규칙은 그대로다.

### REAR_STATE 바이트 레이아웃 (payload 16 B, little-endian)

| offset | 필드 | 설명 |
|---|---|---|
| 0 | report_id u32 | 증가하는 번호 |
| 4 | front_speed_x10 u16 | 앞차 속도 0.1 %. 앞차 STOP이면 0, 0xFFFF = 아직 없음 |
| 6 | brake_angle_x10 u16 | 현재 브레이크 각도 0.1° (0..900) |
| 8 | brake_target_x10 u16 | 목표 각도 0.1° (0..900) |
| 10 | rear_speed_x10 u16 | 뒷차 속도 0.1 % = front × (1 − angle/90°). 0xFFFF = 없음 |
| 12 | flags u8 | bit0 정방향 링크 OK(3.5초 안에 정상 프레임), bit1 모터 움직임, bit2 앞차 STOP, bit3 B1 누르는 중 |
| 13 | brake_source u8 | 0 없음, 1 보드 B1 버튼, 2 웹/PC 명령 |
| 14 | forward_seq u16 | 마지막 정방향 광 프레임 seq의 하위 16 bit |

브레이크가 움직이는 동안 100 ms마다, 그렇지 않으면 1초마다 온다. `link-monitor.js`의 `parseLinkFrame(type, source, payload)`가 `0x14`를 이미 해석해 다음 객체를 돌려준다(0xFFFF는 `null`):

```js
{ kind: 'rearState', frontSpeedX10, brakeAngleX10, brakeTargetX10, rearSpeedX10,
  linkOk, moving, frontStop, buttonHeld, source, forwardSeq }
```

## 3. 브레이크 UI

뒷차 상태 패널을 추가한다(데이터 출처는 `linkLog.rearState`, 최근 REAR_STATE).

- **각도 게이지**: 0~90° 반원/막대 게이지. 값 = `brakeAngleX10 / 10`. 옆에 숫자(예: `45.0°`).
- **목표 각도**: 게이지에 목표 눈금 또는 숫자로 `brakeTargetX10 / 10`°. 현재와 목표가 다르면 "이동 중"(`moving`)을 깜빡임/아이콘으로 표시.
- **뒷차 감속량**: `(앞차 km/h − 뒷차 km/h)`를 `−NN.N km/h`로 표시 (둘 다 값이 있을 때만).
- **출처**: `source` 0 → 표시 안 함/"없음", 1 → "차량 B1 버튼", 2 → "웹 명령". `buttonHeld`이면 "B1 누르는 중".
- **상태 문구**: `linkOk`가 false면 "광 링크 끊김", `frontStop`이면 "앞차 정지". REAR_STATE가 3.5초 넘게 안 오면 패널을 회색 처리하고 "브레이크 상태 대기"를 표시.

## 4. 브레이크 조작: 슬라이더 + 해제 버튼 (SET_BRAKE 명령)

- **슬라이더**: 0~100 %, 0.1 % 단위 가능. 100 % = 브레이크 90°. 슬라이더 값 `p`(%)를 `value = Math.round(p * 10)`(0~1000)로 바꿔 보낸다.
- **"브레이크 해제" 버튼**: `value = 0`을 보내고 슬라이더도 0으로 돌린다.
- 해상도: 기본값에서 펄스 1개가 1.8°(뒷차 속도 2 %)이므로 value가 그보다 작게 변해도 모터는 펄스 단위로 움직인다. 마이크로스텝을 쓰면 더 세밀하다(1/8이면 0.225° 약 0.25 %). 모터는 웹 명령에서 0→90°를 약 0.4초에 움직인다.
- **전송 빈도**: 슬라이더를 드래그하는 동안은 **50~100 ms 간격으로 묶어서(throttle)** 마지막 값만 보낸다. 놓았을 때(`change`)는 마지막 값을 반드시 한 번 더 보낸다. 같은 값은 다시 보내지 않는다.
- 명령은 한 번에 하나씩 보낸다(Uno는 #3에 못 넘긴 명령을 하나만 보관). 이전 명령의 ACK를 못 받았다면(아래) 새 값이 들어왔을 때 대기 중인 값만 최신으로 덮어쓴다.
- 값 > 1000은 보드가 무시하므로 항상 0~1000으로 clamp한다.

### SET_BRAKE 프레임 형식

기존 DMA ON/OFF 명령과 같은 CONTROL 프레임(type 0x40, source 0, flags 0)이다. 차이는 **epoch를 바꾸지 않는다**(header의 epoch = 가장 최근에 받은 프레임의 현재 epoch, +1 하지 않음).

header 20 B `<BBBBHHIIHH>`: version=1, type=0x40, source=0, flags=0, run, epoch(현재 값), seq=command_id, timestamp=0, length=10, reserved=0.

payload `<IBBBBH>` (10 B):

| offset | 필드 | 값 |
|---|---|---|
| 0 | command_id u32 | 기존 규칙과 동일: 1부터 증가, 0x40000000 미만 |
| 4 | opcode u8 | **11** (SET_BRAKE) |
| 5 | mode u8 | 0 |
| 6 | rate u8 | 0 |
| 7 | reserved u8 | 0 |
| 8 | value u16 | 브레이크 0~1000 (0.1 %, 1000 = 90°) |

그 뒤에 CRC-16/CCITT-FALSE(초기값 0xFFFF, 다항식 0x1021, header+payload 전체, little-endian 2 B)를 붙이고 COBS 인코딩 후 끝에 `0x00`을 붙인다.

### run / command_id / ACK 규칙 (기존 DMA 명령과 동일)

- `run`: 페이지를 열 때마다 1~65535 사이로 새로 정한 값(기존 DMA 명령에 쓰는 것과 **같은 run**을 쓴다). `command_id`: 같은 run 안에서 1부터 증가, 기존 명령들과 **하나의 카운터를 공유**한다(브레이크 명령만 따로 1부터 다시 시작하지 않는다).
- #3은 SET_BRAKE를 #2로 중계하고 **거의 즉시 ACK(type 0x41, source 3) APPLIED**를 돌려준다. ACK payload `<IBBH>` = command_id, state(1 = APPLIED), reason, applied_epoch(= 현재 epoch). PENDING 대기나 epoch 대기는 필요 없다.
- ACK가 약 1초 안에 안 오면 **같은 command_id, 같은 바이트**로 다시 보낸다(최대 3회). FAILED reason 1(다른 명령 진행 중)이면 약 1초 뒤 같은 command_id로 재전송한다.
- 새 값을 보낼 때는 새 command_id를 쓴다(같은 `(command_id, run)`은 보드가 중복으로 보고 다시 적용하지 않는다).
- SET_BRAKE는 모드/속도(epoch)를 바꾸지 않고 측정을 멈추지 않는다.

### `encodeBrakeCommand` 사용법 (link-monitor.js)

COBS와 끝의 0x00까지 붙은 **전체 프레임**(`Uint8Array`)을 돌려준다. 그대로 시리얼 writer에 쓴다.

```js
import { parseLinkFrame, createLinkLog, encodeBrakeCommand } from './link-monitor.js';

const linkLog = createLinkLog(50);

// 수신: decodeFrame()이 성공해 raw(디코딩된 프레임)와 payload(DataView, 헤더 20 B와 끝 CRC 2 B 제외)가 있을 때
if (!(raw[3] & 4)) {
  const entry = parseLinkFrame(raw[1], raw[2], payload);
  if (entry) linkLog.push(entry, performance.now());
}
const rs = linkLog.rearState; // null 또는 { kind:'rearState', brakeAngleX10, rearSpeedX10, ... , at }

// 송신: 슬라이더 값 p (0~100 %)
async function sendBrake(percent) {
  const value = Math.round(percent * 10);          // 0..1000
  const id = nextCommandId++;                      // 기존 명령과 공유하는 카운터
  const wire = encodeBrakeCommand({ id, run: RUN_ID, epoch: currentEpoch, value });
  await serialWriter.write(wire);                  // ACK APPLIED(command_id = id)를 기다린다
}
```

- `currentEpoch`는 최근에 받은 프레임 header의 epoch(예: #3 METRICS나 HELLO)다. 기존 DMA 명령에서 "+1" 하던 것과 달리 **+1 하지 않는다**.
- 검증용 값: `encodeBrakeCommand({id:7, run:0x1234, epoch:5, value:450})` → hex `03014001043412050207010101010101020a010102070101020b010105c201411d00`

## 5. 3D 장면 연동

- 앞차는 지금처럼 TX_REFERENCE에서 온 속도로 움직인다.
- **뒷차 속도는 REAR_STATE의 `rear_speed_x10`(브레이크 반영)** 을 사용한다. 브레이크 각도가 커질수록 뒷차가 앞차보다 느려져 차간 거리가 벌어지고, 브레이크를 풀면(각도 0°) 뒷차 속도가 앞차 속도로 되돌아와야 한다. 속도 변화는 현재 장면의 가감속 보간을 그대로 쓰되 REAR_STATE 갱신(100 ms)에 맞춰 부드럽게 따라가게 한다.
- 앞차는 브레이크의 영향을 받지 않는다. 뒷차 브레이크등/표시가 있으면 `brakeAngleX10 > 0`일 때 켠다.
- REAR_STATE가 끊기면 위 2번의 대체 방식(RX_CANDIDATE source 2)으로 돌아간다.

## 6. 확인 목록

1. source 1 RX_CANDIDATE와 source 2 TX_REFERENCE를 받아도 화면이 깨지거나 에러가 나지 않는다(무시).
2. "송수신 데이터" 메뉴에 #1 송신, #2 수신, #2 수신 상태만 보인다.
3. REAR_STATE가 오면 각도 게이지·목표·감속량·출처·움직임이 갱신된다.
4. 슬라이더를 움직이면 50~100 ms 간격으로 SET_BRAKE가 나가고 ACK APPLIED가 확인된다. "브레이크 해제"는 value 0을 보낸다.
5. 3D 장면에서 뒷차가 브레이크에 따라 느려지고, 해제하면 앞차 속도로 돌아온다.
6. `encodeBrakeCommand({id:7, run:0x1234, epoch:5, value:450})`가 위 검증용 hex와 같다.

---
