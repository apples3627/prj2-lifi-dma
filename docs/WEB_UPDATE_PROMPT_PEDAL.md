# 웹 개발자에게 붙여넣을 프롬프트 (브레이크 페달 변경분만)

> **이후 변경**: 뒷차 속도·간격은 #2의 뒷차 모델이 계산하며 REAR_STATE [14..15]는 forward_seq가 아니라 간격(0.1 m)이다. 최신 웹 변경은 [WEB_UPDATE_PROMPT_AEB.md](WEB_UPDATE_PROMPT_AEB.md)를 따른다.

아래 `---` 사이를 그대로 전달한다. 첨부: 최신 `web/link-monitor.js`.

---

# 요청: 앞차 = 기본 80 km/h 주행, 슬라이더 = 앞차 브레이크 페달

하드웨어가 바뀌었다. 사이트의 `hardware.js`(`const MAX_SPEED = 80`은 이미 적용했다고 가정)가 지금은 슬라이더 ADC로 앞차 속도를 계산한다(`sliderSpeed(sliderVolts(adc))`, TX_REFERENCE source 1; RX는 `speedPercent` 또는 ADC). 이제 슬라이더는 속도가 아니라 **앞차 브레이크 페달**이고, 앞차는 전원을 켜면 100 % = 80 km/h로 달린다. 아래만 바꿔 달라. `link-monitor.js`는 **최신본으로 교체**한다(`parseSpeedPayload`, tx/rx 항목의 `speed`, rearState source `'brake'` 추가).

## 속도 프레임 payload (16 B, little-endian)
TX_REFERENCE source 1의 data[16] / RX_CANDIDATE source 2의 data[19..34]

| offset | 필드 |
|---|---|
| 0..1 | 슬라이더 ADC (페달 원시값) |
| 2..3 | 속도 % (0..100 정수) |
| 4..5 | 브레이크 x10 (0..1000, STOP이면 1000) |
| 6..7 | 속도 x10 (0..1000) |
| 8..9 | flags: bit13 속도 프레임, bit14 앞차 STOP, **bit15 = [4..7] 필드 있음** |
| 10..11 | seq |
| 12..15 | ms |

`parseSpeedPayload(bytes)` → `{ sliderAdc, speedPct, brakeX10, speedX10, frontStop, hasBrake }` (bit15 없으면 `brakeX10 = null`, `speedX10 = speedPct * 10`). km/h = % × 0.8.

## 변경 사항
1. **앞차 속도**는 슬라이더 ADC로 계산하지 말고 payload [6..7] 속도 x10 (/10 % × 0.8 km/h)을 쓴다. bit15가 없으면 [2..3] %를 쓴다. 시작 값은 80 km/h.
2. **슬라이더 = 앞차 브레이크 페달.** payload [4..5] / 10 %를 "앞차 브레이크" 게이지로 표시한다(STOP이면 100 %).
3. **뒷차 속도** = REAR_STATE `rear_speed_x10 / 10` % × 0.8 (= 앞차 속도). 없으면 RX_CANDIDATE source 2 payload에서 같은 방식으로 구한다.
4. **뒷차 브레이크(스텝모터) 패널**(brake-panel.js): source 3 라벨을 `'앞차 감속'` → **`'앞차 브레이크'`**로 바꾼다(최신 `link-monitor.js`의 source 키는 `'brake'`, 기존 `'decel'` 대체). 각도 = 앞차 페달 % × 90°이며, 실제 뒤따르는 차처럼 앞차가 다시 속도를 낼 때까지 유지한다(페달을 줄여도 안 내려가고, 앞차 속도가 오르기 시작하면 현재 페달 값으로 돌아감. 링크가 끊겨도 유지). 예: `sourceLabels = { brake:'앞차 브레이크', stop:'앞차 정지', selftest:'전원 자가 점검' }`.
5. **3D 장면**: 앞차 브레이크등 = 앞차 페달 %(payload [4..5]/10), 뒷차 브레이크등 = 뒷차 각도 / 90°(`brakeAngleX10 / 900`). 두 차 모두 payload 속도로 움직인다.
6. **안내 문구**: "기본 80 km/h 주행, 슬라이더 = 앞차 브레이크, #1 B1 비상정지".

## 동작 참고 (표시 검증용)
- 페달 100 %: 80→0 km/h 약 2초(40 km/h/s), 50 %: 약 4초, 25 %: 약 8초. 페달 2 % 미만이면 약 9.6 km/h/s로 다시 80 km/h까지 가속(약 8.3초).
- 프레임은 기본적으로 연속 송신(High 4 kbit/s에서 초당 약 14개; `TX_INTERVAL_MS=1000` 빌드는 속도·페달·STOP이 바뀔 때, 300 ms 반복, 1초 keep-alive).
- #1 B1 = 비상정지(브레이크 100 %, 페달을 3 % 움직이면 해제).

## 확인
1. 전원 직후 앞차·뒷차 모두 80 km/h로 표시된다(슬라이더를 건드리지 않아도).
2. 슬라이더를 누르면 앞차 브레이크 게이지가 오르고 속도가 줄며, 뒷차 스텝모터 각도 = 페달 × 90°.
3. 페달을 줄여도 각도는 유지되고, 페달을 풀어 앞차 속도가 다시 오르기 시작하면 각도가 0°로 돌아간다(속도는 80 km/h로 오른다).
