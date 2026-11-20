# 실제 배선 순서 — NUCLEO-F103RB ×3 + Uno

각 Nucleo에 **1 TX / 2 RX / 3 ANALYZER** 라벨을 붙인다. 보드 USB/ST-LINK serial도 함께 기록한다. 이 프로젝트에서 Uno의 D0/D1은 USB-PC 전용이며 보드 간 연결에 쓰지 않는다.

## 1. 전원과 전압

- USB로 각 보드에 전원을 공급한다. 보드끼리 GND는 연결하고 USB의5V 전원선끼리는 묶지 않는다.
- STM32의 ADC 입력은0~3.3V 범위로 제한한다. 센서를3.3V로 구동할 수 있으면3.3V를 사용한다.5V 센서의 AO를 그대로 연결하지 않는다.
- Uno→STM32의 MISO·READY에는5V→3.3V 변환을 넣는다. STM32→Uno SCK·MOSI·CS에는 방향 고정3.3V→5V 버퍼를 권장한다. 신호 방향을 뒤집지 않는다.
- 레이저 모듈은 GPIO에 직결한다(#1 D12/PA6 하나뿐, 광 링크는 #1 → #2 단방향). STM32 핀 전류 한계(약 20 mA) 때문에 빔이 약하므로 수광부에 똑바로 겨누고 거리를 짧게 둔다(6.1절).
- SCK/광신호 배선은 짧게 유지한다. 레이저는 고정된 수광부에 맞추고 끝에 빔 종단을 둔다.

## 2. Nucleo 설정

기본 pin remap을 사용한다. USART1=PA9/PA10, USART3=PB10/PB11, SPI1=PA5/PA6/PA7, TIM3_CH1=PA6. **D12와 PA6이 같은 핀**이라는 점에 주의한다.

| 보드 | 설정 |
|---|---|
| #1/#2/#3 | HSE bypass: ST-LINK의8MHz MCO가 OSC_IN에 공급되는 기본 Nucleo 연결 유지. ST-LINK 부분을 떼어낸 보드는 외부8MHz clock 또는 별도 firmware 설정 필요 |
| #3 | #1 링크는 USART3 PB10/PB11을 사용한다. ST-LINK VCP의 PA2/PA3와 분리되며 이 링크를 위해 솔더 브리지를 변경할 필요가 없다. |
| #3 | SPI SCK PA5의 LD2 부하가 문제면 SB21을 열어 분리. 기본 bring-up에서는 실제 SCK 파형으로 확인 |
| 모두 | SWD PA13/PA14 유지; 디버그 배선을 센서에 사용하지 않음 |

MB1136 C-03 회로도에서 `SB63`은 대상 MCU의 PA2(TX)를 D1과 CN10-35가 공유하는 헤더 쪽에 연결한다. `SB62`는 PA3(RX)를 D0과 CN10-37이 공유하는 헤더 쪽에 연결한다. `SB13`은 PA2→ST-LINK RX, `SB14`는 ST-LINK TX→PA3 경로다. 따라서 CN10으로 옮겨 꽂아도 SB62/SB63을 우회하지 않는다. 이 PA2/PA3 경로 설명은 구버전 배선과 ST-LINK VCP 진단에 해당한다. 브리지 연속성은 모든 전원과 외부 점퍼를 분리한 상태에서 측정한다. [ST MB1136 C-03 회로도](https://www.st.com/resource/en/schematic_pack/mb1136-default-c03_schematic.pdf)

## 3. UART 배선 (3.3V 보드끼리)

| 출발 | 도착 |
|---|---|
| #1 PA9 (CN10-21 / D8) TX | #3 PB11 (CN10-18) RX |
| #3 PB10 (CN10-25 / D6) TX | #1 PA10 (CN10-33 / D2) RX |
| #2 PA9 (CN10-21 / D8) TX | #3 PA10 (CN10-33 / D2) RX |
| #3 PA9 (CN10-21 / D8) TX | #2 PA10 (CN10-33 / D2) RX |

TX끼리 연결하지 않는다. #1과 #2가 같은 이름의 MCU 핀을 쓰는 것은 서로 다른 보드이므로 정상이다.

## 4. #3 ↔ Uno

| #3 Nucleo | 방향 | Uno | 신호 |
|---|---|---|---|
| PA5, CN10-11 / D13 | → | D13 / PB5 | SCK |
| PA7, CN10-15 / D11 | → | D11 / PB3 | MOSI |
| PA6, CN10-13 / D12 | ← | D12 / PB4 | MISO |
| PB6, CN10-17 / D10 | → | D10 / PB2 | GPIO CS / slave SS |
| PB0, CN7-34 / A3 | ← | D2 / PD2 | READY |
| GND | ↔ | GND | 공통 접지 |

Nucleo PB6은 GPIO CS이며 SPI hardware NSS PA4와 다르다. Uno D10은 반드시 SS 입력으로 사용한다.

## 5. 핀 맵 (센서·광원·버튼)

#1 앞차:

| 부품 | 핀 |
|---|---|
| KY-008 레이저 S (− → GND) | D12 / PA6 (CN10-13) |
| 슬라이드 가변저항 출력 (10kΩ → A0, A0–15kΩ–GND, VCC 5V) | A0 / PA0 (CN7-28) |
| UART TX → #3 | D8 / PA9 (CN10-21) → #3 CN10-18 (PB11) |
| UART RX ← #3 | D2 / PA10 (CN10-33) ← #3 D6 (PB10) |
| 정지 버튼 | 보드 B1 (PC13) |
| (선택) 상태 RGB R/G/B | PB8 / PB9 / PB7, 각 저항; PB8 = DMA 모드 표시 |

#2 뒷차:

| 부품 | 핀 |
|---|---|
| BPW34 + MCP6022 TIA 출력 (정방향 수신) | A0 / PA0 (CN7-28) |
| 브레이크 모듈 STP / DIR / EN (COM은 +5 V) | D7 / PA8, D6 / PB10, D5 / PB4 (모두 5 V 허용, 6.4절) |
| UART TX → #3 | D8 / PA9 → #3 D2 (PA10) |
| UART RX ← #3 | D2 / PA10 ← #3 D8 (PA9) |
| (선택) 지터 진단 점퍼 | D12 / PA6 → PB7 (CN7-21) — D12는 64 kHz 진단 펄스, 레이저·부하 연결 금지 |

#3:

| 부품 | 핀 |
|---|---|
| Photoresistor AO 또는 3.3V 분압 중점 | PA0 / CN7-28 / A0 |
| 모드 전환 | 보드 B1 USER 버튼 / PC13 |

슬라이드 가변저항(ELB030638)은 #1 앞차의 **브레이크 페달**이다(0~100 %, 속도 입력이 아니다). 5V(Nucleo 5V 핀)로 구동하며 출력은 0~5V다. 출력을 PA0에 직접 연결하면 안 된다(ADC 입력은 0~3.3V). 분압기를 거친다. "Little Highway" 웹 시뮬레이터의 배선과 같다.

```
 Slide pot VCC ─── 5V (Nucleo 5V 핀)
 Slide pot GND ─── GND (STM32와 공통)
 Slide pot 출력 ── 10kΩ ──┬── PA0 / A0 (CN7-28)
                          └── 15kΩ ── GND
```

출력이 5V일 때 PA0은 약 3.0V(ADC ≈3720)가 된다. 출력이 두 개인 모듈이면 하나만 사용한다. 펌웨어는 ADC 60~3700을 브레이크 페달 0~100%로 매핑한다(양 끝 불감대). #1의 A1/PA1, A2/PA4, A4/PC1, A5/PC0, PB0/PB1, PB10은 비어 있다(#3의 PB10은 #1로 가는 UART TX이므로 그대로 둔다). 광 링크는 **레이저 → BPW34 포토다이오드 + MCP6022 TIA**를 기본 구성으로 한다. 이전 Flame(KY-026) 모듈은 LM393 보드의 느린 응답과 주변광 포화 때문에 더 이상 사용하지 않는다.

## 6. 광 링크 회로: 레이저 송신 + BPW34 수신

### 6.1 #1 레이저 연결 (GPIO 직결)

```
 PA6/D12 ─── 레이저 모듈 신호 (KY-008 S 또는 모듈 +)
 GND     ─── 레이저 모듈 (−)
```

- PA6 HIGH = 레이저 ON. firmware의 NRZ bit 극성(1 = ON)과 같다.
- 레이저 모듈은 전류 제한 저항이 내장된 모듈(예: KY-008 650nm)을 쓴다. 맨 레이저 다이오드는 정격 전류에 맞는 직렬 저항을 반드시 둔다.
- STM32 핀이 레이저 전류를 제한한다(핀당 약 20 mA). 그래서 5V 전원으로 구동할 때보다 빔이 약하다. 레이저를 BPW34에 똑바로 겨누고 거리를 짧게 유지한다.
- 변조: 레이저는 ON/OFF 두 레벨만 쓰는 OOK다. TIM3 PWM은 타이머로만 쓰며 chip마다 duty는 100% 또는 0%다. NRZ 부호로 bit 1 = ON, bit 0 = OFF(bit당 1 chip)이다. Low/Mid/High = 1/2/4 kbit/s(= 1/2/4 kchip/s). 프레임 1개 = 35 byte = 280 bit chip + 어두운 8 chip = 288 chip(약 288/144/72 ms). payload 본문은 PN9 whitening으로 긴 0/1 연속을 막는다.
- 레이저 GND는 Nucleo GND에 공통으로 연결한다.

### 6.2 #2 BPW34 수광부 (MCP6022 TIA)

```
 BPW34 Cathode ─┬─ U1A −IN (2)
                └─ Rf 4.7kΩ ∥ Cf 1nF ─┬─ U1A OUT (1) ─ PA0 / A0 (CN7-28)
 BPW34 Anode ─ GND
 U1A +IN (3) ─ GND

 미사용 U1B: +IN (5) ─ GND, −IN (6) ─ OUT (7) 서로 연결(follower)
 MCP6022 VDD (8) = 3V3, VSS (4) = GND,
 핀 8–4 사이에 100nF + 1µF 디커플링(칩 가까이)
```

| MCP6022 핀 | 이름 | 연결 |
|------------|------|------|
| 1 | U1A OUT | Rf∥Cf 한쪽 + PA0(A0, CN7-28) |
| 2 | U1A −IN | Rf∥Cf 다른 쪽 + BPW34 cathode |
| 3 | U1A +IN | GND |
| 4 | VSS | GND |
| 5 | U1B +IN | GND |
| 6 | U1B −IN | 7번 핀과 연결 |
| 7 | U1B OUT | 6번 핀과 연결(미사용 연산증폭기를 GND 기준 follower로 처리) |
| 8 | VDD | 3.3V(Nucleo 3V3) |
| - | BPW34 anode | GND |

- 출력: `V(PA0) = Iph × Rf`. 어두울 때 약 0V(ADC ≈ 0~30), 빛이 들어오면 위로 올라간다. BPW34는 바이어스가 0인 광기전(photovoltaic) 모드로 동작하며, 정전용량은 약 70pF이라 1~4 kchip/s에는 충분하다.
- 방향: **Cathode(점이 있는 쪽, 짧은 다리) → 2번 핀(−IN), Anode → GND**다. 꽂기 전에 데이터시트나 멀티미터 다이오드 테스트로 확인한다. 기능 시험은 빛을 비췄을 때 PA0 전압이 올라가야 하며, 빛을 비춰도 PA0가 0V 부근에 붙어 있으면 다이오드가 반대이므로 뒤집는다.
- Rf 시작값은 4.7kΩ이다. 레이저 ON 레벨이 1.5~2.8V(ADC 1900~3500)가 되도록 조정한다.
  - 4095 부근에서 포화: 4.7kΩ → 1kΩ으로 낮춘다. 레이저를 수광 면 중앙에서 약간 비껴 맞춰도 된다.
  - ON/OFF 차이가 100 count 미만: 4.7kΩ → 22kΩ(Cf 220pF) 또는 47kΩ(Cf 100pF).
- Cf = 1nF을 Rf와 병렬로(1–2번 핀 사이) 넣는 것을 강하게 권장한다. 없으면 입력의 포토다이오드(약 70pF)와 MCP6022(GBW 10MHz) 때문에 TIA의 위상 여유가 작아 ringing이나 발진이 생길 수 있다. 안정성 최소값은 약 22pF이고, 1nF이면 4.7kΩ에서 약 34kHz 대역이 되어 64 kS/s ADC의 anti-aliasing도 겸한다. Rf를 바꿀 때는 Rf×Cf가 약 5µs 이하가 되게 유지한다(22kΩ→220pF, 47kΩ→100pF).
- 어두울 때 레벨이 0V 레일에 붙으므로 #3의 OOK SNR 추정은 4 count 미만 표본을 clipping으로 보아 SNR이 N/A로 나올 때가 많다. BER/CRC/복조에는 영향이 없다(firmware slicer는 whitening된 16 bit 평균을 임계값으로 쓰므로 offset이 필요 없다). SNR이 필요하면 +IN(3번 핀)에 offset을 준다. 예: 3.3V에서 100kΩ/10kΩ 분압으로 약 0.3V를 만들고 1µF를 붙인다.
- 주변광: BPW34는 넓은 파장에 반응하므로 수광부에 짧은 검은 튜브/후드를 씌운다. 남는 DC와 형광등·LED 조명의 100/120Hz 깜박임은 firmware slicer가 제거한다(STM32_IMPLEMENTATION 참조).
- MCP6022는 3.3V 단일 전원에서 rail-to-rail 입출력이므로 출력이 PA0의 0~3.3V 범위를 넘지 않는다. 5V로 구동하지 않는다.

### 6.3 역방향 링크

양방향 광 링크는 제거되었다. 광 링크는 #1(앞차) → #2(뒷차) 단방향 하나뿐이며 #1의 A2 수광부와 #2의 D7 레이저는 없다.

### 6.4 뒷차 브레이크 스텝모터 (#2)

**뒷차 모델:** 뒷차(#2)는 뒤따르는 차를 시뮬레이션한다(자기 속도와 앞차와의 간격). 앞차 제동 x(m/s²) = 앞차 페달 % × `FRONT_DECEL`(50 %/s of 80 km/h, 전체 페달 11.1 m/s²)이며 광 속도 프레임의 페달 필드로 안다. **뒷차 제동 = x · (1 − e^(−k/d))**(d = 간격 m, k = `REAR_K_M` 100 m): 가까우면 x에 가깝고 멀면 약하며 x를 넘지 않는다(연쇄 급정거 없음). 완만한 간격 제어기(제동 2 m/s² 이하, 앞차 가속의 1.5배 이하)가 간격을 `REAR_GAP_M` 32 m로 유지하며, 따라잡는 동안 뒷차는 순항 속도의 10 %까지(88 km/h) 올라갈 수 있어 REAR_STATE rear_speed_x10은 최대 1100이다. **광 프레임이 1.5초 없으면(빔 차단) 뒷차는 앞차를 전혀 모른다**: 속도를 유지하고 제동하지 않으며 스텝모터는 0°로 가므로 앞차와 충돌한다(웹은 유선 TX_REFERENCE의 실제 앞차 속도로 충돌을 계산한다). 스텝모터 각도 = 뒷차 제동 / 11.1 m/s² × 90°이며 즉시 조여지고 앞차 속도가 오르면 풀린다(기존 규칙), 링크가 fresh가 아니면 0°로 풀린다. 시뮬레이션(앞차 전제동 3초 후 해제): 최소 간격 약 21.8 m, 충돌 없음, 32 m로 복귀. 빔을 1.8초부터 막으면 약 4.4초에 충돌. `REAR_K_M`(100), `REAR_GAP_M`(32)은 main.c의 컴파일 상수이며 Makefile/환경 변수로 전달되지 않는다.

뒷차(#2)에는 스텝모터가 **앞차 브레이크 페달 각도**를 자동으로 표현한다(사람이 조작하지 않는다). 각도 = 광으로 받은 앞차 브레이크 % × 90°(앞차 정지 = 90°, 0~90°). 값이 커지면 즉시 움직이고, 실제 뒤따르는 차처럼 앞차가 다시 속도를 낼 때까지 유지한다(페달을 줄여도 안 내려가고, 수신한 앞차 속도가 오르기 시작하면 현재 페달 값으로 돌아감). 구동 모듈은 **드라이버 내장형 SBD-KH56KM2-901**(모터 KH56KM2-901: 2상 하이브리드, 1.8°/step, 상당 3 A 유니폴라, Nidec 데이터시트)이며 입력은 **COM, DIR, STP, EN**이다. 펌웨어는 위상 패턴이 아니라 STP 펄스(와 DIR 레벨)만 출력한다.

```
 Nucleo #2                    브레이크 모듈 (옵토 입력)            모터
 5V 핀 (또는 모듈 논리 전원) ─ COM
 D7 / PA8  ─────────────────  STP     (TIM1_CH1, open-drain, 0 = 활성)
 D6 / PB10 ─────────────────  DIR     (open-drain, 0 = 활성)
 D5 / PB4  ─────────────────  EN      (open-drain, 기본은 항상 비활성)
                              모터 전원 입력 ─── 외부 전원 (+/−)   (Nucleo 5V와 묶지 않는다)
```

- 기본 배선은 **COM → +5 V**다. STM32 핀은 open-drain이며 입력을 LOW로 당기면 활성(옵토 LED 켜짐)이다. 세 핀 모두 5 V 허용 핀이다.
- 모터 전원은 외부 전원에서 모듈로만 공급한다. COM을 Nucleo 5V에서 가져올 때 모듈 논리 쪽 GND는 필요 없지만, 외부 전원을 Nucleo 5V에 묶으면 안 된다.
- 모듈 매뉴얼에서 COM을 **GND**에 연결하라고 하면(common cathode) `BRAKE_COM_GND=1 sh scripts/flash_stm32.sh 2`로 빌드/업로드한다. 핀이 push-pull, active high(3.3 V)가 되므로 모듈 입력이 3.3 V를 받는지 확인한다.
- STP 생성: STP(D7/PA8)는 **TIM1_CH1**이 출력한다(1 MHz, 펄스는 스텝 주기 끝, COM → +5 V면 AF open-drain active low, `BRAKE_COM_GND=1`이면 AF push-pull active high). 배선은 이전과 같다. DMA ON에서는 하드웨어가 최대 32펄스 burst를, DMA OFF에서는 펄스마다 TIM1 update 인터럽트를 쓴다.
- 타이밍: STP 펄스 `BRAKE_PULSE_US`(기본 50 µs), 방향이 바뀔 때 첫 펄스 20 µs 전에 DIR을 설정한다. 기본은 EN을 활성화하지 않는다(드라이버 상시 활성, holding torque).
- 위치 센서(홈 센서)가 없다. **전원을 켤 때 브레이크가 기계적으로 풀린 위치(0°)여야 한다.**
- 브레이크 행정은 90°이며 `BRAKE_PULSES_90`(기본 50) 펄스다. 50 = full step(1.8°/펄스). 모듈의 마이크로스텝 스위치를 1/2, 1/4, 1/8로 두었다면 100, 200, 400을 쓴다. 해상도는 90° / `BRAKE_PULSES_90`이다.
- 빌드 옵션(환경 변수, 바꾸면 강제로 다시 빌드):

```
sh scripts/flash_stm32.sh 2
BRAKE_PULSES_90=400 sh scripts/flash_stm32.sh 2
BRAKE_DIR_INVERT=1 sh scripts/flash_stm32.sh 2   # 반대로 돌 때
BRAKE_COM_GND=1 sh scripts/flash_stm32.sh 2      # COM을 GND에 연결할 때
BRAKE_FULL_DECEL=50 sh scripts/flash_stm32.sh 2  # (옛 #1 펌웨어 호환용: 속도 하락률 방식의 감도, 기본 100 %/s)
BRAKE_SELFTEST=0 sh scripts/flash_stm32.sh 2     # 자가 점검 끄기(기본 1)
BRAKE_SELFTEST=2 sh scripts/flash_stm32.sh 2     # 모터 시험(0°↔90° 계속 왕복)
BRAKE_PULSE_US=200 sh scripts/flash_stm32.sh 2   # STP 펄스 폭(기본 50 µs)
```

  **현재 권장 업로드**(COM 5 V, DIP M0 OFF M1 OFF M2 ON M4 ON = 1/8 마이크로스텝): `BRAKE_PULSES_90=400 sh scripts/flash_stm32.sh 2`

  **제동 유지**: 앞차 페달이 더 커지면 즉시 따라가고, 페달을 줄여도 각도는 내려가지 않고, 수신한 앞차 속도가 오르기 시작할 때만 현재 페달 값(보통 0°)으로 돌아간다. 예: 페달 60 % 1초부터 → 54°, 4초에 30 %로 줄여도 54°, 4.5초에 놓으면 약 4.9초에 0°. 앞차 STOP이면 STOP이 풀리고 앞차가 속도를 낼 때까지 90°. 광 링크가 1.5초 끊기면 뒷차는 앞차를 모르고 브레이크를 0°로 풀어 충돌한다. 타이머 유지 옵션 `BRAKE_HOLD_MS`는 제거됐다. 옛 #1 펌웨어(bit15 없음)도 같은 규칙이며 각도는 속도 하락률(`BRAKE_FULL_DECEL`)로 정한다.

  **전원 자가 점검**: 전원을 켜고 0.5초 뒤 모터가 0° → 90° → 0°로 한 번 돈다(광 링크 없이 배선·DIP 설정 확인용, REAR_STATE source 5). 끄려면 `BRAKE_SELFTEST=0`. `BRAKE_SELFTEST=2`는 광 링크를 무시하고 0°↔90°를 2초씩 계속 왕복하는 모터 시험 모드다. STP 펄스 폭은 `BRAKE_PULSE_US`(기본 50 µs). 그 뒤로는 앞차 신호를 정상으로 받는 중에 앞차 브레이크가 걸릴 때만 돈다.

  **오실로스코프로 볼 때**(프로브 접지는 Nucleo GND에만 연결):

  | 신호 | 정상 모드 | 시험 모드(`BRAKE_SELFTEST=2` + `BRAKE_PULSE_US=200`) |
  |---|---|---|
  | COM | 약 5 V DC | 약 5 V DC |
  | STP | 평소 3.5~5 V, 음의 펄스가 0.1~0.4 V까지. 폭 50 µs, 주기 1 ms, 브레이크가 움직이는 약 0.4초 동안만 | 200 µs 펄스를 5 ms마다 계속 |
  | DIR | 90° 쪽으로 갈 때 low, 돌아올 때 high. 첫 펄스 20 µs 전에 설정 | 0.25 Hz 사각파(같은 규칙) |
  | EN | 상시 high 3.5~5 V | 상시 high 3.5~5 V |

  STP 펄스의 모양(폭, 주기, 전압)은 타이머 생성으로 바뀌어도 위 표와 같다. DMA 비교(SET_TEST) 중에는 브레이크가 0° ↔ 90°를 계속 왕복하므로 STP 펄스가 약 0.4초 단위로 계속 나온다.

  STP가 평소에도 평평한 약 0 V이거나 노이즈가 많으면 COM의 +5 V가 입력에 닿지 않는 것이다(COM 선을 확인하고, COM을 다른 5 V 전원에서 가져오면 GND를 공유한다).

  `BRAKE_FULL_DECEL`(기본 100 %/s)은 브레이크 값이 없는 옛 #1 펌웨어(flags bit15 없음)와 함께 쓸 때만 의미가 있다(속도 하락률 → 각도, 90°에 해당하는 감속량). 앞차 펌웨어의 `FRONT_DECEL`/`FRONT_ACCEL`은 Makefile 옵션이 아니라 main.c의 펌웨어 상수다. `BRAKE_EN_FREE=1`은 브레이크가 완전히 풀렸을 때 EN을 활성화한다(EN 활성 = 모터 꺼짐인 드라이버에서 축을 자유롭게 함). 기본은 EN을 활성화하지 않는다.

#2에서 사용하는 핀: A0/PA0(BPW34 TIA), D12/PA6(64 kHz 진단 펄스, 부하 연결 금지), PB7(선택 지터 점퍼 입력), D8/PA9 + D2/PA10(#3 UART), D7/PA8(STP), D6/PB10(DIR), D5/PB4(EN), LD2/PA5(= D13, 보드 LED), PA2/PA3(ST-LINK VCP = D1/D0), PA13/PA14(SWD).

#2에서 아직 비어 있는 핀: D3, D4, D9, D10, D11, D14, D15, A1~A5.

## 7. 최초 전원 인가 순서

1. 광원 전원을 분리한 상태에서 보드4개의 firmware를 각각 올린다.
2. 전원을 끄고 위 UART/SPI/센서 배선을 확인한다. 특히5V→3.3V 변환과 GND를 확인한다.
3. #3↔Uno만 먼저 연결해 PC에 gateway/analyzer 상태가 도착하는지 확인한다.
4. #1/#2를 연결해 네 source의 HELLO가 나타나는지 확인한다.
5. BPW34 출력(PA0)의 dark ≈0V, 레이저 ON 레벨과 포화 여부를 확인한 후 레이저 모듈을 PA6에 연결한다.
6. 기본 속도는 High(4 kbit/s)다. payload/CRC/BER는 레이저를 정렬(contrast 1000 이상)한 뒤 확인하고, 약하면 `DEFAULT_RATE=0`(Low)로 올려 확인한다. auto compare는 이 기본 확인 후 실행한다.

상세 부품·DMA 배정과 공식 문서 링크는 `STEP1_HARDWARE_PROTOCOL.md`를 참고한다. 프로그램 명령은 `BUILD_RUN.md`, 각 구현의 제한은 STM32/Uno/PC 문서에 적는다.
