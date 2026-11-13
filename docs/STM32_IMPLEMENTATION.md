# STM32 세 노드 구현

`firmware/stm32/Makefile`은 `NODE=1/2/3`으로 같은 소스에서 각 보드 이미지를 만든다. startup/vector, linker script, 주변장치 초기화, ISR, foreground 처리가 모두 포함되어 있다. 최종 검증에서 Flash 약9.4/10.3/13.4KB, 정적 RAM 약5.7/8.3/10.2KB이며, linker는 최소3KB의 스택 여유를 요구한다. 정확한 현재 크기는 빌드 출력과 map 파일로 확인한다.

## 파일과 제어 방식

- `startup.c`: vector table, .data/.bss 초기화, 최소 memcpy/memset.
- `board.c`: RCC/Flash/GPIO/ADC/Timer/DMA/UART/SPI 레지스터 설정과 ISR.
- `main.c`: 세 역할의 데이터 처리, 모드/속도 조정, 계측, 자동 속도, 버튼.
- `common/prj2_protocol.c`: bounded COBS/CRC16 wire codec.
- `common/prj2_signal.c`: 광 패킷, Manchester 송수신, 고정소수점 FFT, OOK SNR.
- `measurement/stm32f103_probe.c`: SysTick/DWT, 독립 trigger 계수, 진단 capture.

Flash2WS, HCLK72MHz, APB1=36MHz/APB2=72MHz, ADC12MHz. HSE/PLL/ADC calibration은 무한 대기하지 않고 timeout 처리한다. 기본 Nucleo의 ST-LINK MCO8MHz HSE bypass가 필요하다.

## 실제 DMA 배정

| 채널 | #1 | #2 | #3 |
|---|---|---|---|
| 1 | ADC1 scan | ADC1 waveform | ADC1 LDR |
| 2 | — | — | SPI1_RX |
| 3 | TIM3_UP→TIM3_CCR1 | — | **TIM3_UP→SPI1_DR** |
| 4 | USART1_TX | USART1_TX | USART1_TX |
| 5 | USART1_RX | USART1_RX | USART1_RX |
| 6 | — | — | — |
| 7 | — | — | — |

#3↔#1은 USART3(PB10/PB11)을 사용한다. DMA1 채널 2/3을 SPI 경로에 할당하므로 #3의 USART3은 DMA ON/OFF 두 모드에서 인터럽트로 처리한다. 두 모드 비교에서 이 링크의 처리 방식은 동일하다.

#3의 SPI 송신은 SPI TXE DMA 요청을 쓰지 않고 **40µs 주기의 TIM3 update 요청**으로1byte씩 SPI_DR에 쓴다. SCK는562.5kHz이고 한 byte를 전송하는 시간은약14.22µs다. 사이에약25.78µs의 여유가 생겨 Uno가 single-buffered SPDR에 다음 byte를 넣을 수 있다. DMA ON에서 이 byte pacing도 CPU 없이 동작한다. DMA OFF에서는 같은 TIM3 update ISR이 동일 주기로 SPI_DR에 쓴다. 최대 지속 payload clocking은25KB/s 미만이며 READY/CS 처리 시간을 포함하면 조금 더 낮다.

따라서 #3 LDR ADC는 TIM3가 아니라 **TIM4_CC4,100Hz**를 사용한다. #1 ADC는 TIM2_CC2,1k scan/s, #2 ADC는 TIM3_TRGO,64kS/s다. #2의 TIM2는 별도의 hardware trigger counter, TIM4_CH2는 PA6→PB7 진단 capture에 사용한다.

## 광 송수신

35byte packet →560 Manchester chips+8 dark guard.1/2/4kbit/s는2/4/8kchip/s다. 송신기는 CCR preload의1update 지연과 끝 guard를 반영해 prime/종료한다. ADC scan은48표본 버퍼, 수신은512표본(256점×2), LDR은32표본 버퍼다.

수신기는 칩당32/16/8개의 sampling phase와 두 Manchester pairing phase를 추적하여 preamble/sync를 찾는다. 같은 광 frame의 위상별 중복 후보는 제거한다. CRC 실패 payload도 후보로 보낸다. 이 구현은 고정된 세 속도와 짧은 프레임에 맞춘 것으로, 긴 패킷의 clock recovery PLL이나 FEC는 포함하지 않는다. 센서 응답/포화/조준은 실제 검증 대상이다.

#1은 부팅 후 #3의 응답을 기다리지 않고 광 송신을 시작한다. TX_REFERENCE와 TX_DONE은 각각 UART 송신 큐에 등록을 시도한다. #3은32개의 유선 reference ledger를 관리한다. 참조와 TX_DONE을 모두 받은 frame을 전송 분모에 넣고1초 deadline 후 미수신을 확정한다. payload가 정렬 가능한 경우 CRC 실패여도 BER에 포함한다. 정렬 불가능 후보는 BER 분모에서 제외하고 unaligned로 알린다. 유선 손상/누락이나 수신 표본 손실이 확인되면 reference valid를 내린다.

FFT는 DC 제거→periodic Hann→radix2 Q15 twiddle, 단계별 /2 scaling,129bin magnitude다. 출력 scale_q=0이며 ADC code 기준 windowed DFT/N 크기다. OOK SNR은 원본 chip과 정렬된 파형 중앙 표본의 ON/OFF 평균/분산으로 계산한다. 정렬·표본 수·포화 조건이 맞지 않으면 N/A다.

## 전환과 자동 시험

PC command는 #3에서 두 노드에 전달한다. #1은 진행 frame을 마치고 TX_DONE까지 배출한다. #2는 최대 Low 프레임을 받을320ms 여유를 둔다. UART 큐/TC와 SPI cell을 drain한 뒤 mover를 바꾸고 새 epoch를 적용한다. #3은 두 APPLIED ACK를 받은 뒤 자기 mover를 바꾸고 PC에 APPLIED를 보내며 child START 명령으로 송신을 재개한다. 진행 중인 명령의 중복 ID는 PENDING, 마지막 적용 ID는 APPLIED로 응답한다. 실패는 reason/timeout으로 전달한다.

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

파형은최대256점×20Hz, FFT는최대10Hz, 세 노드 METRICS는각1Hz다. 원본 reference는 #3에 매 frame 전달하지만 PC에는최대1Hz만 복사한다. 복원 payload는 매 frame PC로 전달한다. WAVE는 단일 credit/ACK로 다음 조각을 허용하고, 없으면100ms 간격 최대3회 재전송한다. 지속 정체 시 snapshot을 생략하고 scope_skipped를 기록한다. 이미 생성된 snapshot 유실과 표시를 위한 생략은 구분한다.

무한 정체/케이블 제거에 대해 유한 버퍼가 무손실을 보장하지 않는다. 센서 원본/reference 및 제어 실패는 오류로 보이며, host의 잘못된/불완전 수치는 비교 결과로 채택하지 않는다. 원시 ADC128KB/s 전체를 Uno로 스트리밍하는 구현이 아니다.

적응 제어는 BER>1%, missing>5%, LDR 포화 부근에서 감속하고, 충분한 bit 수와 낮은 오류의3개 평가에서 승속한다. FEC/coding rate를 바꾸는 full AMC가 아니라 **적응형 속도**다. 빌드/host 검증을 통과했으나 이 환경에서는 보드 flash 및 실제 광 링크 검증을 수행하지 않았다.
