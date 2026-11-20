# Step 1. 하드웨어 핀맵과 통신 규격

> 이 문서는 Step1·2 설계/계측 설명이다. 전체 실행 구현에서 변경된 SPI byte pacing·LDR trigger·계측 주기·STOP/epoch 규칙은 `RUNTIME_CONTRACT.md` 및 `STM32_IMPLEMENTATION.md`가 우선한다.
> **현재 구현에서 제거:** 조이스틱, 아날로그 온도 센서, 로터리 엔코더는 제거되었다. #1 입력은 슬라이드 가변저항(A0)과 보드 B1 정지 버튼뿐이다. 현재 핀맵은 `WIRING.md` 5절을 따르며, 아래 센서 관련 내용은 historic 기록이다.

## 1. 구성과 구현 가능 범위

```text
Joystick / Analog temp / Encoder
            │
      #1 NUCLEO TX ─── Manchester OOK 광 링크 ─── #2 NUCLEO RX   (현재 구현: NRZ OOK + PN9 whitening)
            │ UART1                            │ UART1
            │ 1 Mbaud, 양방향                   │ 1 Mbaud, 양방향
            └──── #3 USART3     #3 USART1 ───────┘
                     #3 NUCLEO 분석·제어
                      │ SPI1 master + READY
                      │ 562.5 kHz, 128-byte cell
                 Uno SPI slave
                      │ USART0 500 kbaud, 8N1
                 Uno USB-serial → PC
```

**UART를 최대한 사용하는 구성**이다. Uno USART0를 PC에 전담한 상태에서 STM32를 Uno D0/D1에 함께 연결하면 송신 충돌과 명령 구분 문제가 생긴다. 추가 하드웨어 없이 모두 하드웨어 UART로 연결하는 것은 불가능하다. UART 전용 확장이 꼭 필요하면 Uno에 SPI/I²C 접속형 외부 UART 컨트롤러가 추가되어야 하며, 그 경우에도 Uno 내부 버스 구간은 SPI/I²C다. 소프트웨어 UART나 UART 신호선 단순 병렬 연결은 채택하지 않는다.

F103RB에는 DMA1의 고정 채널 7개가 있다. F4처럼 DMA stream, DMAMUX, DBM 비트가 없다. ADC의 ping-pong은 하나의 circular 배열을 앞/뒤 반으로 나누고 HT/TC 이벤트로 구현한다. Uno에는 DMA가 없으므로 SPI_STC·USART_UDRE 인터럽트가 필요하다. DMA는 전송 자체를 맡으며 패킷 생성, 복조, CRC, FFT까지 CPU 없이 수행한다는 뜻은 아니다. [S1, S2, S4]

## 2. 클럭과 처리율

| 항목 | 설계값 | 설정 근거/조건 |
|---|---:|---|
| STM32 SYSCLK/HCLK | 72 MHz | Nucleo ST-LINK MCO 8 MHz HSE bypass → PLL ×9. 클럭 연결/리비전 확인 |
| APB1 / APB2 | 36 / 72 MHz | APB1 prescaler=2이므로 TIM2/3/4 입력은 72 MHz |
| ADC clock | 12 MHz | APB2 / 6, 최대 ADC clock 이내 |
| RX ADC1 sample | 64,000/s | TIM3 PSC=0, ARR=1124, MMS=update, ADC EXTSEL=TIM3_TRGO |
| RX ADC sampling time | 55.5 ADC cycles | 변환 포함 68 cycles ≈5.667 µs <15.625 µs. 센서 소스 임피던스에 따라 재검토 |
| TX 센서 scan | 1,000 scans/s ×3ch | TIM2_CC2 regular trigger, PA0·PA1·PC0, 각 71.5 cycles 가정 시 21 µs/scan |
| 분석 노드 LDR | 100 samples/s | TIM4_CC4, 긴 ADC sampling time 허용 |
| STM32 UART | 1,000,000 baud, 8N1 | USART1 BRR=72(0x48), USART3 BRR=36(0x24) |
| SPI | 562,500 SCK/s | #3 SPI1 APB2 /128, master, mode 0, 8bit, MSB first |
| Uno USART0 | 500,000 baud, 8N1 | 16 MHz, U2X0=1, UBRR0=3, 이론 baud 오차 0% |
| Low/Mid/High | 1/2/4 kbit/s | Manchester chip rate=2/4/8 kchip/s (현재 구현: NRZ OOK, 1 chip/bit = 1/2/4 kchip/s, STM32_IMPLEMENTATION 참조) |

NUCLEO-F103RB의 HSE 연결은 보드 리비전과 솔더 브리지 상태에 의존한다. 시작 시 HSE/PLL ready timeout을 둔다. 72 MHz를 얻지 못하면 72 MHz 기반 성능 시험을 시작하지 않고 오류를 보고한다. Flash latency=2WS, prefetch 설정은 Step 3에서 포함한다. #1 ADC regular trigger는 TIM2_CC2(EXTSEL=011)이며 TIM2_TRGO가 아니다. TIM2 PSC=71, ARR=999, CCR2=500의 내부 compare event를 사용하고 PA1의 출력은 enable하지 않으므로 PA1 ADC 입력과 충돌하지 않는다. [S1–S3]

## 3. 보드 간 정확한 연결

표의 `CN10-21`은 **커넥터 CN10의 21번 핀**이다. 보드 위에서 바라본 홀짝 방향을 확인한다. MCU 핀 이름이 최종 기준이다. 아래 위치는 UM1724의 NUCLEO-F103RB용 Arduino/Morpho 표에 따른다. [S3]

### UART 두 링크

| 출발 | 헤더 | 도착 | 헤더 | 용도 |
|---|---|---|---|---|
| #1 PA9 / USART1_TX | CN10-21, D8 | #3 PB11 / USART3_RX | CN10-18 | 송신 원본·상태 |
| #3 PB10 / USART3_TX | CN10-25, D6 | #1 PA10 / USART1_RX | CN10-33, D2 | 모드·속도·ACK·credit |
| #2 PA9 / USART1_TX | CN10-21, D8 | #3 PA10 / USART1_RX | CN10-33, D2 | 수신 데이터·파형·계측 |
| #3 PA9 / USART1_TX | CN10-21, D8 | #2 PA10 / USART1_RX | CN10-33, D2 | 모드·속도·ACK·credit |
| 모든 보드 GND | GND 표기 핀 | 공통 GND | GND 표기 핀 | 기준 전위 |

#3은 #1 링크에 PB10/PB11의 USART3을 사용한다. PA2/PA3에 연결된 ST-LINK VCP와 분리된다. USART3의 DMA 요청은 SPI 경로와 채널 2/3을 공유하므로 #3 USART3은 두 모드 모두 인터럽트로 처리한다. [S1, S3]

### #3 ↔ Uno SPI 브릿지

| #3 Nucleo | 헤더 | 방향 | Uno | 비고 |
|---|---|---|---|---|
| PA5 / SPI1_SCK | CN10-11, D13 | → | D13 / PB5 / SCK | mode 0 |
| PA7 / SPI1_MOSI | CN10-15, D11 | → | D11 / PB3 / MOSI | 분석 프레임 |
| PA6 / SPI1_MISO | CN10-13, D12 | ← | D12 / PB4 / MISO | PC 명령·credit·ACK |
| PB6 / GPIO CS | CN10-17, D10 | → | D10 / PB2 / SS | active low, 기본 high |
| PB0 / GPIO READY | CN7-34, A3 | ← | D2 / PD2 / GPIO out | Uno가 128B 수신 여유를 예약했을 때 high |
| GND | GND | ↔ | GND | 전원선은 USB 전원끼리 묶지 않음 |

PB6은 **소프트웨어 CS**다. SPI1 CR1.SSM=SSI=1을 사용한다. 하드웨어 NSS는 PA4이므로 PB6을 NSS alternate function으로 설정하지 않는다.

Uno는 5 V, Nucleo는 3.3 V다. Uno→STM32 MISO/READY에는 방향 고정 레벨 변환을 적용한다. 짧은 배선의 저속 시험에서는 1 kΩ(상단)+2 kΩ(접지) 분압으로 약3.33 V를 만들 수 있지만, 실제 최대 전압/에지/부하를 확인한다. STM32→Uno 세 선은 5 V AVR의 VIH 사양(일반 I/O 0.6 VCC)과 STM32 VOH 여유가 작으므로 **3.3→5 V 방향 버퍼/레벨 변환을 권장 설계에 포함**한다. SPI용 방향 고정 변환기를 사용하고 느린 I²C용 자동 양방향 모듈을 그대로 사용하지 않는다. 모든 입력은 해당 데이터시트의 절대최대와 VIH/VIL을 만족해야 한다. [S2, S4]

#3 PA5에는 LD2가 연결된다. 깨끗한 SCK가 필요하면 해당 보드 회로에 따라 SB21을 열어 LD2 부하를 분리한다. Uno USB는 PC 연결에 사용하고 **Uno D0/D1에는 STM32를 연결하지 않는다**. Uno USB-serial 칩/드라이버가 500 kbaud 스트림을 처리하는지는 실제 링크 시험으로 확인한다.

## 4. 센서와 광부 핀맵

### #1 송신 노드

| 모듈 신호 | MCU | Nucleo 위치 | 주변장치/설정 |
|---|---|---|---|
| Joystick VRx | PA0 | CN7-28, A0 | ADC1_IN0, analog input |
| Joystick VRy | PA1 | CN7-30, A1 | ADC1_IN1, analog input |
| Analog temp AO | PC0 | CN7-38, 기본 A5 | ADC1_IN10, analog input |
| Joystick SW | PC1 | CN7-36, 기본 A4 | GPIO input pull-up, 접지 스위치 |
| Rotary encoder A/CLK | PB0 | CN7-34, A3 | GPIO input pull-up, EXTI0 또는 1 kHz 폴링 |
| Rotary encoder B/DT | PB1 | CN10-24 | GPIO input pull-up, A 이벤트에서 읽음 |
| Encoder SW | PB10 | CN10-25, D6 | GPIO input pull-up, debounce |
| 광 출력 | PA6 / TIM3_CH1 | CN10-13, D12 | PWM mode1 + CCR1 preload, TIM3_UP DMA |
| 상태 표시 RGB R/G/B | PB8/PB9/PB7 | CN10-3 / CN10-5 / CN7-21 | 각 저항/드라이버 경유 GPIO, 기본 통신 광원과 독립 |

Joystick·아날로그 모듈을 3.3 V로 구동할 수 있다면 그렇게 한다. 5 V AO를 ADC에 직접 연결하지 않는다. 모듈 출력 범위를 측정한 후 분압/버퍼로 0..VDDA 범위에 맞춘다. PC0/PC1은 기본 A5/A4 경로를 사용하며 대체 PB8/PB9 브리지가 바뀐 보드는 MCU 핀 연결을 다시 확인한다.

Laser / IR / RGB 중 **한 개를 주 광원으로 선택**한다. PA6에 전류 제한 저항이 내장된 레이저 모듈을 직접 연결해 변조한다(핀 전류 한계 약 20 mA). RGB를 통신에 쓰면 선택한 색 채널을 PA6 구동부로 옮기고 상태표시 핀과 중복 구동하지 않는다. common-anode 모듈은 논리 반전을 보정한다. 레이저는 수광부를 향해 고정하고 빔 종단을 둔다.

### #2 수신 노드

| 신호 | MCU | Nucleo 위치 | 설정 |
|---|---|---|---|
| BPW34 + MCP6022 TIA 출력 | PA0 | CN7-28, A0 | ADC1_IN0 |
| 샘플 트리거 진단 출력 | PA6 / TIM3_CH1 | CN10-13, D12 | 매 update에 상승하는 짧은 PWM 펄스 |
| 진단 입력 점퍼 | PB7 / TIM4_CH2 | CN7-21 | PA6→PB7, 진단 모드에서 input capture |

현재 수광부는 BPW34 포토다이오드와 MCP6022 단일 TIA(미사용 반쪽은 GND 기준 follower로 처리)이다. 회로와 저항값은 [WIRING 6.2절](WIRING.md#62-2-bpw34-수광부-mcp6022-tia)을 따른다. 초기 설계의 Flame(KY-026) 모듈은 LM393 보드의 응답 속도와 주변광 포화를 보장할 수 없어 교체했다. 아래 수락 시험으로 Rf와 허용 속도를 정한다.

1. 수광부를 가리고 AO의 어두운 레벨·노이즈·포화를 확인한다.
2. IR/레이저/RGB 중 후보를 켜고 꺼서 밝음/어두움 평균과 극성을 측정한다.
3. 2/4/8 kchip/s 사각파를 넣어 상승/하강 시간을 기록한다. 목표 chip 기간의 20% 이내 settling을 초기 설계 기준으로 삼는다.
4. 포화가 없고 eye opening과 BER이 충분한 최고 단계를 허용한다. High가 실패하면 Mid/Low로 제한한다. 모두 실패하면 증폭부/수광 소자를 변경해야 하며 소프트웨어로 고속 응답을 만들어낼 수 없다.

### #3 분석·모드 제어 노드

| 신호 | MCU | Nucleo 위치 | 설정 |
|---|---|---|---|
| Photoresistor AO/분압 중점 | PA0 | CN7-28, A0 | ADC1_IN0, 100 samples/s |
| 통합 모드 버튼 | PC13 / B1 USER | CN7-23, 보드 버튼 | 기본 보드 회로의 눌림 레벨 확인, 30 ms debounce |

기본 B1에 더해 센서 키트 Button을 같은 기능으로 쓰려면 별도 PC2(CN7-35) 입력에 접지 스위치+pull-up으로 연결한다. 보드 버튼 회로에 외부 전원을 연결하지 않는다. LDR은 주변광 변화의 느린 지표이며 광 링크 수신 SNR을 대신하지 않는다.

## 5. DMA 채널·버퍼 배정

동일 **보드 내부에서만** 채널 충돌을 판단한다. 아래 외의 DMA 요청은 해당 채널에서 켜지 않는다. [S1]

| DMA1 channel | #1 TX | #2 RX | #3 분석 |
|---|---|---|---|
| 1 | ADC1 센서 scan | ADC1 파형 | ADC1 LDR |
| 2 | 미사용 | 미사용 | SPI1_RX (Uno 명령) |
| 3 | TIM3_UP → TIM3_CCR1 | 미사용 | TIM3_UP → SPI1_DR (40µs pacing) |
| 4 | USART1_TX | USART1_TX | USART1_TX → #2 |
| 5 | USART1_RX | USART1_RX | USART1_RX ← #2 |
| 6 | 미사용 | 미사용 | 미사용 |
| 7 | 미사용 | 미사용 | 미사용 |

ADC: halfword, MINC, peripheral increment OFF, CIRC, HTIE/TCIE/TEIE. RX 버퍼는 512×uint16_t=1024 B, 256점 half의 처리 마감은 **4 ms**. TX 광 출력은 halfword M→P, CCR1 주소 고정, DMA priority very-high. UART는 byte 단위, RX circular+HT/TC+IDLE 보조, TX normal+TC/TE. SPI1은 RX를 먼저 arm하고 TX를 arm한 뒤 CS low/clock 시작. 완료 시 RX CNDTR=0 및 TX DMA 완료, SPI BSY=0까지 확인한 후 CS high.

DMA 전송 완료와 USART 마지막 stop bit 완료는 다르다. 안전 전환/CS 제어에 USART SR.TC 또는 SPI SR.BSY를 사용한다. DMA priority와 NVIC priority도 서로 다른 설정이다. 순위 제안은 ADC/광출력 > UART RX > SPI RX > UART/SPI TX. 같은 채널에 TIM4 capture DMA 등을 추가하지 않는다.

SRAM 예산 목표: #1 ≤12 KB, #2 ≤14 KB, #3 ≤15 KB의 전역/힙 없는 정적 버퍼, 나머지는 스택·여유. Uno는 UART TX 512B + UART RX 64B + SPI RX 128B + SPI TX 128B + 파싱 작업128B + 상태 약128B ≈1088B로 시작하고 stack 여유를 linker map으로 검증한다. 전체 광 출력 프레임 Manchester 칩 560개를 uint16_t로 두 벌 보관하면 약2240B다. [S2, S4]

## 6. 광 패킷

다중 바이트 정수는 little-endian, 각 byte는 MSB부터 전송한다. Manchester OOK 규칙: `0→01`, `1→10`. idle은 빛 OFF. 모든 필드(프리앰블 포함)를 Manchester로 인코딩한다. **현재 구현: NRZ OOK + PN9 whitening (STM32_IMPLEMENTATION 참조)**

| 순서 | 필드 | bytes | 규칙 |
|---|---|---:|---|
| 0 | Preamble | 4 | 55 55 55 55 |
| 4 | Sync | 2 | D3 91 |
| 6 | version | 1 | 1 |
| 7 | flags | 1 | bit0 DMA, bit1 TEST_PATTERN, bit2 AMC; 나머지0 |
| 8 | run_id | 2 | 실험 세션 |
| 10 | epoch | 2 | 모드/속도 변경마다 증가 |
| 12 | optical_seq | 4 | epoch 안에서 0부터 증가 |
| 16 | rate_id | 1 | 0=Low, 1=Mid, 2=High |
| 17 | payload_len | 1 | v1에서는 항상16 |
| 18 | payload | 16 | 아래 고정 구조 또는 PRBS 시험 패턴 |
| 34 | CRC8 | 1 | offset6..33, poly0x07, init0, refin/out=false, xorout0 |

일반 payload: `joystick_x:u16`, `joystick_y:u16`, `temp_raw:u16`, `encoder_count:i16`, `buttons:u16`, `sensor_seq:u16`, `tx_time_ms:u32` =16B. 온도는 센서 회로/저항값을 확인하기 전에는 °C로 허위 변환하지 않고 raw로 전달한다.

35B×8=280 data bits, Manchester 560chips, 뒤에 8 dark chips guard(현재 구현: NRZ 280 bit chips + 8 dark guard = 288 chips, 약 288/144/72 ms, 최대 프레임률 약 3.47/6.94/13.89 fps). Low/Mid/High의 최대 프레임률은 약3.52/7.04/14.08 fps. 1 kHz 센서 수집과 무선 프레임 전송률은 별개이며, 각 광 프레임은 최신 센서 snapshot을 싣는다.

TX는 전송 전에 같은 payload와 optical_seq를 담은 `TX_REFERENCE`를 UART 송신 큐에 넣고 광 프레임을 시작한다. 광 송출이 끝나면 `TX_DONE`을 보낸다. UART 큐가 찼을 때는 유선 송신 실패를 기록하며 광 송신은 계속한다. #3은 같은 run·epoch·optical_seq의 참조가 있는 수신 프레임을 BER에 사용한다.

RX는 preamble로 저/고 레벨과 chip 위상을 추정하고 sync를 검출한다. 채널 극성이 반대면 보정한다. bit/칩 중심의 여러 ADC 표본을 평균하고 Manchester 전이 유효성을 검사한다(현재 구현: NRZ OOK + PN9 whitening, STM32_IMPLEMENTATION 참조). CRC가 실패해도 **고정 길이 raw payload 후보**를 #3에 전달한다. 손상된 header 때문에 run/epoch/seq를 신뢰할 수 없는 후보는 BER에 강제로 포함하지 않는다. 후보 프레임은 광 헤더의 run·epoch·optical_seq가 송신 참조와 일치할 때 비교한다.

TIM3 PWM mode1에서 CCR1=0은 OFF, CCR1=ARR+1은 ON. CCR preload의 1 update 지연을 반영한다: timer 정지→첫 chip CCR 기록→UDE=0에서 UG→둘째 chip preload→DMA 소스는 셋째 chip부터. 마지막에는 dark guard를 넣고 마지막 실제 출력이 끝나기 전 DMA TC만 보고 다음 프레임으로 바꾸지 않는다. 초기 UG는 광 출력·표본 계수 시작 전에 발생시킨다.

## 7. 유선 프레임: UART / SPI / PC 공통

직접 C 구조체를 전송하지 않는다. offset으로 byte 배열을 직렬화한다. header+payload+CRC16을 COBS 인코딩하고 0x00 delimiter로 끝낸다. CRC16은 CCITT-FALSE: poly0x1021, init0xFFFF, refin/out=false, xorout0. CRC16도 low byte 먼저 저장한다. CRC 범위는 COBS 적용 전 header와 payload다.

| decoded offset | 필드 | bytes |
|---:|---|---:|
| 0 | version=1 | 1 |
| 1 | message_type | 1 |
| 2 | source (1/2/3/4=Uno/0=PC) | 1 |
| 3 | flags (bit0 DMA, bit1 diagnostic, bit2 invalid; 나머지0) | 1 |
| 4 | run_id | 2 |
| 6 | epoch | 2 |
| 8 | transport_seq | 4 |
| 12 | local_timestamp_us | 4 |
| 16 | payload_length, 0..104 | 2 |
| 18 | reserved=0 | 2 |
| 20 | payload | 0..104 |
| 20+length | CRC16 | 2 |

decoded 최대126B → COBS 최대127B → delimiter 포함 최대128B. SPI는 항상128B cell을 양방향 clock하며 짧은 COBS 프레임의 뒤를0으로 padding한다. 연속 delimiter는 빈 프레임으로 무시한다. UART는 padding 없이 송신한다. 수신은 길이≤104, version, reserved, CRC를 확인한 후 파싱한다. 최대 길이를 초과하면 다음 delimiter까지 버리고 parser error를 센다. 로컬 timestamp는 보드 간 동기 시계가 아니다. BER 정렬은 시간만으로 하지 않고 run/epoch/optical_seq를 사용한다.

| type | 이름 | payload 규약 |
|---:|---|---|
| 0x01 | HELLO | boot_id:u32, protocol:u16, capabilities:u16, clock_hz:u32 |
| 0x10 | TX_REFERENCE | optical_seq:u32, rate:u8, len:u8=16, payload[16] |
| 0x11 | RX_CANDIDATE | candidate_id:u32, optical_seq:u32, start_sample_index:u32, chip_period_q16:u32, status:u16, len:u8, payload[16], raw_crc:u8; status에 header/정렬/CRC 유효·수광 극성 표시 |
| 0x12 | TX_DONE | optical_seq:u32 |
| 0x20 | WAVE | capture_id:u32, first_sample_index:u32, fs_hz:u32, total:u16=256, offset:u16, count:u8≤43, format:u8=0(uint16 LE), samples[count] |
| 0x21 | FFT | capture_id:u32, fs_hz:u32, n:u16=256, first_bin:u16, count:u8≤44, format:u8=0, scale_q:u16, magnitudes[count]:u16 |
| 0x30 | METRICS | 여러 조각; Step2의 수치 schema 사용, window_id/fragment 표시 |
| 0x31 | LINK_QUALITY | compared_bits:u64, error_bits:u64, missing_frames:u32, unaligned_frames:u32, snr_mdb:i32, snr_valid:u8, ambient_adc:u16 |
| 0x40 | CONTROL | command_id:u32, opcode:u8, requested_mode:u8, rate:u8, reserved:u8, target_epoch:u16 |
| 0x41 | ACK_STATUS | command_id:u32, state:u8, reason:u8, applied_epoch:u16 |
| 0x42 | CREDIT_ACK | stream_type:u8, reserved:u8, credit_frames:u16, last_accepted_seq:u32 |
| 0x7F | ERROR | code:u16, detail:u32 |

WAVE는 18B metadata+43×2B=104B다. 256점은 **6프레임(43×5+41)** 으로 분할한다. FFT 256점 실수 입력의 129개 단측 주파수 bin은 3프레임이다. 수신은 capture_id와 offset으로 완성 여부를 확인하고 불완전 capture는 폐기/계수한다. FFT format의 scale_q는 고정소수점 스케일 정의이며 상세 FFT 정규화는 Step3에서 이 규약에 맞춰 확정한다.

`transport_seq`는 (source, message_type, run, epoch)별 독립 단조 순번이다. 재전송은 같은 seq이며 중복 제거한다. 원본의 seq는 게이트웨이가 바꾸지 않는다. Uno가 생성한 오류/상태만 source=4를 쓴다. 부팅으로 seq가 재설정되면 HELLO.boot_id로 새 스트림을 시작한다.

### 흐름 제어·오류 복구

- #3은 UART 상대에게 허용 프레임 수 credit를 부여한다. 단위는 최악 길이128B 예약이다. RX 링버퍼 공간을 확보한 후에만 credit를 늘린다. UART 양방향 control에는 독립 예약 큐/credit를 둬 데이터 큐가 명령을 막지 않게 한다.
- PC의 CONTROL은 응답이 없을 때 같은 command_id로 최대3회 시도한다. 같은 명령은 한 번만 적용한다. TX_REFERENCE와 TX_DONE은 한 번씩 큐 등록을 시도한다.
- 파형은 실시간 표시용이다. credit 부족 시 새 snapshot 생성을 생략하고 `scope_skipped`를 올린다. 이미 약속한 capture 일부를 잃으면 transport/capture drop이다.
- Uno READY는 **현재 cell 전체 128B 저장 공간을 예약**한 뒤에만 high. #3은 high 확인→CS low→128B 전송→CS high. Uno는 시작 시 READY low로 내리고, CRC 검증/PC ring 등록 이후 다시 준비한다. 중간 READY 변화로 현재 cell을 잘라서는 안 된다.
- Uno MISO에는 시작 전에 준비된 이전 상태/명령 cell이 실린다. 현재 수신의 ACK는 다음 cell에서 반환한다. #3은 데이터가 없어도 최대10ms마다 준비된 Uno에 빈 poll cell을 보낸다. 따라서 PC→Uno→#3 명령도 전달된다.
- SPI_STC ISR은 byte 저장·다음 SPDR 채우기만 수행한다. 562.5kHz에서 byte마다 약14.22µs, Uno 16MHz 기준 약227 CPU cycles이다. 다른 ISR의 최악 지연 포함 처리 마감은 Step4에서 검증한다. 넘으면 SPI clock/표시율을 줄이고 실제 값을 보고서에 남긴다.
- Uno USART RX는 PC 명령용 RXCIE0, TX는 UDRIE0 링버퍼. TX ring empty일 때 UDRIE0를 끈다. 16bit index는 AVR에서 원자적이지 않으므로 접근을 보호한다.

유한 버퍼로 무한 PC 정지를 무손실 보장할 수는 없다. 지속 가능한 부하에서는 credit로 유실을 방지하고, 케이블 제거·CRC 손상·장시간 정체는 명시적으로 세며, 제어/기준 데이터는 실패를 숨기지 않는다.

## 8. 대역폭과 시각화 예산

64k×2B=128,000B/s ADC 전체 데이터는 Uno UART의 50,000B/s(8N1)보다 크다. PC 전송 목표 상한은 여유를 둔 **35,000B/s**로 설정한다.

| PC 출력 항목 | 상한 계획 | 최대 wire 예산 |
|---|---|---:|
| 파형 256점, 20 Hz | 6×128B×20 | 15,360 B/s |
| FFT 129bin, 10 Hz | 3×128B×10 | 3,840 B/s |
| 각 노드 계측 2조각, 10 Hz | 3×2×128B×10 | 7,680 B/s |
| 원본·수신·BER·제어/ACK | 동적 예약 | 5,000 B/s |
| 합계 | 최대 계획 | 31,880 B/s |

ADC는 매 sample을 #2에서 복조한다. FFT/SNR은 전송된 **연속 256점 snapshot**에 대해 계산한다. 20 Hz snapshot 간의 간격은 데이터 손실이 아니다. 더 긴 파형은 샘플레이트/표시율/연결을 바꾸는 별도 모드다. FFT용 자료를 단순 subsampling하여 보내면 aliasing이 생기므로 원시 연속 snapshot을 쓴다. 시간 파형 장기 개요를 추가하면 평균/저역통과 후 decimation하고 해당 fs를 함께 보낸다.

## 9. SNR·FFT·적응형 속도

#3은 TX 기준을 사용해 알려진 ON/OFF chip 중앙의 ADC 표본을 분류한다.(현재 구현: 송신된 whitening line bit의 중앙 50% 표본) RX_CANDIDATE의 start_sample_index는 첫 preamble Manchester chip의 시작 sample index이며, chip_period_q16은 #2가 추정한 samples/chip의 Q16.16 값이다(현재 구현: NRZ이므로 첫 preamble bit 시작 index와 samples/**bit**, STM32_IMPLEMENTATION 참조). WAVE의 first_sample_index와 같은 ADC sample index 공간을 사용해 겹치는 snapshot을 정렬한다. `A=mean_on-mean_off`, `noise_power=(var_on+var_off)/2`, 균등 OOK의 `signal_power=A²/4`로 정하고 `SNR_dB=10log10(signal_power/noise_power)`를 출력한다. 이는 정의된 수광 샘플의 **OOK amplitude SNR 추정치**다. clipping, 표본 부족, noise_power=0이면 invalid/하한으로 표시하고 임의의 무한 SNR을 만들지 않는다. 광 기준과 파형을 정렬할 수 없는 snapshot은 SNR에 사용하지 않는다.

FFT는 N=256, DC 제거, Hann window, radix-2 fixed-point(Q15) 구현, 0..128bin, Δf=64,000/256=250Hz. MCU에 부동소수점 FPU가 없으므로 라이브러리 DSP 없이 직접 butterfly/고정 twiddle을 구현한다. FFT는 시각적 스펙트럼이며 이 값 하나로 절대 SNR을 계산하지 않는다.

초기 속도 Low. 비교된 payload bits≥4096의 이동 윈도우에서 BER>1% 또는 missing>5%면 한 단계 내린다. 유효 윈도우3개 연속 BER<0.1%, missing=0, 포화 없음, 충분한 ON/OFF 분리이면 한 단계 올린다. downgrade는 최소 표본 미달이어도 연속 프레임 timeout/포화로 가능하다. 변경 후 2s hold-off. 수치는 **초기 제어 설정값**이며 키트 응답 실측 후 조정한다. LDR 급변은 재평가/승속 보류에 사용하고 조도만으로 SNR을 대신하지 않는다.

수신은 PA6의 Fs를64k로 유지하므로 다음 속도의 chip 길이를 준비한다. #3→#2 PREPARE_RATE ACK→#1 PREPARE_RATE ACK→광 idle guard→COMMIT→새 epoch 순서다. 전환 중 경계는 BER 분모에서 제외하고 별도 transition 시간으로 보고한다. 이 구성은 **적응형 전송 속도**이며 coding rate/오류정정 코드를 바꾸지 않으므로 엄밀한 full AMC라고 주장하지 않는다. Manchester는 (초기 설계의) line coding이다. 현재 구현은 NRZ OOK이며, 이 역시 line coding일 뿐 coding rate는 바꾸지 않는다. FEC 적응을 추가하면 payload 규격/대역폭/BER 전후 지표를 별도로 확장해야 한다.

## 공식 근거

- **[S1] ST RM0008**: ADC regular external trigger, timer master/slave, DMA1 request map/Table78, USART/SPI registers. https://www.st.com/resource/en/reference_manual/rm0008-stm32f103xx-advanced-armbased-32bit-mcus-stmicroelectronics.pdf
- **[S2] ST STM32F103x8/xB DS5319**: memory, clock, ADC/GPIO electrical characteristics, alternate functions. https://www.st.com/resource/en/datasheet/stm32f103rb.pdf
- **[S3] ST UM1724 Nucleo-64 MB1136**: F103RB Arduino/Morpho connector tables, USART solder bridges, HSE clock. https://www.st.com/resource/en/user_manual/um1724-stm32-nucleo64-boards-mb1136-stmicroelectronics.pdf
- **[S4] Microchip ATmega328P datasheet**: SPI, USART, DC characteristics, SRAM. https://ww1.microchip.com/downloads/en/DeviceDoc/Atmel-7810-Automotive-Microcontrollers-ATmega328P_Datasheet.pdf

확인일: 2026-11-10. 사용자 보드의 실물 리비전/센서 회로는 문서 조회만으로 확인한 것이 아니다.
