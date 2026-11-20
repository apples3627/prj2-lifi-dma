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
| 1 | ADC1 scan (ADC1+ADC2 dual simultaneous, 32-bit word) | ADC1 waveform | ADC1 LDR |
| 2 | — | — | SPI1_RX |
| 3 | TIM3_UP→TIM3_CCR1 | — | **TIM3_UP→SPI1_DR** |
| 4 | USART1_TX | USART1_TX | USART1_TX |
| 5 | USART1_RX | USART1_RX | USART1_RX |
| 6 | — | TIM1_CC3→TIM1_CCR1 (역방향 레이저) | — |
| 7 | — | — | — |

## 역방향 광 링크 (#2 → #1)

광 링크는 양방향이다(#1 앞차, #2 뒷차). 역방향 레이저(KY-008 직결)는 #2의 D7/PA8(TIM1_CH1)이 구동하고, 수신기는 #1의 A2/PA4(BPW34 + TIA)다. #1은 PA4(ADC1)와 PA0 슬라이더(ADC2)를 ADC dual regular-simultaneous 모드로 64 kS/s 동시 샘플링한다(DMA ch1, 32-bit word, IRQ 모드에서는 ADC1->DR을 32-bit로 읽음).

#2 역방향 송신은 DMA ON에서 DMA1 ch6이 mid-bit 시점의 TIM1_CC3 요청으로 TIM1_CCR1을 쓴다(TIM1_UP의 ch5는 USART1_RX가 쓰므로 CC3를 사용). DMA OFF에서는 TIM1_UP 인터럽트가 대신한다. 속도는 정방향과 같고(Low/Mid/High = 1/2/4 kbit/s) 같은 35 byte NRZ 패킷(같은 부호·타이밍)을 쓴다. 헤더 flags byte(패킷 byte 7)의 bit 3(0x08)이 역방향 프레임 표시이고, 각 수신기는 자기 방향 프레임을 버린다(레이저 반사로 자기 신호를 보는 것을 막는다. PRBS payload로는 위조할 수 없다).

#2(정방향 수신기)와 #1(ACK 수신기)는 1초마다, 그리고 상태 코드가 바뀐 뒤 100 ms 안에 RX_STATUS(0x13, 44 byte)를 #3으로 보낸다. 오류 코드 0~8, 카운터, contrast/level/peak는 [WEB_CONTROL.md](WEB_CONTROL.md)의 "수신 에러 코드"를 따른다. #2는 보낸 ACK echo도 source 2 TX_REFERENCE(22 byte)로 알려 송수신 데이터 화면에 쓴다.

역방향 프레임은 ACK(echo)다. #2는 CRC·헤더가 맞는 정방향 프레임을 받을 때마다 받은 payload 16 byte를 그대로 담고, 패킷 헤더 seq를 그 정방향 프레임의 광 seq로 한 역방향 프레임을 보낸다. 레이저가 아직 전송 중이면 가장 최근 echo 하나만 남긴다. 정방향 프레임이 없으면 ACK도 없고(keep-alive 없음), 모드/속도 변경 이전(old epoch) payload는 echo하지 않는다. 헤더 flags byte의 bit 4(0x10)는 #2 파란 B1 버튼으로 토글되는 뒷차 정지 요청이며, 새 정방향 프레임 없이 누르면 마지막 echo를 다시 보내 #1이 알게 한다. #1(속도 빌드)은 최근 보낸 payload 8개를 seq별로 보관하고 ACK와 비교한다. 복조한 ACK는 source 1인 RX_CANDIDATE(0x11, 36 byte, 레이아웃 동일, optical_seq = ACK된 정방향 seq)로 #3에 보내고, #3은 변경 없이 Uno/PC/웹으로 전달하며 BER에는 쓰지 않는다(BER는 #1→#2 그대로). status 비트: 0 header ok, 1 aligned, 2 CRC ok, 3 반전 극성, 4 PRBS 시험, **5 echo가 #1이 그 seq로 보낸 값과 일치**, **6 뒷차 정지 요청**. 속도 프레임의 echo payload는 정방향 속도 payload다: [0..1] 슬라이더 ADC(STOP 중 0), [2..3] 속도 %, [8..9] flags(bit13 0x2000 속도 프레임, bit14 0x4000 앞차 STOP). PRBS 시험 프레임은 PRBS byte를 echo한다.

**반이중(half duplex) 시간 배분**: 두 레이저가 동시에 켜지면 각 수신기가 자기 레이저 빛(반사·전기적 결합)을 함께 받아 프레임이 깨진다. 그래서 #1은 프레임을 보낸 뒤 ACK 슬롯(자기 프레임 + #2 복조 지연 + echo 프레임 + 100 ms = 2×프레임 시간 + 100 ms, Low 약 676 ms) 동안 다음 프레임을 보내지 않고, 일치하는 ACK가 오면 5 ms 뒤 바로 채널을 연다. 속도 변경 후 300 ms 확인 프레임과 PRBS 연속 송신도 이 규칙을 따른다(PRBS 시험의 초당 프레임 수는 약 절반이 된다).

#3↔#1은 USART3(PB10/PB11)을 사용한다. DMA1 채널 2/3을 SPI 경로에 할당하므로 #3의 USART3은 DMA ON/OFF 두 모드에서 인터럽트로 처리한다. 두 모드 비교에서 이 링크의 처리 방식은 동일하다.

#3의 SPI 송신은 SPI TXE DMA 요청을 쓰지 않고 **40µs 주기의 TIM3 update 요청**으로1byte씩 SPI_DR에 쓴다. SCK는562.5kHz이고 한 byte를 전송하는 시간은약14.22µs다. 사이에약25.78µs의 여유가 생겨 Uno가 single-buffered SPDR에 다음 byte를 넣을 수 있다. DMA ON에서 이 byte pacing도 CPU 없이 동작한다. DMA OFF에서는 같은 TIM3 update ISR이 동일 주기로 SPI_DR에 쓴다. 최대 지속 payload clocking은25KB/s 미만이며 READY/CS 처리 시간을 포함하면 조금 더 낮다.

따라서 #3 LDR ADC는 TIM3가 아니라 **TIM4_CC4,100Hz**를 사용한다. #1 ADC는 TIM2_CC2,1k scan/s, #2 ADC는 TIM3_TRGO,64kS/s다. #2의 TIM2는 별도의 hardware trigger counter, TIM4_CH2는 PA6→PB7 진단 capture에 사용한다.

## 광 송수신

**NRZ OOK**: 레이저 ON = bit 1, OFF = bit 0이고 bit당 1 chip이다. 레벨은 두 개뿐이며 TIM PWM은 타이머로만 쓰고 bit마다 duty는 100% 또는 0%다. 타이머는 36MHz(PSC=1)로 동작해 1ms bit가 16 bit ARR에 들어간다. Low/Mid/High = 1/2/4 kbit/s(bit 시간 1/0.5/0.25 ms)이며 64 kS/s ADC 기준 bit당 64/32/16표본이다.

35byte packet(4×0x55 preamble, sync 0xD3 0x91, CRC8 포함 29 byte 본문) →280 bit chip+8 dark guard=288 chip, 프레임 시간은 Low/Mid/High에서 약 288/144/72 ms다. 송신기는 CCR preload의1update 지연과 끝 guard를 반영해 prime/종료한다. ADC scan은48표본 버퍼, 수신은512표본(256점×2), LDR은32표본 버퍼다.

**PN9 whitening**: 29 byte 본문은 PN9(x^9+x^5+1, seed 0x1FF, CC1101 sequence)로 whitening해서 보내 payload의 긴 0/1 연속을 짧게 만든다. 수신기는 CRC 검사 전에 de-whitening한다. preamble과 sync는 whitening하지 않는다. #3/PC/웹이 보는 payload byte는 바뀌지 않는다.

수신기는 sampling phase(64/32/16개)마다 decoder 하나를 두고, preamble+sync 48 bit로 sync를 찾는다. 반전 극성도 검출한다. CRC 실패 payload도 후보로 보낸다.

BPW34 TIA 출력에 맞춘 slicer(`p2_demod_samples`):

- **16 bit 평균 임계값**: NRZ는 bit마다 DC가 균형을 이루지 않으므로, whitening된 line data 16 bit 평균을 판정 지점 중심으로 잡아 임계값으로 쓴다. 주변광 DC, TIA offset이 바뀌어도 임계값이 따라간다.
- **중앙 정렬 boxcar**: 판정 값은 bit의 1/4 길이(spc/4 = 16/8/4표본) 이동평균이며, 창의 중앙을 판정 지점에 맞춰 임계값과 비교한다. 잡음이 √L배 줄고, 조명 깜박임 같은 선형 drift는 평균과 판정 값에 똑같이 들어가 상쇄된다.
- **contrast gate**: 현재와 직전 두 256표본 block의 ADC 변화폭이 40 count 미만이면 광 신호가 없다고 보고 slicer를 0으로 고정한다.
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
