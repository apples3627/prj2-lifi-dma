# 웹 개발자에게 붙여넣을 프롬프트 (Little Highway 업데이트)

> **이후 변경**: 뒷차 속도·간격은 #2의 뒷차 모델이 계산하며 REAR_STATE [14..15]는 forward_seq가 아니라 간격(0.1 m)이다. 최신 웹 변경은 [WEB_UPDATE_PROMPT_AEB.md](WEB_UPDATE_PROMPT_AEB.md)를 따른다.

아래 `---` 사이의 내용을 그대로 복사해서 전달한다. 이 문서만으로 작업할 수 있도록 작성했다. 첨부로 `web/link-monitor.js`(이 저장소)를 함께 준다.

---

# 요청: Little Highway 사이트를 "단방향 광 링크 + 뒷차 브레이크" 하드웨어에 맞게 수정

> 이전 프롬프트의 브레이크 슬라이더·SET_BRAKE는 취소한다. 브레이크는 앞차 브레이크 페달(슬라이더) 값에 따라 #2가 자동으로 표현하며 웹에서 조작하지 않는다(표시 전용).

PRJ2 하드웨어(STM32 Li-Fi 자동차)가 바뀌었다. 기존 사이트(Web Serial로 Uno 포트를 500,000 baud, 8N1로 연다, 프레임은 COBS + CRC16-CCITT-FALSE, 헤더 `<BBBBHHIIHH>`)는 그대로 쓰고, 아래를 바꿔 달라. 첨부한 `link-monitor.js`는 ES module이며 프레임 해석이 이미 들어 있다(브레이크 명령 인코더는 없다). 이 파일을 `prj2.js` 옆에 두고 import해서 쓴다.

## 1. 광 링크가 단방향(#1 앞차 → #2 뒷차)으로 바뀜: 제거할 것

- **source 1인 RX_CANDIDATE(type 0x11)** — 예전 뒷차 ACK(echo)다. 더 이상 오지 않는다. 처리·표시 코드를 모두 지운다 (ACK seq, 일치 여부, 뒷차 정지 요청, "뒷차가 받은 속도"로 쓰던 부분 포함).
- **source 2인 TX_REFERENCE(type 0x10)** — 예전 ACK 송신 기록이다. 더 이상 오지 않는다. 지운다. TX_REFERENCE는 **source 1만** 쓴다(앞차 속도의 출처, 아래 2번).
- **"#1 수신 상태" 카드/목록, "#1 수신(ACK)" 목록, "#2 송신(ACK)" 목록**을 지운다.
- **RX_STATUS(type 0x13)는 이제 #2(source 2, payload의 node = 2)만** 온다. 그리고 payload의 `ack_mismatch`, `ack_timeouts`, `tx_frames` 필드는 항상 0이다. 오류 코드 5(ACK 내용 불일치)와 8(ACK 시간 초과)은 더 이상 나오지 않는다. 표시하지 않아도 된다.
- 결과적으로 "송수신 데이터" 메뉴는 **#1 송신 / #2 수신 두 목록 + #2 수신 상태 카드 + 오류 이벤트 목록**만 남는다. `link-monitor.js`의 `createLinkLog()`는 이미 이렇게 바뀌어 있다: `log.streams['1tx'|'2rx']`, `log.status[2]`, `log.events`, `log.rearState`.

## 2. 뒷차 속도는 REAR_STATE에서 가져오기

- 앞차 속도: source 1 TX_REFERENCE payload의 속도 x10([6..7], /10 % × 0.8 = km/h; bit15 없으면 [2..3] %). 슬라이더 ADC로 계산하지 않는다(슬라이더는 앞차 브레이크 페달, 앞차는 기본 80 km/h 주행). 자세한 변경은 [WEB_UPDATE_PROMPT_PEDAL.md](WEB_UPDATE_PROMPT_PEDAL.md).
- 뒷차 속도: 새 프레임 **REAR_STATE(type 0x14, source 2, payload 16 B)** 의 `rear_speed_x10 / 10` (%) × 0.8 = km/h. 이 값은 **앞차 속도와 같다**(`rear_speed_x10 == front_speed_x10`, 브레이크에 의한 추가 감속 없음; 모터는 제동을 표현만 한다). 값이 `null`(0xFFFF, 아직 없음)이거나 REAR_STATE가 3.5초 넘게 안 오면 기존 방식(source 2 RX_CANDIDATE에서 CRC를 통과한 속도 프레임으로 뒷차 속도 계산)으로 대체한다.
- 앞차가 STOP이면 `front_speed_x10`은 0이고 flags bit2가 켜진다. 기존 STOP 표시 규칙은 그대로다.

### REAR_STATE 바이트 레이아웃 (payload 16 B, little-endian)

| offset | 필드 | 설명 |
|---|---|---|
| 0 | report_id u32 | 증가하는 번호 |
| 4 | front_speed_x10 u16 | 앞차 속도 0.1 %. 앞차 STOP이면 0, 0xFFFF = 아직 없음 |
| 6 | brake_angle_x10 u16 | 현재 브레이크 각도 0.1° (0..900) |
| 8 | brake_target_x10 u16 | 모터가 향하는 목표 각도 0.1° (0..900) |
| 10 | rear_speed_x10 u16 | 뒷차 속도 0.1 % = front_speed_x10. 0xFFFF = 없음 |
| 12 | flags u8 | bit0 정방향 링크 OK(3.5초 안에 정상 프레임), bit1 모터 움직임, bit2 앞차 STOP, bit3 해제 중(모터가 0°로 돌아가는 중) |
| 13 | brake_source u8 | 0 없음, 3 앞차 브레이크(페달), 4 앞차 정지, 5 전원 자가 점검 (1, 2는 쓰지 않음) |
| 14 | forward_seq u16 | 마지막 정방향 광 프레임 seq의 하위 16 bit |

모터가 움직이거나 앞차 속도·브레이크가 바뀌면 100 ms 안에, 그렇지 않으면 1초마다 온다. `link-monitor.js`의 `parseLinkFrame(type, source, payload)`가 `0x14`를 이미 해석해 다음 객체를 돌려준다(0xFFFF는 `null`):

```js
{ kind: 'rearState', frontSpeedX10, brakeAngleX10, brakeTargetX10, rearSpeedX10,
  linkOk, moving, frontStop, releasing, source /* null | 'brake' | 'stop' | 'selftest' */, forwardSeq }
```

## 3. 브레이크 패널 (표시 전용)

브레이크는 조작하지 않는다. **슬라이더·"브레이크 해제" 버튼·SET_BRAKE 명령은 만들지 않는다(없다).** #2 모터가 앞차 브레이크 페달 값 × 90°로 자동으로 돌고(앞차 STOP이면 90°), 값이 커지면 즉시 따라가며 실제 뒤따르는 차처럼 앞차가 다시 속도를 낼 때까지 유지한다(페달을 줄여도 안 내려가고, 앞차 속도가 오르기 시작하면 현재 페달 값으로 돌아감. 링크가 끊겨도 유지). 뒷차 상태 패널(데이터 출처는 `linkLog.rearState`)은 다음을 보여준다.

- **각도 게이지**: 0~90° 반원/막대 게이지. 값 = `brakeAngleX10 / 10`. 옆에 숫자(예: `45.0°`).
- **목표 각도**: 게이지에 목표 눈금 또는 숫자로 `brakeTargetX10 / 10`°. `moving`이면 이동 중 표시.
- **출처**: `source` `'brake'` → "앞차 브레이크", `'stop'` → "앞차 정지", `null` → 표시 안 함/"없음". `releasing`이면 "해제 중".
- **뒷차 속도**: `rearSpeedX10 / 10` % × 0.8 = km/h (= 앞차 속도). 값이 `null`이면 `-`.
- **상태 문구**: `linkOk`가 false면 "광 링크 끊김". REAR_STATE가 3.5초 넘게 안 오면 패널을 회색 처리하고 "브레이크 상태 대기"를 표시.

## 5. 3D 장면 연동

- 앞차는 TX_REFERENCE payload의 속도 x10으로 움직인다.
- **뒷차 속도는 REAR_STATE의 `rear_speed_x10`**(= 앞차 속도)을 사용한다. 속도 변화는 현재 장면의 가감속 보간을 그대로 쓰되 REAR_STATE 갱신(100 ms)에 맞춰 부드럽게 따라가게 한다.
- 뒷차 **브레이크등/밝기를 브레이크 각도에 비례**해 표시한다(예: 강도 = `brakeAngleX10 / 900`, 0°이면 꺼짐; 앞차 브레이크등은 앞차 페달 %). 이때 뒷차는 계속 앞차 속도를 따라간다(브레이크 때문에 더 느려지지 않는다).
- REAR_STATE가 끊기면 위 2번의 대체 방식(RX_CANDIDATE source 2)으로 돌아간다.

## 6. 확인 목록

1. source 1 RX_CANDIDATE와 source 2 TX_REFERENCE를 받아도 화면이 깨지거나 에러가 나지 않는다(무시).
2. "송수신 데이터" 메뉴에 #1 송신, #2 수신, #2 수신 상태만 보인다.
3. REAR_STATE가 오면 각도 게이지·목표·출처(앞차 브레이크/앞차 정지)·해제 중·뒷차 속도가 갱신된다. 조작 UI(슬라이더/해제 버튼)는 없다.
4. 3D 장면에서 뒷차가 앞차 속도를 따라가고, 브레이크등 강도가 각도에 비례한다. 앞차 페달을 누르면 각도가 커지고, 페달을 줄여도 각도는 유지되고, 페달을 풀어 앞차 속도가 오르기 시작하면 내려간다.

---
