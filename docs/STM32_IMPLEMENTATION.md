# STM32 세 노드 구현

`firmware/stm32/Makefile`은 `NODE=1/2/3`으로 같은 소스에서 각 보드 이미지를 만든다. startup/vector, linker script, 주변장치 초기화, ISR, foreground 처리가 모두 포함되어 있다. 최종 검증에서 Flash 약9.2/10.8/13.4KB, 정적 RAM 약5.6/8.6/10.6KB이며, linker는 최소3KB의 스택 여유를 요구한다. 정확한 현재 크기는 빌드 출력과 map 파일로 확인한다.

## 파일과 제어 방식

- `startup.c`: vector table, .data/.bss 초기화, 최소 memcpy/memset.
- `board.c`: RCC/Flash/GPIO/ADC/Timer/DMA/UART/SPI 레지스터 설정과 ISR.
- `main.c`: 세 역할의 데이터 처리, 모드/속도 조정, 계측, 자동 속도, 버튼.
- `common/prj2_protocol.c`: bounded COBS/CRC16 wire codec.
- `common/prj2_signal.c`: 광 패킷, NRZ OOK 송수신(PN9 whitening), 고정소수점 FFT, OOK SNR.
- `measurement/stm32f103_probe.c`: SysTick/DWT, 독립 trigger 계수, 진단 capture.

Flash2WS, HCLK72MHz, APB1=36MHz/APB2=72MHz, ADC12MHz. HSE/PLL/ADC calibration은 무한 대기하지 않고 timeout 처리한다. 기본 Nucleo의 ST-LINK MCO8MHz HSE bypass가 필요하다.

## 실제 DMA 배정

| 채널 | #1 | #2 | #3 |
|---|---|---|---|
| 1 | ADC1 슬라이더(브레이크 페달, 단일 채널, 1 kS/s) | ADC1 waveform | ADC1 LDR |
| 2 | — | — | SPI1_RX |
| 3 | TIM3_UP→TIM3_CCR1 | — | **TIM3_UP→SPI1_DR** |
| 4 | USART1_TX | USART1_TX | USART1_TX |
| 5 | USART1_RX | USART1_RX | USART1_RX |
| 6 | — | — | — |
| 7 | — | — | — |

타이머 사용(#2 브레이크): STP 펄스는 **TIM1_CH1(D7/PA8)** 이 만든다(DMA 채널은 쓰지 않는다). 아래 "뒷차 브레이크"의 STP 생성 방식을 본다.

## 단방향 광 링크와 RX_STATUS

광 링크는 #1(앞차) → #2(뒷차) 단방향이다. 이전의 역방향 링크(#1 A2 수광부, #2 D7 레이저, ACK echo, 반이중 ACK 슬롯)는 제거되었다. #1은 ADC1 단일 채널로 슬라이더(A0/PA0)만 1 kS/s로 읽는다.

RX_STATUS(0x13, 44 byte)는 이제 #2만 1초마다, 그리고 상태 코드가 바뀐 뒤 100 ms 안에 #3으로 보낸다. ack_mismatch / ack_timeouts / tx_frames 필드는 항상 0이고 코드 5, 8은 더 이상 만들어지지 않는다. 코드 표는 [WEB_CONTROL.md](WEB_CONTROL.md)를 따른다.

## 뒷차 브레이크 (#2 스텝모터)

#2는 스텝모터 브레이크를 갖는다(배선은 [WIRING.md](WIRING.md) 6.4). 드라이버 내장 모듈 SBD-KH56KM2-901(모터 KH56KM2-901, 1.8°/step)의 입력 STP(D7/PA8), DIR(D6/PB10), EN(D5/PB4)에 스텝 펄스를 보낸다. COM은 기본 +5 V이고 핀은 open-drain(LOW = 활성)이다. COM을 GND에 연결하는 모듈은 `BRAKE_COM_GND=1`로 빌드하면 push-pull, active high(3.3 V)가 된다. STP 펄스는 CPU busy-wait(`board_delay_us`)가 아니라 **TIM1_CH1(D7/PA8, 기존 STP 핀)** 이 만든다. 배선은 그대로다. TIM1은 1 MHz(PSC 71)로 돌고 PWM 모드 2로 `BRAKE_PULSE_US` 폭 펄스를 스텝 주기의 끝에 둬서 카운터가 멈췄을 때 선이 idle이 된다. COM → +5 V이면 AF open-drain + CC1P(active low), `BRAKE_COM_GND=1`이면 AF push-pull active high다. **DMA ON**: one-pulse 모드 + 반복 카운터(RCR)로 한 번 시작에 최대 32펄스를 하드웨어가 보낸다(스텝마다 CPU 작업 없음, 메인 루프는 타이머가 멈췄을 때 개수를 위치에 더하고 burst를 다시 건다). **DMA OFF(IRQ)**: 펄스마다 TIM1 update 인터럽트가 위치를 갱신하고 목표에서 멈춘다. 이렇게 해서 DMA/IRQ 차이가 스텝모터 부하에도 나타난다. STP 펄스 폭은 `BRAKE_PULSE_US`(기본 50 µs)이고 방향이 바뀔 때 첫 펄스 20 µs 전에 DIR을 설정한다. 기본은 EN을 활성화하지 않아 드라이버가 상시 활성(holding torque)이며, `BRAKE_EN_FREE=1`이면 완전히 풀렸을 때 EN을 활성화한다. D4/PB5는 비어 있다. 홈 센서가 없으므로 전원을 켤 때 브레이크는 기계적으로 풀린 위치여야 한다. PB4는 JTAG를 끄고 SWD만 쓰므로 GPIO로 쓸 수 있다.

- 빌드 옵션(환경 변수, `sh scripts/flash_stm32.sh 2`로 전달, 바꾸면 강제로 다시 빌드): `BRAKE_PULSES_90`(기본 50, 90° 행정의 펄스 수; 50 = full step 1.8°/펄스, 마이크로스텝 1/2, 1/4, 1/8이면 100, 200, 400), `BRAKE_DIR_INVERT=1`(반대로 돌 때), `BRAKE_COM_GND=1`, `BRAKE_EN_FREE=1`, `BRAKE_SELFTEST`(1/0/2), `BRAKE_PULSE_US`(기본 50). 예: `BRAKE_PULSES_90=400 sh scripts/flash_stm32.sh 2`.
- 행정: 0~90° = 0~`BRAKE_PULSES_90` 펄스. 해상도는 90° / `BRAKE_PULSES_90`이다(기본 1.8° = 뒷차 속도 2 %/펄스, 1/8 마이크로스텝이면 0.225° 약 0.25 %).
- #1 앞차: 전원을 켜면 100 % = 80 km/h로 주행한다. 슬라이더는 브레이크 페달 0~100 %이며 누르는 동안 속도가 페달 × `FRONT_DECEL`(기본 50 %/s)로 줄고, 2 % 미만이면 `FRONT_ACCEL`(기본 12 %/s)로 100 %까지 오른다. B1 = 비상정지(브레이크 100 %, 페달을 3 % 움직이면 해제). `FRONT_DECEL`/`FRONT_ACCEL`은 main.c의 컴파일 상수이며 Makefile/환경 변수로 전달되지 않는다. 속도 프레임 payload(16 B): [0..1] 슬라이더 ADC, [2..3] 속도 %, [4..5] 브레이크 x10(STOP이면 1000), [6..7] 속도 x10, [8..9] flags(bit13 속도, bit14 STOP + 코드 5, bit15 브레이크/속도 x10 필드 있음), [10..11] seq, [12..15] ms. 기본은 프레임을 쉬지 않고 연속 송신한다(`TX_INTERVAL_MS` 기본 0). `TX_INTERVAL_MS=1000`이면 속도 %·페달 %·STOP이 바뀔 때, 300 ms 반복, 1 s keep-alive로 보내며 제동·가속 중에는 연속 송신한다(Low에서 초당 약 3.5개). 연속 송신 이유: 1초 keep-alive에서는 육안으로 레이저가 1초에 한 번 깜빡였고(Low 0.29초 burst), 연속 4 kbit/s NRZ에서는 레이저가 초당 수천 번 토글해 계속 켜진 것처럼 보이며 뒷차는 약 14회/s 갱신을 받는다. 광 속도 기본은 High 4 kbit/s(프레임 72 ms)이고 `DEFAULT_RATE`(0 Low, 1 Mid, 2 High, 세 보드 동일, 예 `DEFAULT_RATE=0 sh scripts/flash_stm32.sh 1`; 2, 3도 같게)로 바꾼다. 속도는 PC/웹(SET_RATE)에서 계속 바꿀 수 있다.
- CPU 여유(DMA 비교 CSV 2026-11-20 13:35, Low 1 kbit/s, 8개 교대 구간): #1 21.6 %(IRQ) / 22.2 %(DMA), #2 60.5 % / 46.6 %, #3 47.3 % / 37.7 %, ADC 표본 손실 두 모드 모두 0. #2는 bit rate와 무관하게 64 kS/s로 표본화하므로 bit rate를 올려도 CPU 부하는 거의 변하지 않는다. 같은 CSV에서 CRC/bit 오류가 많았던 것은 수신 레이저 진폭이 약했기 때문이다. BER을 판단하기 전에 레이저를 정렬(contrast 1000 이상)한다.
- DMA 측정 중(SET_TEST) 브레이크: 예전에는 시험 중 #2가 페달 값을 받지 못해 스텝모터가 움직이지 않았고 모터 부하가 CPU 수치에서 빠졌다. 이제 SET_TEST 동안 #2는 브레이크를 0° ↔ 90°로 계속 왕복시켜(REAR_STATE source 5) DMA ON/OFF 두 모드에 모터 부하가 모두 들어간다. 이 동안 뒷차 브레이크 모델은 멈추고 SET_TEST를 끄면 재개한다. 보드 확인: 전원 자가 점검이 하드웨어 burst 모드에서 0 → 400 → 0 펄스(1/8 마이크로스텝), 방향당 약 0.4초, 정지 시 CNT = 0. IRQ 모드도 시작·반전·정지가 정상이다. 업로드: `BRAKE_PULSES_90=400 sh scripts/flash_stm32.sh 2`(#2만 바뀜).
- 자동 제동 표현(#2): 브레이크는 조작하지 않는다. 각도 = 앞차 브레이크 % × 90°(STOP = 90°). 값이 커지면 즉시 움직이고, 실제 뒤따르는 차처럼 앞차가 다시 속도를 낼 때까지 각도를 유지한다(페달을 줄여도 안 내려가고, 수신한 앞차 속도가 오르기 시작하면 현재 페달 값, 보통 0°로 돌아감). 예: 페달 60 % 1초부터 → 54°, 4초에 30 %로 줄여도 54°, 4.5초에 놓으면 약 4.9초에 0°. flags bit15가 없는 옛 #1 펌웨어도 같은 규칙이며 각도는 속도 하락률(`BRAKE_FULL_DECEL`, 기본 100 %/s = 90°)로 정한다.
- 타이머 유지 방식(`BRAKE_HOLD_MS`)은 제거됐다. 앞차 STOP(앞차 B1)이면 STOP이 풀리고 앞차가 속도를 낼 때까지 90°. 정방향 링크가 1.5초 끊기면 0°로 풀린다(뒷차는 앞차를 모르고 충돌). 모터는 90°를 약 0.4초에 움직인다.
- 뒷차 모델(급브레이크 자동화): 뒷차(#2)는 뒤따르는 차를 시뮬레이션한다(자기 속도와 앞차와의 간격). 앞차 제동 x(m/s²) = 앞차 페달 % × `FRONT_DECEL`(50 %/s of 80 km/h, 전체 페달 11.1 m/s²)이며 광 속도 프레임의 페달 필드로 안다. **뒷차 제동 = x · (1 − e^(−k/d))**(d = 간격 m, k = `REAR_K_M` 100 m): 가까우면 x에 가깝고 멀면 약하며 x를 넘지 않는다(연쇄 급정거 없음). 완만한 간격 제어기(제동 2 m/s² 이하, 앞차 가속의 1.5배 이하)가 간격을 `REAR_GAP_M` 32 m로 유지하며, 따라잡는 동안 뒷차는 순항 속도의 10 %까지(88 km/h) 올라갈 수 있어 REAR_STATE rear_speed_x10은 최대 1100이다. **광 프레임이 1.5초 없으면(빔 차단) 뒷차는 앞차를 전혀 모른다**: 속도를 유지하고 제동하지 않으며 스텝모터는 0°로 가므로 앞차와 충돌한다(웹은 유선 TX_REFERENCE의 실제 앞차 속도로 충돌을 계산한다). 스텝모터 각도 = 뒷차 제동 / 11.1 m/s² × 90°이며 즉시 조여지고 앞차 속도가 오르면 풀린다(기존 규칙), 링크가 fresh가 아니면 0°로 풀린다. 시뮬레이션(앞차 전제동 3초 후 해제): 최소 간격 약 21.8 m, 충돌 없음, 32 m로 복귀. 빔을 1.8초부터 막으면 약 4.4초에 충돌. `REAR_K_M`(100), `REAR_GAP_M`(32)은 main.c의 컴파일 상수이며 Makefile/환경 변수로 전달되지 않는다.
- REAR_STATE: [10..11] rear_speed_x10 = 시뮬레이션한 뒷차 속도(0..1100, 1000 = 80 km/h), [14..15] = 간격 x10(0.1 m, forward_seq를 대체), flags bit0 = 광 링크 fresh(1.5초 안에 프레임), bit1 모터 움직임, bit2 앞차 STOP, bit3 해제 중, bit4 = [14..15]가 간격. source 3 앞차 브레이크(자동 제동), 4 앞차 정지, 5 자가 점검. 제동·모터 움직임·앞차/뒷차 속도 변화 중에는 100 ms, 그 외 1초.
- REAR_STATE(0x14, 16 byte)를 #2가 모터 이동 중(또는 방금 바뀐 뒤) 100 ms마다, 그 외에는 1초마다 보내며 #3이 그대로 전달한다. 레이아웃은 [WEB_CONTROL.md](WEB_CONTROL.md) 참조.

#3↔#1은 USART3(PB10/PB11)을 사용한다. DMA1 채널 2/3을 SPI 경로에 할당하므로 #3의 USART3은 DMA ON/OFF 두 모드에서 인터럽트로 처리한다. 두 모드 비교에서 이 링크의 처리 방식은 동일하다.

#3의 SPI 송신은 SPI TXE DMA 요청을 쓰지 않고 **40µs 주기의 TIM3 update 요청**으로1byte씩 SPI_DR에 쓴다. SCK는562.5kHz이고 한 byte를 전송하는 시간은약14.22µs다. 사이에약25.78µs의 여유가 생겨 Uno가 single-buffered SPDR에 다음 byte를 넣을 수 있다. DMA ON에서 이 byte pacing도 CPU 없이 동작한다. DMA OFF에서는 같은 TIM3 update ISR이 동일 주기로 SPI_DR에 쓴다. 최대 지속 payload clocking은25KB/s 미만이며 READY/CS 처리 시간을 포함하면 조금 더 낮다.

따라서 #3 LDR ADC는 TIM3가 아니라 **TIM4_CC4,100Hz**를 사용한다. #1 ADC는 TIM2_CC2,1k scan/s, #2 ADC는 TIM3_TRGO,64kS/s다. #2의 TIM2는 별도의 hardware trigger counter, TIM4_CH2는 PA6→PB7 진단 capture에 사용한다.

## 광 송수신

**NRZ OOK**: 레이저 ON = bit 1, OFF = bit 0이고 bit당 1 chip이다. 레벨은 두 개뿐이며 TIM PWM은 타이머로만 쓰고 bit마다 duty는 100% 또는 0%다. 타이머는 36MHz(PSC=1)로 동작해 1ms bit가 16 bit ARR에 들어간다. Low/Mid/High = 1/2/4 kbit/s(bit 시간 1/0.5/0.25 ms)이며 64 kS/s ADC 기준 bit당 64/32/16표본이다.

35byte packet(4×0x55 preamble, sync 0xD3 0x91, CRC8 포함 29 byte 본문) →280 bit chip+8 dark guard=288 chip, 기본 속도는 High이며 프레임 시간은 Low/Mid/High에서 약 288/144/72 ms다. 송신기는 CCR preload의1update 지연과 끝 guard를 반영해 prime/종료한다. ADC scan은48표본 버퍼, 수신은512표본(256점×2), LDR은32표본 버퍼다.

**PN9 whitening**: 29 byte 본문은 PN9(x^9+x^5+1, seed 0x1FF, CC1101 sequence)로 whitening해서 보내 payload의 긴 0/1 연속을 짧게 만든다. 수신기는 CRC 검사 전에 de-whitening한다. preamble과 sync는 whitening하지 않는다. #3/PC/웹이 보는 payload byte는 바뀌지 않는다.

수신기는 sampling phase(64/32/16개)마다 decoder 하나를 두고, preamble+sync 48 bit로 sync를 찾는다. 반전 극성도 검출한다. CRC 실패 payload도 후보로 보낸다.

BPW34 TIA 출력에 맞춘 slicer(`p2_demod_samples`):

- **16 bit 평균 임계값**: NRZ는 bit마다 DC가 균형을 이루지 않으므로, whitening된 line data 16 bit 평균을 판정 지점 중심으로 잡아 임계값으로 쓴다. 주변광 DC, TIA offset이 바뀌어도 임계값이 따라간다.
- **중앙 정렬 boxcar**: 판정 값은 bit의 1/4 길이(spc/4 = 16/8/4표본) 이동평균이며, 창의 중앙을 판정 지점에 맞춰 임계값과 비교한다. 잡음이 √L배 줄고, 조명 깜박임 같은 선형 drift는 평균과 판정 값에 똑같이 들어가 상쇄된다.
- **contrast gate**: 현재와 직전 두 256표본 block의 ADC 변화폭이 `RX_MIN_CONTRAST`(기본 150 count) 미만이면 광 신호가 없다고 보고 slicer를 0으로 고정한다. 정면으로 맞춘 레이저는 약 1000~1500 count로 흔들리고, 산란광·전기적 결합은 100 count 미만이라 빛을 가리면 프레임이 새어 들어오지 않는다. 신호가 약해 수신이 안 되면 조준을 먼저 맞추고, 시험용으로만 `RX_MIN_CONTRAST=80 sh scripts/flash_stm32.sh 2`처럼 낮춘다.
- **중앙 위상 선택**: 같은 frame을 복조한 위상들 중 CRC를 통과한 연속 구간의 중앙 위상에서 frame을 보고한다. `start_sample_index` 오차는 Low/Mid/High에서 약 ±4/±2/±1표본이다. RX_CANDIDATE의 `chip_period_q16`은 bit당 표본 수(Q16.16)다.

**Manchester와의 비교 (대가)**: 이전 Manchester 코딩은 짧은 평균 창으로 충분해 조명 깜박임에 강했다. NRZ는 긴 평균 창이 필요하므로 Low/Mid에서 조명 깜박임을 덜 견딘다. 시뮬레이션 채널(TIA 35kHz pole, 가우스 잡음, 100Hz 조명 깜박임, 60 frame 중 CRC OK frame 수)이며 실물 광학 측정이 아니다.

| 신호폭 / 잡음σ / 깜박임 진폭(ADC count) | Low | Mid | High |
|---|---|---|---|
| 1500 / 10 / 50 (100 p-p) | 60 | 60 | 60 |
| 1500 / 10 / 100 (200 p-p) | 59 | 60 | 60 |
| 1500 / 10 / 200 (400 p-p) | 56 | 58 | 60 |
| 100 / 30 / 0 | 60 | 60 | 47 |
| 300 / 20 / 100 (200 p-p) | 0 | 33 | 59 |
| 300 / 20 / 400 (800 p-p) | 0 | 0 | 11 |

잡음이 없을 때 all-0/all-1 payload, 두 극성, 모든 위상 offset은 세 속도 모두 100% 복원된다. 권고: 레이저 신호를 주변 조명 깜박임보다 충분히 크게 유지하고(BPW34에 후드), 깜박이는 조명이 있는 실내에서는 Mid/High를 쓴다. 이 구현은 고정된 세 속도와 짧은 프레임에 맞춘 것으로, 긴 패킷의 clock recovery PLL이나 FEC는 포함하지 않는다. 센서 응답/포화/조준은 실제 검증 대상이다.

**업로드**: 옛 코딩과 새 코딩은 통신할 수 없으므로 STM32 세 보드를 함께 다시 업로드한다: `sh scripts/flash_stm32.sh 1`(`TX_ON_INPUT=speed`도 허용), `sh scripts/flash_stm32.sh 2`, `sh scripts/flash_stm32.sh 3`. Uno와 PC/웹은 바뀌지 않는다.

#1은 부팅 후 #3의 응답을 기다리지 않고 광 송신을 시작한다. TX_REFERENCE와 TX_DONE은 각각 UART 송신 큐에 등록을 시도한다. #3은32개의 유선 reference ledger를 관리한다. 참조와 TX_DONE을 모두 받은 frame을 전송 분모에 넣고1초 deadline 후 미수신을 확정한다. payload가 정렬 가능한 경우 CRC 실패여도 BER에 포함한다. 정렬 불가능 후보는 BER 분모에서 제외하고 unaligned로 알린다. 유선 손상/누락이나 수신 표본 손실이 확인되면 reference valid를 내린다.

FFT는 DC 제거→periodic Hann→radix2 Q15 twiddle, 단계별 /2 scaling,129bin magnitude다. 출력 scale_q=0이며 ADC code 기준 windowed DFT/N 크기다. OOK SNR은 각 표본을 송신된(whitening된) line bit에 대응시키고 bit 중앙 50%의 ON/OFF 평균/분산으로 계산한다. 정렬·표본 수·포화 조건이 맞지 않으면 N/A다.

## 전환과 자동 시험

PC command는 #3에서 두 노드에 전달한다. #1은 진행 frame을 마치고 TX_DONE까지 배출한다. #2는 최대 Low 프레임을 받을320ms 여유를 둔다. UART 큐/TC와 SPI cell을 drain한 뒤 mover를 바꾸고 새 epoch를 적용한다. #3은 두 APPLIED ACK를 받을 때까지 ACK가 없는 노드에 같은 명령을 300ms마다 다시 보내고, 둘 다 받은 뒤 자기 mover를 바꾸고 PC에 APPLIED를 보내며 child START 명령으로 송신을 재개한다. START도 두 노드의 ACK가 올 때까지 최대3초 동안 300ms마다 다시 보낸다. 진행 중인 명령의 중복 ID는 PENDING, 마지막 적용 ID는 APPLIED로 응답한다. 실패는 reason/timeout으로 전달한다.

STOP은 새 epoch를 만들거나 ledger를 지우지 않고 광 송출·sampling을 정지한다. PC는 STOP ACK 후1.2초 기다린 뒤 GET_STATUS로 마지막 frame 누락까지 수집한다. 다음 SET_MODE/SET_RATE가 새로운 epoch를 시작한다. 이 tail 과정이 없으면 마지막 누락 frame을 놓칠 수 있다.

CALIBRATE는 노드1/2에서 동시에3개의1초 idle baseline을 구한 뒤 #3에서3초를 구하므로 약6~7초가 걸린다. #3 calibration 중에는 빈 SPI polling도 잠시 멈춘다. baseline 세 값의 정규화 차이가2%를 넘으면 stable flag가 내려간다. 실제 A/B에서는 같은 acquisition/복조/FFT/전송 작업을 유지한다.

## 계측 해석

- CPU:1초 window, idle 처리량 기반 추정치. 실제 instruction residency나 전력 측정은 아니다.
- 표본/BER/오류 counter는 **epoch 시작 이후 누적값**이다. CPU window와 분모 범위가 다르므로 파일에 epoch를 보존한다.
- ADC 누락률의 유효 분모는 독립 TIM2 trigger counter가 있는 #2에서 제공한다. #1/#3의 ADC 누락률은 N/A이며 CPU 지표는 모두 제공한다.
- #2는 ADC 변환/DMA가 끝난 timer phase에서 counter를 읽어 진행 중 sample을 가짜 손실로 세지 않는다.
- consumer 뒤처짐은 half overwrite/generation/cursor 검사로 판정한다. 완료 half가 처리된 뒤 보고하고 아직 채우는 중인 trailing half는 E/R에서 동일하게 제외하여 정상적인 대기 표본을 손실로 세지 않는다. counter wrap 관측이 모호하면 invalid.
- 지터는 별도20ms capture 진단이다. CPU 비교 구간과 분리하며 실제 ADC aperture/외부 oscillator 지터를 뜻하지 않는다. 점퍼가 없거나 overcapture면 N/A.
- UART CRC/순번 gap/ORE, DMA TE는 별도 전달한다. duplicate 순번은 gap으로 세지 않는다.

## 대역폭과 범위

파형은최대256점×20Hz, FFT는최대10Hz, 세 노드 METRICS는각1Hz다. 원본 reference는 #3에 매 frame 전달한다. 연속 송신 frame은 PC에 최대1Hz만 복사하고, 속도·정지 frame(payload flag bit13 또는 bit8..10)은 매번 바로 복사해 광 수신값보다 늦게 표시되지 않게 한다. gateway 큐가 가득 차면 이 reference와 RX_CANDIDATE는 보관했다가 새 WAVE 조각보다 먼저 재전송한다. 복원 payload는 매 frame PC로 전달한다. WAVE는 단일 credit/ACK로 다음 조각을 허용하고, 없으면100ms 간격 최대3회 재전송한다. 지속 정체 시 snapshot을 생략하고 scope_skipped를 기록한다. 이미 생성된 snapshot 유실과 표시를 위한 생략은 구분한다.

무한 정체/케이블 제거에 대해 유한 버퍼가 무손실을 보장하지 않는다. 센서 원본/reference 및 제어 실패는 오류로 보이며, host의 잘못된/불완전 수치는 비교 결과로 채택하지 않는다. 원시 ADC128KB/s 전체를 Uno로 스트리밍하는 구현이 아니다.

적응 제어는 BER>1%, missing>5%, LDR 포화 부근에서 감속하고, 충분한 bit 수와 낮은 오류의3개 평가에서 승속한다. FEC/coding rate를 바꾸는 full AMC가 아니라 **적응형 속도**다. 빌드/host 검증을 통과했으나 이 환경에서는 보드 flash 및 실제 광 링크 검증을 수행하지 않았다.
