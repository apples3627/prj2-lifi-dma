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
| #1 | Joystick VRx | PA0 / CN7-28 / A0 |
| #1 | Joystick VRy | PA1 / CN7-30 / A1 |
| #1 | Analog temp AO | PC0 / CN7-38 / A5 기본 경로 |
| #1 | Joystick SW | PC1 / CN7-36 / A4 기본 경로 |
| #1 | Encoder A/CLK | PB0 / CN7-34 |
| #1 | Encoder B/DT | PB1 / CN10-24 |
| #1 | Encoder SW | PB10 / CN10-25 |
| #1 | 레이저 driver(2N7000) gate 입력 — 아래 6절 | PA6 / CN10-13 / D12 |
| #1 | 상태 RGB R/G/B | PB8 / CN10-3, PB9 / CN10-5, PB7 / CN7-21; 각 전류제한저항 |
| #2 | BPW34 수광부 출력(MCP6022 OUT B) — 아래 6절 | PA0 / CN7-28 / A0 |
| #2 | 진단 출력→입력 점퍼 | PA6 / CN10-13 → PB7 / CN7-21 |
| #3 | Photoresistor AO 또는3.3V 분압 중점 | PA0 / CN7-28 / A0 |
| #3 | 모드 전환 | 보드 B1 USER 버튼 / PC13 |

온도 센서는 회로/저항값이 확인될 때까지 ADC raw값으로 표시한다. 광 링크는 **레이저 → BPW34 포토다이오드 + MCP6022 TIA**를 기본 구성으로 한다. 이전 Flame(KY-026) 모듈은 LM393 보드의 느린 응답과 주변광 포화 때문에 더 이상 사용하지 않는다.

## 6. 광 링크 회로: 레이저 송신 + BPW34 수신

### 6.1 #1 레이저 구동부 (2N7000 low-side switch)

```
 5V ───────────── 레이저 모듈 (+)
                  레이저 모듈 (−) ─── 2N7000 Drain
 PA6/D12 ── 100Ω ─┬─ 2N7000 Gate
                  └─ 100kΩ ─ GND        2N7000 Source ─ GND
```

- PA6 HIGH = 레이저 ON. firmware의 Manchester chip 극성과 같다. 100kΩ 풀다운으로 리셋·업로드 중에는 OFF다.
- 2N7000 TO-92 핀: 평평한 면을 보고 다리를 아래로 두면 왼쪽부터 **S, G, D**. 부품 데이터시트로 다시 확인한다.
- 레이저 모듈은 전류 제한 저항이 내장된 5V 모듈(예: 650nm 5mW)을 쓴다. 맨 레이저 다이오드는 정격 전류에 맞는 직렬 저항을 반드시 둔다. KY-008은 `S`를 5V에, `−`를 Drain에 연결한다.
- 2N7000의 Vgs(th)는 최대 3V라 3.3V gate 구동은 여유가 작다. ON 상태에서 Drain–Source 전압이 0.3V 이하인지 측정한다. 더 크면 레이저 전류가 부족하므로 logic-level MOSFET로 바꾼다.
- 2~8 kchip/s에서 2N7000의 스위칭 시간(수십 ns)은 영향이 없다. 레이저 모듈 전원은 Nucleo 5V 핀에서 가져오고 GND를 공통으로 한다.

### 6.2 #2 BPW34 수광부 (MCP6022 2단)

```
 3V3 ─ 100kΩ ─┬─ VREF (≈0.30V) ─ 1µF ─ GND
              └─ 10kΩ ─ GND

 U1A (TIA)                            U1B (×2 증폭, VREF 기준)
 BPW34 Cathode ─┬─ U1A −IN (2)        U1A OUT (1) ─ U1B +IN (5)
 BPW34 Anode ─ GND                     VREF ─ 10kΩ ─┬─ U1B −IN (6)
 VREF ─ U1A +IN (3)                                  ├─ 10kΩ ∥ 1nF ─ U1B OUT (7)
 U1A −IN (2) ─ 4.7kΩ ∥ 1nF ─ U1A OUT (1)
                                       U1B OUT (7) ─ 100Ω ─┬─ PA0 / A0
 MCP6022 VDD (8) = 3V3, VSS (4) = GND,                     └─ 10nF ─ GND
 핀 8 옆에 100nF + 1µF 디커플링
```

- 출력: `V(PA0) = VREF + 2 × Iph × 4.7kΩ`. 어두울 때 약0.3V(ADC ≈ 370), 빛이 들어오면 위로 올라간다. VREF를0V보다 약간 높게 둬 rail-to-rail 출력의 바닥 부근 비선형 영역을 피한다.
- BPW34는 VREF만큼(≈0.3V) 역바이어스된 광전류 모드다. **Cathode(패키지 표시 쪽) → U1A −IN, Anode → GND** 방향을 지킨다. 반대로 꽂으면 출력이 VREF에 붙어 움직이지 않는다.
- 대역: TIA 4.7kΩ∥1nF ≈ 34kHz, 2단 10kΩ∥1nF ≈ 16kHz. 8 kchip/s(High)를 통과시키고 64 kS/s ADC의 aliasing을 줄인다. 100Ω+10nF는 ADC 샘플링 커패시터용 저장 커패시터다.
- 레이저 ON 레벨이 1.5~2.8V(ADC 1900~3500)가 되도록 조정한다.
  - 4095 부근에서 포화: 4.7kΩ → 1kΩ, 또는 U1B의 10kΩ 피드백을 0Ω로 바꿔 ×1로 만든다. 레이저를 수광 면 중앙에서 약간 비껴 맞춰도 된다.
  - ON/OFF 차이가 100 count 미만: 4.7kΩ → 22kΩ(Cf 220pF) 또는 47kΩ(Cf 100pF). Rf×Cf가 약 5µs 이하가 되게 유지한다.
- 주변광: BPW34는 넓은 파장에 반응하므로 수광부에 짧은 검은 튜브/후드를 씌운다. 남는 DC와 형광등·LED 조명의 100/120Hz 깜박임은 firmware slicer가 제거한다(STM32_IMPLEMENTATION 참조).
- MCP6022는 3.3V 단일 전원에서 rail-to-rail 입출력이므로 출력이 PA0의 0~3.3V 범위를 넘지 않는다. 5V로 구동하지 않는다.

## 7. 최초 전원 인가 순서

1. 광원 전원을 분리한 상태에서 보드4개의 firmware를 각각 올린다.
2. 전원을 끄고 위 UART/SPI/센서 배선을 확인한다. 특히5V→3.3V 변환과 GND를 확인한다.
3. #3↔Uno만 먼저 연결해 PC에 gateway/analyzer 상태가 도착하는지 확인한다.
4. #1/#2를 연결해 네 source의 HELLO가 나타나는지 확인한다.
5. BPW34 출력(PA0)의 dark ≈0.3V, 레이저 ON 레벨과 포화 여부를 확인한 후 2N7000 driver를 PA6에 연결한다.
6. Low 속도에서 payload/CRC/BER를 확인하고 Mid/High로 올린다. auto compare는 이 기본 확인 후 실행한다.

상세 부품·DMA 배정과 공식 문서 링크는 `STEP1_HARDWARE_PROTOCOL.md`를 참고한다. 프로그램 명령은 `BUILD_RUN.md`, 각 구현의 제한은 STM32/Uno/PC 문서에 적는다.
