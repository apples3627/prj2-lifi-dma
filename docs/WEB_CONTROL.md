# 웹 페이지에서 보드 제어하기 (DMA ON/OFF 비교)

웹 시뮬레이터(Little Highway 등)가 PC 대시보드 대신 Uno USB 포트로 명령을 보내 DMA/IRQ 모드를 바꾸고 결과를 비교할 때 지켜야 하는 규칙이다. 펌웨어 쪽 변경 없이 PC 대시보드(`pc/controller.py`)와 같은 경로를 사용한다. 기준 구현은 `pc/protocol.py`의 `encode()`와 `control_payload()`다.

```
웹 페이지 ──USB 500,000 baud──▶ Uno ──SPI──▶ #3 ──UART──▶ #1, #2
웹 페이지 ◀──── ACK / METRICS / REAR_STATE ──── #3 ◀── ACK ── #1, #2
```

- Web Serial로 Uno 포트를 **500,000 baud, 8N1**로 연다. Uno 포트는 한 프로그램만 열 수 있으므로 PC 대시보드를 닫는다.
- 명령은 한 번에 **하나씩** 보낸다. Uno는 #3에 전달하지 못한 명령을 하나만 보관한다.

## 1. 프레임 형식 (보내는 쪽과 받는 쪽 공통)

| 단계 | 내용 |
|---|---|
| header 20B, little-endian `<BBBBHHIIHH` | version=1, type, source, flags, run, epoch, seq, timestamp_us, length, reserved=0 |
| payload | `length` 바이트 (최대 104) |
| CRC16 2B, little-endian | CRC-16/CCITT-FALSE (초기값 0xFFFF, 다항식 0x1021, 반사 없음), header+payload 전체 |
| COBS 인코딩 후 `0x00` 1B | 전체 길이 128B 이하 |

웹 페이지의 기존 `prj2.js` 수신 코드가 이 형식을 이미 해석한다. 보낼 때는 같은 형식을 역순으로 만든다.

## 2. CONTROL 명령 (type 0x40, source 0)

header: `type=0x40`, `source=0`, `flags=0`, `run`, `epoch=target_epoch`, `seq=command_id`, `timestamp=0`, `length=10`.

payload `<IBBBBH` (10B):

| offset | 필드 | 값 |
|---|---|---|
| 0 | command_id u32 | 1부터 증가. **0x40000000 미만** (그 이상은 #3 내부 명령이 사용) |
| 4 | opcode u8 | 아래 표 |
| 5 | mode u8 | 0=IRQ(DMA OFF), 1=DMA ON. SET_AMC/SET_TEST에서는 0/1 on/off |
| 6 | rate u8 | 0=Low, 1=Mid, 2=High |
| 7 | reserved u8 | 0 |
| 8 | target_epoch u16 | 아래 규칙 |

| opcode | 이름 | epoch |
|---|---|---|
| 1 | SET_MODE | +1 |
| 2 | SET_RATE | +1 |
| 3 | SET_AMC (자동 속도 조절) | +1 |
| 4 | CALIBRATE (CPU 기준 측정, 약 6~7초) | +1 |
| 5 | SET_TEST (PRBS 시험 패턴) | +1 |
| 6 | DIAGNOSTIC (#2 지터 진단) | +1 |
| 7 | GET_STATUS | 유지 |
| 8 | START | 유지 |
| 9 | STOP | 유지 |

**반드시 지킬 것**

- `mode`는 0~1, `rate`는 0~2여야 한다. 범위를 벗어나면 #3이 명령을 무시한다. 모드와 상관없는 명령(SET_RATE, CALIBRATE 등)에도 **현재 mode/rate 값**을 넣는다.
- **run**: 페이지를 열 때마다 1~65535 사이 값을 새로 정한다(예: 난수). 보드는 마지막으로 적용한 `(command_id, run)` 쌍과 같은 명령이 오면 다시 적용하지 않고 APPLIED만 돌려준다. 새로고침 후 같은 run과 command_id 1을 다시 쓰면 첫 명령이 실제로 적용되지 않는다.
- **epoch**: 최근 받은 프레임 header의 epoch(#3 METRICS나 HELLO)를 기억했다가 위 표에서 "+1"인 명령은 그 값+1(65535 다음은 0)을 넣는다. 보드는 이 값을 새 epoch로 그대로 적용한다.
- 같은 명령을 다시 보낼 때는 **같은 command_id, 같은 바이트**를 그대로 보낸다.

예시 (run=0x1234, epoch=1, command_id=1, rate=Low). `pc/protocol.py`로 생성한 실제 바이트다.

```
SET_MODE DMA OFF: 03 01 40 01 04 34 12 01 02 01 01 01 01 01 01 01 02 0a 01 01 02 01 01 01 02 01 01 01 02 01 03 27 1b 00
SET_MODE DMA ON : 03 01 40 01 04 34 12 01 02 01 01 01 01 01 01 01 02 0a 01 01 02 01 01 01 03 01 01 01 02 01 03 76 b1 00
```

## 3. ACK 처리 (type 0x41, source 3만 사용)

payload `<IBBH`: command_id, state, reason, applied_epoch.

| state | 의미 | 웹 페이지 동작 |
|---|---|---|
| 0 PENDING | #3이 받았고 #1/#2 적용을 기다리는 중 | 계속 대기 |
| 1 APPLIED | #1, #2, #3 모두 적용 완료 | `run`이 내 run이고 `applied_epoch == target_epoch`이면 완료 |
| 2 FAILED, reason 1 | 다른 명령(#3 자동 속도 조절 등) 진행 중 | 약 1초 뒤 **같은 command_id**로 재전송 |
| 2 FAILED, reason 2 | 14초 동안 #1, #2 **둘 다** 아무 ACK도 보내지 않음 | #3 TX → #1/#2 RX 배선(#3 D6→#1 D2, #3 D8→#2 D2), 공통 GND |
| 2 FAILED, reason 3 | **#1만** 아무 ACK도 보내지 않음 | #3 D6(PB10) → #1 D2(PA10) 선, #1 전원·펌웨어 |
| 2 FAILED, reason 4 | **#2만** 아무 ACK도 보내지 않음 | #3 D8(PA9) → #2 D2(PA10) 선, #2 전원·펌웨어 |
| 2 FAILED, reason 5 | 두 보드 모두 명령을 받았지만 하나 이상이 적용을 끝내지 못함 | 보드가 다른 명령 처리 중이거나 멈춤. 해당 보드 리셋 |

- #3은 명령을 #1/#2에 보낸 뒤 각 보드의 APPLIED ACK가 올 때까지 300ms마다 다시 보낸다. 전환 후 재개(START)도 두 보드가 ACK할 때까지 최대 3초 동안 다시 보낸다. 그래서 UART 프레임 한두 개가 빠져도 전환이 끝난다. reason 2~4는 해당 보드가 14초 내내 응답하지 않은 경우, 즉 배선·전원·펌웨어 문제다.
- APPLIED가 4초(CALIBRATE는 20초) 안에 오지 않으면 같은 바이트를 다시 보낸다. 3번까지 시도한다.
- #1, #2, #3의 HELLO(type 0x01, source 1~3)가 모두 1초 주기로 들어오는 상태에서만 보낸다. 노드가 응답하지 않으면 FAILED reason 2~4가 된다.
- #3 보드의 B1 짧게 누르기와 #3 자동 속도 조절(AMC)도 같은 경로로 명령을 만든다. 이때 ACK의 command_id는 0x80000000 이상이므로 웹 페이지 명령과 구분해 무시한다. 현재 모드는 프레임 header `flags` bit0(1=DMA)로 확인한다.

## 4. DMA ON/OFF 비교 절차

1. **SET_TEST mode=1**: PRBS 시험 패턴 송신. 속도 입력 #1도 이 동안은 프레임을 쉬지 않고 연속 송신하므로 BER 표본이 충분하다. 시험 중에는 속도 프레임을 보내지 않아 속도 표시는 3.5초 뒤 비게 된다.
2. **CALIBRATE** 한 번: 각 노드의 idle 기준값을 잰다. 이후 METRICS validity bit4(16)가 켜지면 기준이 안정적이다.
3. 모드마다 반복: **SET_MODE mode=0 또는 1** → APPLIED 후 1~2초 버림 → 5초 이상 METRICS 수집. 순서 효과를 줄이려면 OFF→ON→ON→OFF처럼 번갈아 한다.
4. **SET_TEST mode=0**: 속도 제어로 돌아간다. #1은 곧바로(연속 송신이 기본이므로 한 프레임 안에, `TX_INTERVAL_MS=1000` 빌드면 1초 안에) 현재 속도를 다시 보낸다.

> SET_TEST 동안 #2는 브레이크를 0° ↔ 90°로 계속 왕복시키므로(REAR_STATE source 5, 뒷차 브레이크 모델은 일시 정지, SET_TEST mode=0이면 재개) 스텝모터 부하가 DMA ON/OFF 두 모드의 CPU 수치에 모두 들어간다. STP 펄스는 TIM1_CH1이 만든다(DMA ON 하드웨어 burst, OFF update 인터럽트). 이 구간의 REAR_STATE 각도는 시험용 왕복이므로 브레이크 표시로 해석하지 않는다.

> 기본 광 속도는 High(4 kbit/s, 프레임 72 ms)이고 #1은 프레임을 연속 송신하므로(`TX_INTERVAL_MS` 기본 0) TX_REFERENCE와 RX_CANDIDATE는 초당 약 14개씩 들어온다. 웹은 그 빈도를 전제로 갱신한다. 속도는 SET_RATE로 바꿀 수 있다.

### METRICS (type 0x30, 노드마다 1초에 한 쌍)

공통 prefix `<IBBBB>`: window_id, fragment(0/1), total=2, mode(0 IRQ/1 DMA), node. 같은 window_id의 fragment 0과 1을 묶는다. header의 run/epoch가 현재 값과 다르면 버린다.

fragment 0 (payload 68B), offset 8부터 u32 15개:

| offset | 필드 |
|---|---|
| 8 | elapsed_cycles |
| 12 | core_hz (72,000,000) |
| 16 | idle_loops |
| 20 | baseline_loops |
| 24 | baseline_cycles |
| 28 / 32 / 36 | expected / retrieved / consumed ADC 표본 (#2만 유효) |
| 40 | half_overwrite |
| 44 / 48 / 52 / 56 | dma_te / uart_ore / transport_crc / transport_gap |
| 60 | scope_skipped |
| 64 | validity_flags: bit0 CPU, bit1 표본 수, bit2 진단, bit3 BER 기준, bit4 기준 안정 |

CPU 사용률(%) = `100 − 100 × (idle_loops × baseline_cycles) / (baseline_loops × elapsed_cycles)`. flags bit0과 bit4가 모두 켜졌을 때만 유효하다.

ADC 표본 손실(#2): acquisition = (expected − retrieved)/expected, consumer = (retrieved − consumed)/retrieved. flags bit1일 때만 유효하다.

fragment 1 (payload 88B), #3(node 3)의 BER 값. epoch 시작부터 누적이다.

| offset | 필드 |
|---|---|
| 8 | confirmed_tx u32 |
| 12 | aligned_frames u32 |
| 16 | compared_bits u64 |
| 24 | error_bits u64 |
| 32 | crc_bad u32 |
| 36 | missing_frames u32 |
| 40 | unaligned u32 |
| 44 | ambient ADC u32 |
| 48 | snr_mdb i32 |
| 52 | snr_valid u32 |

BER = error_bits / compared_bits. node 3 fragment 0의 flags bit3이 켜져 있을 때만 유효하다.

## 역방향 프레임 (뒷차 ACK)

제거됨. 광 링크는 #1 → #2 단방향이며 source 1 RX_CANDIDATE(ACK)와 source 2 TX_REFERENCE는 더 이상 나오지 않는다.

## SET_BRAKE

제거됨. 뒷차 브레이크는 앞차 브레이크 페달 값에 따라 #2가 자동으로 표현하며 opcode 11은 없다(#3은 중계하지 않고 #2는 무시한다).

## REAR_STATE (type 0x14, source 2, 16 B)

#2가 모터 이동 중이거나 방금 바뀐 동안 100 ms마다, 그 외에는 1초마다 보낸다. #3이 그대로 전달한다. little-endian.

| offset | 필드 |
|---|---|
| 0 | report_id u32 |
| 4 | front_speed_x10 u16 (0.1 %, 마지막 정상 속도 프레임 기준; 앞차 STOP이면 0; 0xFFFF = 아직 없음) |
| 6 | brake_angle_x10 u16 (0.1°, 0..900) |
| 8 | brake_target_x10 u16 (모터가 향하는 각도) |
| 10 | rear_speed_x10 u16 (0.1 %, #2가 시뮬레이션한 뒷차 속도, 0..1100, 1000 = 80 km/h; 0xFFFF = 없음) |
| 12 | flags u8: bit0 광 링크 fresh(1.5초 안에 프레임), bit1 모터 움직임, bit2 앞차 STOP, bit3 해제 중(모터가 0°로 돌아가는 중), bit4 [14..15]가 간격 |
| 13 | brake_source u8: 0 없음, 3 앞차 브레이크(페달), 4 앞차 정지, 5 전원 자가 점검 (1, 2는 쓰지 않음) |
| 14 | gap_x10 u16 (0.1 m, #2 추정 간격; flags bit4일 때만 유효, forward_seq를 대체) |

km/h = % × 0.8 (1000 = 80 km/h, 최대 1100 = 88 km/h). 뒷차(#2)는 뒤따르는 차를 시뮬레이션한다(자기 속도와 앞차와의 간격). 앞차 제동 x(m/s²) = 앞차 페달 % × `FRONT_DECEL`(50 %/s of 80 km/h, 전체 페달 11.1 m/s²)이며 광 속도 프레임의 페달 필드로 안다. **뒷차 제동 = x · (1 − e^(−k/d))**(d = 간격 m, k = `REAR_K_M` 100 m): 가까우면 x에 가깝고 멀면 약하며 x를 넘지 않는다(연쇄 급정거 없음). 완만한 간격 제어기(제동 2 m/s² 이하, 앞차 가속의 1.5배 이하)가 간격을 `REAR_GAP_M` 32 m로 유지하며, 따라잡는 동안 뒷차는 순항 속도의 10 %까지(88 km/h) 올라갈 수 있어 REAR_STATE rear_speed_x10은 최대 1100이다. **광 프레임이 1.5초 없으면(빔 차단) 뒷차는 앞차를 전혀 모른다**: 속도를 유지하고 제동하지 않으며 스텝모터는 0°로 가므로 앞차와 충돌한다(웹은 유선 TX_REFERENCE의 실제 앞차 속도로 충돌을 계산한다). 스텝모터 각도 = 뒷차 제동 / 11.1 m/s² × 90°이며 즉시 조여지고 앞차 속도가 오르면 풀린다(기존 규칙), 링크가 fresh가 아니면 0°로 풀린다. 시뮬레이션(앞차 전제동 3초 후 해제): 최소 간격 약 21.8 m, 충돌 없음, 32 m로 복귀. 빔을 1.8초부터 막으면 약 4.4초에 충돌. `REAR_K_M`(100), `REAR_GAP_M`(32)은 main.c의 컴파일 상수이며 Makefile/환경 변수로 전달되지 않는다. `link-monitor.js`의 rearState는 `fresh`(bit0), `gapM`(bit4일 때 값/10, 아니면 null)를 갖고 `forwardSeq`는 없다. 기준 구현은 `pc/protocol.py`의 `parse_rear_state`다.

## 수신 에러 코드 (RX_STATUS 0x13)

#2(source 2, 수신기)만 1초마다, 그리고 `code`가 바뀐 뒤 100 ms 안에 보낸다. #3이 그대로 Uno/PC/웹으로 전달한다. payload 44 byte, little-endian. 명령으로 새 epoch가 시작되면 카운터는 0으로 돌아간다.

| offset | 필드 |
|---|---|
| 0 | report_id u32 |
| 4 | node u8 (항상 2) |
| 5 | code u8 (현재 상태, 아래 표) |
| 6 | last_event u8 (가장 최근 오류 이벤트 코드, 0 = 없음) |
| 7 | flags u8: bit0 빛 변화 있음(1초 안에 ADC p-p ≥ 150, RX_MIN_CONTRAST), bit1 포화(1초 안에 ADC ≥ 4090), bit2 마지막 정상 프레임 극성 반전, bit3 링크 OK(3.5초 안에 정상 프레임) |
| 8 | frames_ok u32 |
| 12 | crc_errors u32 |
| 16 | header_errors u32 (run/epoch/속도 불일치) |
| 20 | ack_mismatch u32 (항상 0) |
| 24 | ack_timeouts u32 (항상 0) |
| 28 | tx_frames u32 (항상 0) |
| 32 | ms_since_last_ok u32 (0xFFFFFFFF = 없음) |
| 36 | contrast u16 (마지막 256표본 block의 ADC max−min) |
| 38 | level u16 (slicer 임계값, ADC) |
| 40 | peak u16 (마지막 block의 ADC 최댓값) |
| 42 | reserved u16 |

| code | 이름 | 표시 문구 |
|---|---|---|
| 0 | OK | 정상 수신 |
| 1 | NO_SIGNAL | 수신 데이터 없음 (빛 변화 없음 1초) |
| 2 | NO_FRAME | 빛은 있으나 프레임 없음 (3.5초) |
| 3 | CRC | 체크섬(CRC) 오류 |
| 4 | HEADER | 헤더 불일치 (run/epoch/속도) |
| 5 | (사용 안 함) | 이전 ACK 불일치 — 더 이상 만들어지지 않음 |
| 6 | SATURATED | 수광 포화 (ADC 최대) |
| 7 | INVERTED | 극성 반전 수신 |
| 8 | (사용 안 함) | 이전 ACK 시간 초과 — 더 이상 만들어지지 않음 |

`code`의 우선순위: SATURATED > NO_SIGNAL > 3.5초 안의 오류 이벤트(CRC/HEADER) > NO_FRAME > INVERTED > OK. `last_event`는 같은 코드 값을 쓰며 0이면 오류 없음이다. 기준 구현은 `pc/protocol.py`의 `parse_rx_status`와 `RX_ERROR_TEXT`다.

## 송수신 데이터 메뉴

PC 대시보드의 "송수신 데이터" 탭(`pc/link_tab.py`)과 웹 모듈 `web/link-monitor.js`가 같은 내용을 보여준다. 광 링크는 단방향이므로 #1 송신과 #2 수신만 있다.

- 위쪽 카드: "#2 수신 상태". RX_STATUS의 큰 코드 문구(0이 아니면 빨간색), OK/CRC/헤더 카운터, contrast·level·peak, 마지막 정상 수신 후 경과 ms. #1의 수신 상태 카드는 없다.
- 아래쪽 목록 두 개(최신이 맨 위, 시간·seq·16 byte hex·상태):

| 목록 | 프레임 | 내용 |
|---|---|---|
| #1 송신 | TX_REFERENCE source 1 (22 B: optical_seq u32, rate u8, len=16 u8, data[16]) | 정방향으로 보낸 프레임. 속도/방향 프레임은 매번, 연속·PRBS 모드는 1 Hz |
| #2 수신 | RX_CANDIDATE source 2 | 정방향 수신. bit0 헤더 OK, bit2 CRC OK, bit3 반전, bit4 PRBS. CRC 실패 프레임도 bit2 = 0으로 보고된다 |

- 이벤트 목록: 노드의 `code`가 바뀔 때마다 시간·노드·코드·문구를 남긴다.
- 뒷차 브레이크 상태(REAR_STATE)는 한 줄로 각도·출처(앞차 브레이크/앞차 정지)·해제 중·뒷차 속도·간격(0..1100, 최대 88 km/h)를 보여준다. 각도 = 앞차 브레이크 % × 90°, 앞차가 다시 속도를 낼 때까지 각도를 유지한다(페달을 줄여도 안 내려감, 링크가 1.5초 끊기면 0°).

### 속도 프레임 payload (16 B)

TX_REFERENCE source 1의 data[16]와 RX_CANDIDATE source 2의 payload(data[19..34])는 같은 레이아웃이다(little-endian). #1 앞차는 기본 100 % = 80 km/h로 주행하고, 슬라이더는 앞차 브레이크 페달이다. km/h = % × 0.8.

| offset | 필드 |
|---|---|
| 0 | 슬라이더 ADC u16 (브레이크 페달 원시값; STOP이면 0) |
| 2 | 속도 % u16 (0..100 정수) |
| 4 | 브레이크 x10 u16 (0..1000 = 0.1 %; STOP이면 1000) — bit15가 켜졌을 때만 유효 |
| 6 | 속도 x10 u16 (0..1000 = 0.1 %) — bit15가 켜졌을 때만 유효 |
| 8 | flags u16: bit13 속도 프레임, bit14 앞차 STOP(+ 코드 5가 bit8..10), **bit15 = 브레이크/속도 x10 필드 있음** |
| 10 | seq u16 |
| 12 | ms u32 |

앞차 속도는 슬라이더 ADC로 계산하지 말고 속도 x10(/10 % × 0.8 km/h)을 쓴다. bit15가 없는 옛 펌웨어면 속도 %를 쓰고 브레이크 값은 없다. 프레임은 속도 %·페달 %·STOP이 바뀔 때, 300 ms 반복, 1초 keep-alive로 나가며 제동·가속 중에는 연속(Low에서 초당 약 3.5개)이다. `web/link-monitor.js`의 `parseSpeedPayload(bytes)`가 `{ sliderAdc, speedPct, brakeX10, speedX10, frontStop, hasBrake }`를 돌려주고(bit15 없으면 `brakeX10 = null`, `speedX10 = speedPct * 10`), `tx`/`rx` 항목의 `speed` 속성에도 들어 있다. REAR_STATE source는 `'brake'`(3), `'stop'`(4), `'selftest'`(5)로 매핑된다.

웹에서는 `web/link-monitor.js`를 사이트의 `prj2.js` 옆에서 import한다. 사이트의 `createUnoReader`가 `decodeFrame`에 성공한 뒤 (기존처럼 `raw[3] & 4` invalid 플래그 프레임을 먼저 버리고) `parseLinkFrame(raw[1], raw[2], payload)`를 호출해 결과를 `createLinkLog().push(entry, performance.now())`에 넣는다. `payload`는 헤더 20 byte와 끝 CRC16 2 byte를 뺀 `DataView`다. 화면은 `log.streams['1tx'|'2rx']`(최신 먼저), `log.status[2]`(최근 RX_STATUS), `log.events`, `log.rearState`(최근 REAR_STATE)를 그리면 된다. 자세한 호출 예는 파일 맨 위 주석에 있다.

## 5. 관련 파일

- 기준 구현: `pc/protocol.py`(프레임), `pc/controller.py`(명령 재시도·ACK 판정), `pc/core.py`(METRICS 계산).
- 펌웨어: `firmware/stm32/main.c`의 `receive_command`, `command_poll`, `send_metrics`. Uno 검증은 `firmware/uno/main.c`(source 0, type 0x40, length 10만 통과).
- 전체 규격: [RUNTIME_CONTRACT.md](RUNTIME_CONTRACT.md).
