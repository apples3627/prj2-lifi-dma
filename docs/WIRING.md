# 실제 배선 순서 — NUCLEO-F103RB ×3 + Uno

각 Nucleo에 **1 TX / 2 RX / 3 ANALYZER** 라벨을 붙인다. 보드 USB/ST-LINK serial도 함께 기록한다. 이 프로젝트에서 Uno의 D0/D1은 USB-PC 전용이며 보드 간 연결에 쓰지 않는다.

## 1. 전원과 전압

- USB로 각 보드에 전원을 공급한다. 보드끼리 GND는 연결하고 USB의5V 전원선끼리는 묶지 않는다.
- STM32의 ADC 입력은0~3.3V 범위로 제한한다. 센서를3.3V로 구동할 수 있으면3.3V를 사용한다.5V 센서의 AO를 그대로 연결하지 않는다.
- Uno→STM32의 MISO·READY에는5V→3.3V 변환을 넣는다. STM32→Uno SCK·MOSI·CS에는 방향 고정3.3V→5V 버퍼를 권장한다. 신호 방향을 뒤집지 않는다.
- 레이저를 MCU 핀 전원으로 구동하지 않는다. 5V 레이저 모듈을 2N7000 low-side switch로 켜고 끄며 gate를 PA6으로 제어한다. 기본 상태가 OFF가 되도록 gate pull-down을 둔다(6.1절).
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

## 5. 센서

| 보드 | 센서 신호 | MCU / 헤더 |
|---|---|---|
| #1 | Slide pot ELB030638 wiper(OTA/출력) | PA0 / CN7-28 / A0 |
| #1 | Slide pot VCC → 5V(Nucleo 5V 핀), GND → GND | 5V / GND |
| #1 | Analog temp AO | PC0 / CN7-38 / A5 기본 경로 |
| #1 | Encoder A/CLK | PB0 / CN7-34 |
| #1 | Encoder B/DT | PB1 / CN10-24 |
| #1 | Encoder SW | PB10 / CN10-25 |
| #1 | 레이저 driver(2N7000) gate 입력 — 아래 6절 | PA6 / CN10-13 / D12 |
| #1 | 상태 RGB R/G/B | PB8 / CN10-3, PB9 / CN10-5, PB7 / CN7-21; 각 전류제한저항 |
| #1 | 역방향 수신 BPW34 TIA 출력(두 번째 MCP6022 U1A OUT) — 6.3절, 속도 빌드 | PA4 / CN7-32 / A2 |
| #2 | BPW34 수광부 출력(MCP6022 1번 핀, U1A OUT) — 아래 6절 | PA0 / CN7-28 / A0 |
| #2 | 역방향 레이저(KY-008) 2N7000 gate 입력 — 6.3절 | PA8 / D7 |
| #2 | 진단 출력→입력 점퍼 | PA6 / CN10-13 → PB7 / CN7-21 |
| #3 | Photoresistor AO 또는3.3V 분압 중점 | PA0 / CN7-28 / A0 |
| #3 | 모드 전환 | 보드 B1 USER 버튼 / PC13 |

슬라이드 가변저항(ELB030638)은 5V(Nucleo 5V 핀)로 구동하며 출력은 0~5V다. 출력을 PA0에 직접 연결하면 안 된다(ADC 입력은 0~3.3V). 분압기를 거친다. "Little Highway" 웹 시뮬레이터의 배선과 같다.

```
 Slide pot VCC ─── 5V (Nucleo 5V 핀)
 Slide pot GND ─── GND (STM32와 공통)
 Slide pot 출력 ── 10kΩ ──┬── PA0 / A0 (CN7-28)
                          └── 15kΩ ── GND
```

출력이 5V일 때 PA0은 약 3.0V(ADC ≈3720)가 된다. 출력이 두 개인 모듈이면 하나만 사용한다. PA1(A1)과 PC1(A4)은 비워 둔다. 펌웨어는 ADC 60~3700을 속도 0~100%로 매핑한다(양 끝 불감대).

온도 센서는 회로/저항값이 확인될 때까지 ADC raw값으로 표시한다. 광 링크는 **레이저 → BPW34 포토다이오드 + MCP6022 TIA**를 기본 구성으로 한다. 이전 Flame(KY-026) 모듈은 LM393 보드의 느린 응답과 주변광 포화 때문에 더 이상 사용하지 않는다.

## 6. 광 링크 회로: 레이저 송신 + BPW34 수신

### 6.1 #1 레이저 구동부 (2N7000 low-side switch)

```
 5V ───────────── 레이저 모듈 (+)
                  레이저 모듈 (−) ─── 2N7000 Drain
 PA6/D12 ── 100Ω ─┬─ 2N7000 Gate
                  └─ 100kΩ ─ GND        2N7000 Source ─ GND
```

- PA6 HIGH = 레이저 ON. firmware의 NRZ bit 극성(1 = ON)과 같다. 100kΩ 풀다운으로 리셋·업로드 중에는 OFF다.
- 2N7000 TO-92 핀: 평평한 면을 보고 다리를 아래로 두면 왼쪽부터 **S, G, D**. 부품 데이터시트로 다시 확인한다.
- 레이저 모듈은 전류 제한 저항이 내장된 5V 모듈(예: 650nm 5mW)을 쓴다. 맨 레이저 다이오드는 정격 전류에 맞는 직렬 저항을 반드시 둔다. KY-008은 `S`를 5V에, `−`를 Drain에 연결한다.
- 2N7000의 Vgs(th)는 최대 3V라 3.3V gate 구동은 여유가 작다. ON 상태에서 Drain–Source 전압이 0.3V 이하인지 측정한다. 더 크면 레이저 전류가 부족하므로 logic-level MOSFET로 바꾼다.
- 변조: 레이저는 ON/OFF 두 레벨만 쓰는 OOK다. TIM3 PWM은 타이머로만 쓰며 chip마다 duty는 100% 또는 0%다. NRZ 부호로 bit 1 = ON, bit 0 = OFF(bit당 1 chip)이다. Low/Mid/High = 1/2/4 kbit/s(= 1/2/4 kchip/s). 프레임 1개 = 35 byte = 280 bit chip + 어두운 8 chip = 288 chip(약 288/144/72 ms). payload 본문은 PN9 whitening으로 긴 0/1 연속을 막는다.
- 1~4 kchip/s에서 2N7000의 스위칭 시간(수십 ns)은 영향이 없다. 레이저 모듈 전원은 Nucleo 5V 핀에서 가져오고 GND를 공통으로 한다.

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

### 6.3 역방향 링크 (뒷차 → 앞차)

광 링크는 양방향이다. #1 = 앞차, #2 = 뒷차다. 기존 정방향(#1 D12/PA6 레이저 → #2 A0/PA0 BPW34 TIA) 배선은 그대로 두고 아래 두 부분을 추가한다.

```
 #2 (뒷차) 송신                              #1 (앞차) 수신
 5V ──── KY-008 S(+)                         BPW34 Cathode ─┬─ U1A −IN (2)
         KY-008 (−) ── 2N7000 Drain                         └─ Rf 4.7kΩ ∥ Cf 1nF ─┬─ U1A OUT (1) ─ PA4 / A2 (CN7-32)
 D7/PA8 ─ 100Ω ─┬─ 2N7000 Gate               BPW34 Anode ─ GND, U1A +IN (3) ─ GND
                └─ 100kΩ ─ GND               U1B 미사용(6.2와 동일하게 처리), VDD 3V3 + 디커플링
                2N7000 Source ─ GND
```

- #2 레이저 구동부는 6.1과 같은 부품·값이다(PA8 → 100Ω → gate, gate → 100kΩ → GND, source GND, drain → 레이저 −, 레이저 + → 5V). KY-008은 `S`를 5V에, `−`를 drain에 연결한다. KY-008을 GPIO에서 직접 구동하는 것은 권장하지 않는다(약 20~30 mA).
- #1 수광부는 6.2와 같은 회로(단일단 MCP6022 U1A, Rf 4.7kΩ ∥ Cf 1nF, +IN GND, cathode → −IN, anode GND, U1B 정리)다. 앞차에 MCP6022를 하나 더 둔다(첫 번째는 뒷차에 있다).
- 새 부품이 D12/A0이 아닌 D7/A2를 쓰는 이유: D12는 #1의 레이저 출력, A0는 #2의 수신 입력이라 이미 정방향 링크가 쓰는 핀이다.
- **주의: #2에서는 D12(PA6)가 레이저 출력이 아니다.** #2의 D12는 64 kHz, 듀티 약 3 %의 진단 펄스(TIM3_CH1, ADC 트리거, PA6→PB7 지터 점퍼용)를 출력한다. 레이저를 #2 D12에 연결하면 데이터 없이 항상 희미하게 빛나고, 그래서 뒷차 레이저가 약해 보이고 #1이 아무것도 받지 못한다. 반드시 **D7(PA8)** 로 옮긴다.
- 밝기: 펌웨어는 비트마다 100 % ON으로 구동한다. 최대 밝기를 얻으려면 위 그림처럼 KY-008을 5V로 전원 공급하고 2N7000으로 스위칭한다(D7 → 100Ω → gate, 100kΩ gate→GND, source GND, drain → KY-008 −, KY-008 S → 5V). KY-008 S를 STM32 핀(3.3V, 최대 약 20 mA)에서 직접 구동하면 어둡고 핀에 부담이 간다. 2N7000을 쓸 때 ON 상태에서 Vds < 0.3 V인지 확인하고, 더 높으면 로직 레벨 MOSFET을 쓴다.
- 역방향 프레임은 **ACK**다. #2는 CRC·헤더가 맞는 정방향 프레임을 받을 때마다 그 payload 16 byte를 그대로 되돌려 보내고, 패킷 헤더 seq는 정방향 프레임의 광 seq를 쓴다. 정방향 프레임이 없으면 ACK도 없다(keep-alive 없음). flags 비트 4(0x10)는 #2 파란 B1 버튼으로 토글되는 뒷차 정지 요청이다.
- #1 수신부는 속도 빌드(`TX_ON_INPUT=speed`)에만 있다. 이 빌드에서 #1은 PA4(수신기, ADC1)와 PA0(슬라이더, ADC2)을 64 kS/s로 동시 샘플링하며, PA1과 PC0(온도)은 샘플링하지 않는다(0으로 전송).
- 정방향과 같은 전송 속도(Low/Mid/High)와 35 byte NRZ 패킷(정방향과 같은 부호·타이밍)을 쓴다. 헤더 flags 비트 3(0x08)이 역방향 프레임 표시이며, 수신기는 자기 방향 프레임을 버린다.

## 7. 최초 전원 인가 순서

1. 광원 전원을 분리한 상태에서 보드4개의 firmware를 각각 올린다.
2. 전원을 끄고 위 UART/SPI/센서 배선을 확인한다. 특히5V→3.3V 변환과 GND를 확인한다.
3. #3↔Uno만 먼저 연결해 PC에 gateway/analyzer 상태가 도착하는지 확인한다.
4. #1/#2를 연결해 네 source의 HELLO가 나타나는지 확인한다.
5. BPW34 출력(PA0)의 dark ≈0V, 레이저 ON 레벨과 포화 여부를 확인한 후 2N7000 driver를 PA6에 연결한다.
6. Low 속도에서 payload/CRC/BER를 확인하고 Mid/High로 올린다. auto compare는 이 기본 확인 후 실행한다.

상세 부품·DMA 배정과 공식 문서 링크는 `STEP1_HARDWARE_PROTOCOL.md`를 참고한다. 프로그램 명령은 `BUILD_RUN.md`, 각 구현의 제한은 STM32/Uno/PC 문서에 적는다.
