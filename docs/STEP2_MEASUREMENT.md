# Step 2. DMA ON/OFF 정량 비교와 측정 코드

> 이 문서는 Step1·2 설계/계측 설명이다. 전체 실행 구현에서 변경된 SPI byte pacing·LDR trigger·계측 주기·STOP/epoch 규칙은 `RUNTIME_CONTRACT.md` 및 `STM32_IMPLEMENTATION.md`가 우선한다.
## 1. 무엇을 바꾸고 무엇을 측정하는가

비교 기본값은 **DMA ON ↔ DMA OFF(Interrupt)** 이다. 같은 ADC 외부 트리거, 광 chip clock, 전송 데이터, 버퍼 크기, FFT 주기, PC 표시량에서 **데이터 이동 방식만** 바꾼다. MCU의 모든 DMA1 채널을 끈다는 뜻은 일반 동작 측정 구간에 적용한다. 이 설계의 별도 진단 input capture 역시 DMA를 사용하지 않는다.

| 경로 | DMA ON | DMA OFF / IRQ |
|---|---|---|
| TX 센서 ADC | scan + circular DMA | 각 EOC에서 DR 읽기·scan index 증가 |
| TX 광 chip | TIM3_UP 요청이 CCR1 preload에 다음 chip 기록 | TIM3 update ISR에서 같은 CCR1 preload 기록 |
| RX ADC | TIM3 trigger + ADC1 DMA1 Ch1 | 동일 trigger + ADC EOC ISR에서 DR→배열 |
| 분석 LDR ADC | timer + DMA | 같은 timer + EOC ISR |
| STM32 UART | RX circular DMA / TX DMA | RXNE / TXE 인터럽트 링버퍼 |
| STM32 SPI | RX·TX DMA | RXNE/TXE 인터럽트; 동일 SCK, cell, pacing |
| Uno | SPI_STC / USART RXC / USART UDRE | 똑같음. DMA가 없음 |
| CRC·복조·FFT | foreground | 같은 코드·호출 횟수 |

PWM preload를 사용하는 IRQ 모드도 다음 update 전에 CCR를 기록하면 에지는 하드웨어 timer로 정확하다. 마감을 놓치면 이전 chip이 반복된다. 따라서 **DMA를 껐으니 반드시 광 에지 지터·BER가 나빠져야 한다는 전제는 두지 않는다.** 효과는 CPU 여유, 처리 지연, deadline miss, 부하를 올렸을 때의 손실에서 나타날 수 있다.

Polling을 추가한다면 별도 mode=2로 확장하고 EOC/TXE/RXNE를 main에서 읽되 트리거는 유지한다. CPU busy wait 자체가 idle을 없애므로 IRQ 결과와 합치지 않는다. 이번 Step2는 구현·검증 가능한 두 모드에 범위를 고정한다.

## 2. CPU 점유율: SysTick + 같은 idle 루프

### 의미와 계산

`idle_loops`는 일이 없을 때만 증가시키는 단조 uint32 counter다. 측정 중 reset하지 않고 snapshot의 unsigned 차를 취한다. CPU clock은72MHz, SysTick은1ms, report window는 약1s. 실제 길이는 `DWT->CYCCNT` 차로 정규화한다.

```text
idle_fraction = (window_idle / window_cycles) / (baseline_idle / baseline_cycles)
cpu_busy_est_pct = 100 × (1 - idle_fraction)
```

`prj2_cpu_estimate()`는 천분율을 반환하므로 `busy_permille/10.0`이 %다. baseline=0, 측정 시간이0, baseline보다 측정 idle 처리율이 높으면 valid=false. 무효값을 임의의0%로 표시하지 않는다. loop/cycle uint32의 곱은64bit이며 정수 오버플로 없이 계산한다.

**이는 idle 처리량 기반 CPU 부하 추정치**다. DMA의 버스 점유도 idle 루프를 늦출 수 있으므로 명령 실행 점유율 그 자체와 같지 않다. 전력·sleep residency를 뜻하지도 않는다. 발표/그래프에는 `CPU busy estimate (idle calibrated)`라고 표기한다. DWT elapsed cycles만으로 CPU 사용률을 계산하지 않는다.

### baseline 취득

각 보드가 같은 binary·최적화·Flash 설정·clock·SysTick·scheduler의 idle 경로에서 workload를 잠시 정지하고1s씩3회 측정한다. 이 **idle capacity calibration**은 비교 모드가 아니며 ADC/통신/FFT를 끈 것 자체를 DMA 성능으로 보고하지 않는다. 중앙값을 baseline으로 삼고 세 값의 범위가 중앙값의2%보다 크면 재측정/invalid. calibration 동안 광원은 OFF, 외부 프레임은 handshake로 멈춘다. UART 수신을 허용해야 한다면 동일한 최소 idle housekeeping만 유지하고 조건을 기록한다.

측정 A/B에서는 workload를 모두 켜고 동일하게 유지한다. baseline의 SysTick 비용은 기준에 포함되므로 수치는 그 최소 housekeeping에 상대적인 부하다. 테스트 후 baseline을 다시 확인해2% 이상 변하면 비교를 invalid로 표시한다. 이2%는 프로젝트의 품질 판정 설정값이다.

### 실제 제공 코드와 연결 예

`firmware/measurement/stm32f103_probe.c`가 SysTick/DWT를 레지스터로 설정한다. `NVIC_*`, `__DMB`, `__disable_irq`는 CMSIS 코어 접근 함수/명령이며 HAL/LL이 아니다. `prj2_probe_idle_once()`는 noinline으로 고정하고 calibration과 실험에서 동일 경로로 호출한다.

```c
/* Step3의 실제 vector table/board main에 연결할 측정 hook 예. */
void SysTick_Handler(void) {
    prj2_probe_systick_hook();
    /* 필요한 1ms 계측/버튼 scheduler hook은 두 모드에서 동일하게 실행 */
}

prj2_probe_snapshot_t a = prj2_probe_snapshot();
/* 1초 동안 main scheduler는 처리할 일이 없을 때만
 * prj2_probe_idle_once()를 호출한다. WFI를 넣지 않는다. */
prj2_probe_snapshot_t b = prj2_probe_snapshot();
prj2_cpu_window_t w = {
    .idle_loops = (uint32_t)(b.idle_loops - a.idle_loops),
    .elapsed_cycles = (uint32_t)(b.cycles - a.cycles)
};
prj2_cpu_result_t cpu = prj2_cpu_estimate(calibration, w);
```

위 `a`, `b`는 즉시 연달아 호출하는 예제가 아니라 scheduler의 시작/종료 지점에 놓는다. 실제 측정창은 `b.cycles-a.cycles >=72000000`을 기준으로 종료하고 SysTick으로 확인/보고한다. SysTick ISR이 오래 지연되면 COUNTFLAG가 여러 tick을 보관하지 않으므로 ms만으로 elapsed 시간을 계산하지 않는다. CYCCNT는 약59.65s에 wrap하므로1s snapshot 간 unsigned 차를 사용하고 debug halt·장시간 IRQ mask가 발생한 구간은 무효화한다.

## 3. 지터와 처리 지연을 구분

### 3-1. 실제로 계측 가능한 것은 무엇인가

1. **트리거 간격 오차**: TIM3 update와 같은 주기의 PA6 펄스를 PB7 TIM4_CH2 input capture로 받아 하드웨어가 저장한 CCR2 차를 측정한다.
2. **ADC sample/hold aperture 지터**: 위 캡처로 직접 측정할 수 없다. timer→ADC 동기화와 ADC 내부 aperture까지 포함한 절대 지터는 외부 장비/기준이 필요하다.
3. **ISR 서비스 시점/처리 시간**: ISR 진입 때의 DWT나 GPIO strobe로 별도 관측한다. 이를1 또는2로 이름 붙이지 않는다.

TIM3_TRGO는 두 모드 모두 같으므로 정상 부하에서는1이 두 모드 모두0 또는 timer 양자화 수준이어도 정상이다. 동일 MCU clock으로 생성하고 capture하므로 절대 oscillator 위상 잡음·주파수 오차는 공통으로 상쇄된다. 필요하면 PA6와 ISR strobe를 외부 scope/logic analyzer로 동시에 측정한다.

### 3-2. 핀과 레지스터

#2 PA6(CN10-13)→PB7(CN7-21) 짧은 점퍼. TIM3_CH1은 PWM1, CCR1=36(0.5µs high)처럼 짧은 펄스를 출력하고 TIM3 CR2.MMS=010(update)으로 ADC를 trigger한다. `PSC=0, ARR=1124`, ADC EXTSEL=100(TIM3_TRGO), EXTTRIG=1, CONT=0. TIM3_CH1은 광 출력인 #1과 다른 보드이므로 충돌하지 않는다.

TIM4 PSC=0, ARR=0xFFFF, CCMR1.CC2S=01, IC2PSC=0, IC2F=0, CCER.CC2E=1, CC2P=0, DIER.CC2IE=1. TIM4 capture DMA는 사용하지 않는다. Timer IRQ에서 `CCR2`를 읽으면 **IRQ 도착 시각이 아니라 입력 에지 시각**을 얻는다.

```c
void TIM4_IRQHandler(void) {
    prj2_trigger_diag_irq_hook();
}
/* steady-state TIM3가 이미 동작 중인 별도 진단 구간 */
bool started = prj2_trigger_diag_start(1125u);
/* started=false면 이번 진단은 실행하지 않고 오류로 기록 */
/* scheduler가 20ms 뒤 stop 호출: busy wait 금지 */
prj2_trigger_diag_stop();
prj2_trigger_diag_result_t j = prj2_trigger_diag_result();
```

64k capture IRQ/s는 자체 CPU 비용이 크므로 **20ms 진단 구간과 본 CPU 측정 구간을 분리**한다. 각 모드에 동일하게 적용하며 보고서에 phase=diagnostic을 붙인다. 캡처 결과는 동일 workload+진단 ISR이 추가된 조건임을 명시한다. 일반 A/B동안 capture IRQ는 꺼 둔다. DMA 모드가 IRQ 계측 부하 때문에 유리/불리해진 구간을 일반 CPU 수치로 섞지 않는다.

`CC2OF`가 발생하면 실제 놓친 edge 수를 알 수 없으므로 overcapture **이벤트**만 기록하고 해당 지터 통계는 invalid. n=0도 invalid. 입력 누락/핀 미연결 때 가짜0 지터를 출력하지 않는다. timer16bit의 차는 `uint16_t(now-prev)`로 wrap을 처리한다. 정상 주기1125ticks<65536이고 모든 에지가 capture되어야 한다.

### 통계식

`e_i = capture_period_i -1125`. C에서는 n, Σe, Σe², min_e, max_e만 수집하고 sqrt/단위변환은 PC에서 계산한다.

```text
tick_ns = 1e9 / 72e6 = 13.888... ns
mean_error_ns = (Σe/n) × tick_ns
RMS_error_ns = sqrt(Σe²/n) × tick_ns
jitter_std_ns = sqrt(max(0, Σe²/n - (Σe/n)²)) × tick_ns
peak_to_peak_ns = (max_e - min_e) × tick_ns
```

RMS error와 표준편차는 다르다. n<2이면 표준편차는 통계 비교에 쓰지 않는다. C 통계의 계약은 진단 최대1s, period/nominal≤65535ticks다. 더 긴 측정이나 다른 범위에는 overflow 분석을 다시 한다.

ISR 실행 시간은 진입/반환 직전 CYCCNT 차로 측정 가능하지만 preemption 시간과 entry/exit overhead를 고려해야 한다. 단순히 모든 nested ISR 시간을 더하면 중복 집계된다. 본 프로젝트는 ISR cycle 합을 CPU 점유율로 사용하지 않고, 별도 `max_isr_body_cycles` 진단으로만 제공한다. per-sample 계측은 CPU 부하를 바꾸므로 두 모드 같은 조건의 별도 진단에서 수행한다.

## 4. ADC 손실: 독립적인 기대 표본 수

F103 ADC에는 신형 STM32의 ADC OVR flag가 없다. 존재하지 않는 레지스터로 overrun을 세지 않는다. DMA HT/TC flag도 이벤트 누적 counter가 아니며 IRQ를 오래 막으면 여러 회전이 합쳐진다. [Step1 S1]

### 4-1. expected_samples는 하드웨어 TIM2에서

#2에서 TIM2를 TIM3_TRGO를 세는 slave counter로 사용한다. TIM2 SMCR.TS=010(ITR2=TIM3), SMS=111(external clock mode1), PSC=0, ARR=65535. ADC1은 동시에 같은 TIM3_TRGO로 변환한다.

`prj2_rx_trigger_counter_start()`를 **모든 TIM3 UG 초기화 후**, TIM3 CEN=0에서 호출한다. 이후 TIM3를 시작한다. 1ms SysTick에서 TIM2_CNT의16bit 차를32bit에 누적한다. 64kS/s에서 wrap은1.024s이므로 관측 간격이1s 이상이면 valid=false로 한다. timer 계수는 **변환 요청 개수**이며 잘못된 ADC 설정으로 변환이 무시되어도 expected에 남는다.

최종 손실 계산 시 TIM3 정지→ADC EXTTRIG disable→이미 시작된 변환 완료 대기/DR·DMA drain→TIM2 최종 계수→DMA cursor 최종 계수 순서다. 마지막 변환을 빼먹으면 정상 샘플1개를 가짜 손실로 만들 수 있다. 설정 오류·중간 UG·실험 중 timer 재설정은 해당 window를 무효화한다.

### 4-2. retrieved_samples는 데이터 이동에서

**IRQ 모드:** 실제 ADC EOC를 확인하고 DR을 읽은 횟수를 센다. 필요하면 값을 동일512점 circular 배열에 기록한다. SysTick 횟수로 수신 표본 수를 대신하지 않는다.

```c
/* Step3 ISR에 넣을 데이터 이동 부분. uint32 counter의 ISR owner는 하나. */
if (ADC1->SR & ADC_SR_EOC) {
    uint16_t x = (uint16_t)ADC1->DR; /* EOC clear */
    rx_samples[irq_write_index] = x;
    irq_write_index = (irq_write_index + 1u) & 511u;
    ++irq_retrieved_samples;
    /* 256점 경계에서 foreground 작업을 게시; 여기서 FFT/printf 금지 */
}
```

**DMA 모드:** `prj2_dma_cursor_t`가 DMA CNDTR 감소량을 관측한다.1ms마다 한 owner에서 CNDTR/CYCCNT를 인접하게 읽어 다음 함수를 호출한다. critical section은 이 두 읽기와 상태 갱신을 보호할 만큼만 짧게 한다.

```c
prj2_dma_cursor_init(&cursor, 512u, 512u, DWT->CYCCNT, 1125u);
/* DMA arm 전에 init. SysTick 또는 단일 계측 owner에서 주기적으로: */
prj2_dma_cursor_observe(&cursor, (uint16_t)DMA1_Channel1->CNDTR,
                       DWT->CYCCNT);
/* cursor.total = 관측된 실제 DR→memory DMA transfer 수 */
```

DMA 한 바퀴는8ms. 관측 사이가 `(512-1)×1125 cycles` 이상이면 완전한 회전 수를 모를 수 있어 invalid로 한다. CNDTR가 원래 값과 같다고0개 전송으로 결론내리지 않는다. initial CNDTR는 실제 arm 값과 같아야 하며 다른 DMA channel에 이 함수를 재사용할 때는 최대 요청률을 기준으로 margin을 다시 정한다. CYCCNT wrap보다 오래 정지하는 debug/절전은 허용하지 않는다.

**HT/TC ISR은 버퍼 처리 알림**, cursor는 **이동량 계수**다. 용도가 다르다. 매 half 알림에서 완료한 half_id와 generation을 게시하고 이미 pending인 half가 다시 돌아오면 `half_overwrite_events`를 증가시킨다. DMA 전송 오류 TE도 별도로 기록한다.

### 4-3. consumed_samples와 half ownership

foreground는 완료 half를 전용 작업 buffer로 복사한 뒤 복조한다. DMA는 HT/TC 직후 반대 half에 쓰므로 복사 마감은4ms다. 다음 조건을 모두 확인한 경우에만 복사본을 소비한다.

1. 복사 시작 전 완료 generation이 아직 유효하며 DMA write cursor가 반대 half에 있음.
2. 복사 후 generation이 같고, 다시 읽은 cursor가 여전히 반대 half에 있음.
3. 복사 시작/종료 사이 트리거 진전량이256개보다 작음. 한 바퀴 돌아 같은 half가 되는 경우를 허용하지 않음.
4. DMA error, 계수 invalid, 전환 epoch 변화가 없음.

하나라도 실패하면 복사본은 버리고 `consumer_late_samples`를 올린다. ready flag만 읽고 live DMA half에 바로 FFT를 수행하지 않는다. IRQ 모드도 같은 크기·같은 ownership 규칙으로 비교한다. 같은 sample index를 두 번 consumed에 넣지 않는다. 전환/측정 종료에서는 미완성 half를 별도로 drain하고 valid sample 수를 처리하거나, 처음/끝을 동일한 completed half 경계로 잘라 그 밖은 제외한다. 잘라낸 표본은 end-to-end 손실이 아니라 measurement_excluded로 보고한다.

```text
E = 완료까지 drain한 구간의 hardware trigger count
R = 그 구간의 실제 DR read 또는 DMA transfer count
C = 같은 구간에서 중복 없이 foreground가 소비한 sample count
acquisition_missing = E - R
consumer_missing = R - C
end_to_end_sample_missing = E - C
```

`prj2_sample_loss(E,R,C,trustworthy)`는 `C≤R≤E`와 관측 신뢰도를 확인한다. 하나라도 틀리면 invalid다. E=0이면 비율은 N/A. acquisition drop%=100×(E−R)/E, consumer drop%=100×(R−C)/R(분모0이면N/A). 이들은 ADC DR overwrite의 직접 hardware counter가 아니라 **독립 trigger와 실제 이동수의 차로 추론한 누락**이다. ADC가 포화되거나 빛이 약한 것은 샘플 누락이 아니라 신호 품질 문제다.

## 5. 유선 손실·무선 프레임 손실·BER

### 유선

`transport_seq`는 Step1처럼 스트림별 독립이다. COBS length/CRC 오류, sequence gap, duplicate, RX ring overflow, DMA TE, USART ORE/FE/NE, SPI fault, Uno UART DOR0/FE0를 별도 counter로 보낸다. USART SR→DR 순서로 오류를 해제하되 DMA가 DR을 읽는 경로와 동시에 임의 접근하지 않는다. IDLE 처리도 DMA cursor와의 경합을 Step3에서 조정한다.

`prj2_seq_accept()`는 **순서 보장 스트림의 관측 gap**을 세는 함수다. ACK 재전송으로 뒤늦게 복구되는 신뢰 전송에서 이 값을 최종 drop으로 쓰면 안 된다. 최종 drop은 outstanding seq ledger에서 retry deadline이 끝난 후 확정한다. stream 종료 시 마지막 송신 seq/누적 송신수를 별도 END summary로 받아 tail loss도 확인한다. 재부팅/epoch 변경은 새 tracker로 초기화한다.

### 무선 frame loss

#3은 ACK된 TX_REFERENCE를 최대64개 outstanding ledger에 보관하고 실제 `TX_DONE`을 받은 프레임만 denominator에 넣는다. #2 후보와 matching을 기다린 후 `max(3×frame_duration,1s)` deadline에서 missing/unaligned를 확정한다. 마지막 프레임 뒤에도 이 기간을 기다린다. ACK 유실, 기준 정보 자체의 유실, 분석 링크 중단이면 광 손실로 오인하지 않고 실험 invalid/reference_missing으로 표시한다.

```text
wireless_missing_rate = missing_optical_frames / confirmed_optical_TX_frames
frame_error_rate = (aligned_crc_bad + missing + unaligned) / confirmed_TX_frames
```

aligned_crc_bad, missing, unaligned는 서로 겹치지 않게 분류한다. CANDIDATE 중복이나 하나의 송신에 복수 후보가 있으면 ledger에서 유일한 결과만 확정하고 ambiguity를 별도 표시한다. 누락 프레임을 BER의 모든 bit가 틀린 것으로 가정하지 않는다.

### BER

```text
BER = Σ popcount(reference_payload_byte XOR raw_received_payload_byte)
      / 비교한 payload bits
```

`prj2_ber_add()`는 **정렬 가능한 CRC 실패 프레임도 비교**한다. CRC 통과 프레임만 비교하면 BER가 지나치게 좋게 나온다. 손상된 optical_seq를 그대로 믿지 않으며 고정길이·유선 기준·발송 순서·시간창으로 유일하게 정렬되는 경우만 aligned=true. 정렬 불능은 BER 분모에서 제외하되 missing/unaligned/coverage를 함께 표시한다. BER만 단독으로 제시하지 않는다.

0 error라도 BER가 정확히0임을 증명한 것은 아니다. `N` 비교 bits에서 오류0일 때 약95% 상한 `3/N`을 함께 표시한다. N=0이면 N/A. 두 모드에서 compared_bits, confirmed_TX_frames, coverage가 비슷한지 확인한다.

## 6. 안전하고 편리한 ON/OFF 전환

#3이 유일한 mode coordinator다. #1/#2 버튼이 독립적으로 mover를 바꾸지 않게 한다. #3 USER 버튼 또는 PC 버튼의 요청은 같은 CONTROL 경로를 따른다.

- 짧게 누름: DMA ON/OFF 토글 요청. debounce30ms, 누른 상태 반복 토글 금지.
- 길게1.5s: 자동 비교 시작/중단 요청. long-press 뒤 release에서 short-press를 다시 발생시키지 않음.
- UI: `요청 중 / 전환 중 / DMA ON / DMA OFF / 오류` 구분. ACK 없이 스위치 표시만 바꾸지 않음.
- 자동 비교 중 수동 전환: 현재 실험을 canceled로 저장한 뒤 요청 모드로 이동. 같은 결과에 혼합하지 않음.

### 전환 상태기계

```text
RUN → PREPARE(epoch+1) → DRAIN → READY(all nodes)
    → COMMIT → ARMED_ACK(all nodes) → RESUME_TX → SETTLE → RUN
실패/timeout → ABORT, 광 출력 OFF, last known mode와 이유 보고
```

1. #3은 시험/AMC 신규 작업을 멈추고 명령 ID와 목표 epoch를 생성한다. #1은 현재 광 frame을 guard까지 마치고 OFF. #2는 마지막 frame 수신과 ADC 처리 경계를 완료한다.
2. 기존 유선 TX는 마지막 byte가 실제 출력되는 USART TC까지, SPI는 cell 종료·BSY=0까지 기다린다. 이미 받은 마지막 프레임과 counter를 보고한다. 이 대기는 busy loop 대신 scheduler deadline으로 처리한다.
3. 데이터 producer를 정지하고 ADC EXTTRIG를 끈 뒤 진행 변환을 완료한다. 그 후 peripheral DMA request를 끄고 해당 DMA channel EN을 clear한다. ADC EOC/USART RXNE/Timer UIE 등의 IRQ도 해당 소유 경로에서 끄고 drain한다.
4. pending HT/TC/TE·EOC·USART 오류·NVIC pending을 처리/해제한다. RX 잔여 byte를 무조건 지우지 않고 프레임 종료를 확인하거나 transition_excluded로 기록한다. 프로토콜 decoder를 새 epoch에 맞춘다.
5. DMA/IRQ 초기화, buffer ownership/cursor reset, timer preload priming. `prj2_rx_adc_mover_config()`는 이 **quiesced** 전제에서 RX ADC mover만 설정한다. ADC clock/calibration/channel/TRGO 설정, NVIC enable, USART/SPI 전환은 Step3 담당이다.
6. 전환 제어용 링크는 DRAIN/COMMIT에서 잠시 **기존 baud를 유지하는 저빈도 명령 ISR 경로**를 사용해 DMA 경로를 꺼도 통신 가능하게 한다. 모든 노드가 새 data-plane을 준비한 ARMED_ACK까지 전달받은 후 #3이 RESUME_TX를 보낸다. 측정 제외 구간으로 표시한다.
7. #2를 먼저 수신 준비하고 #1은 RESUME_TX 뒤 시작한다. #3은 양쪽의 새 epoch 상태를 확인하고 settle 후 측정을 시작한다. UART ACK만으로 cycle 수준 동시 시작을 주장하지 않는다. 각 노드 elapsed window는 자기 DWT로, 광 비교는 epoch+seq로 정렬한다.

전환 timeout 초기값은 광 Low 프레임과 유선 drain을 고려한2s. 실패 시 마지막 요청 mode를 성공 상태로 발표하지 않는다. 복구는 모든 노드 handshake 후 새 epoch에서만 한다.

## 7. 프로그램 시작 시 자동 비교·보고서 계획

이 절은 초기 자동 비교 설계다. 현재 실행 코드는 `firmware/stm32`, `firmware/uno`, `pc`에 구현되어 있다. tail wait와 최종 재보정이 추가된 실제 순서/소요 시간은 `PC_USAGE.md`를 따른다. 실측 하드웨어 보고서는 아직 없다.

### startup 자동 시퀀스 (약75–90초 목표)

1. PC가500kbaud로 열고 Uno reset/HELLO, #1/#2/#3 HELLO/clock/capabilities를 확인한다. 누락 보드가 있으면 시험을 시작하지 않는다.
2. 광원/센서 간단 qualification 결과와 PA6→PB7 진단 점퍼 유무를 확인한다. 지터 측정이 없으면 N/A를 표시하며 나머지 시험은 진행 가능하다.
3. 보드별 idle baseline1s×3회. 결과와 build ID·클럭·buffer·표시율을 저장한다.
4. AMC를 정지하고 재현 가능한 PRBS payload, 고정 FFT 주기/표시율, 같은 sender traffic을 선택한다. 센서 live mode와 분리해 `workload=test_pattern`을 기록한다.
5. 허용된 각 광 속도에서 DMA/IRQ를 **ABBA 또는 BAAB** 순서로 측정한다. A=DMA, B=IRQ, 순서는 기록한 seed로 선택. 각 window는 settle0.5s + 측정5s. 속도당두 mode 각각2회. 전환 시간은 측정에서 제외한다.
6. 각 mode의 짧은 trigger 진단20ms를 별도 수행한다. board CPU 수치와 합치지 않는다. baseline을 마지막에 재확인하고 마지막 광 missing deadline을 기다린다.
7. PC가 CSV/JSON·PNG·HTML 보고서를 저장하고 결과 탭을 연다. 이후 DMA ON+AMC ON의 live mode로 복귀한다. 취소/에러면 partial/canceled 표시가 있는 보고서만 저장한다.

3속도×4window×5s=60s, settle6s, baseline·전환·진단·tail drain으로 약75–90s가 목표이며 ACK·Low 프레임 경계에 따라 길어진다. 공정한 교차 비교가 먼저이며 시간 목표를 맞추려고 실패 구간을 숨기지 않는다. 실험 중 주변광이 크게 변하면 조도 기록과 함께 해당 pair를 불안정으로 표시한다.

그래프는 보드별 CPU 추정 막대, trigger-period jitter(mean/std/p-p; 진단 여부 표시), acquisition/consumer/transport/wireless 손실률, BER+비교 bit 수/coverage, DMA↔IRQ pair 차이로 구성한다. raw window 점도 표시해 평균만 보여주지 않는다. 자동 보고서는 측정된 차이가 없을 때도 그대로 보여준다.

**과부하 시험은 별도**로 `stress_level`을 올린다. 같은 고정 CPU 연산 workload를 양 mode에 넣고 deadline miss가 생기는 지점을 비교한다. 화면 표시에 쓰는 frame을 일부러 버려 DMA를 유리하게 만들지 않는다. 일반 부하와 과부하 결과는 별도 그래프로 유지한다.

### 저장 규격

```text
reports/<run_id>-<KST timestamp>/
    manifest.json       # build, clocks, pins, rates, seed, AMC, calibration
    windows.csv         # 실측 window마다 노드별 한 행
    diagnostics.csv     # trigger capture, validity, overcapture
    optical_summary.csv# payload bits, errors, CRC bad, missing, coverage
    comparison.png     # 실측 비교 그래프
    report.html        # 설정·표·그래프·무효 사유
```

핵심 CSV 필드:

```text
run_id,epoch,node_id,window_id,phase,mode,rate_id,stress_level,
elapsed_cycles,core_hz,idle_loops,baseline_loops,baseline_cycles,cpu_valid,
expected_samples,retrieved_samples,consumed_samples,sample_count_valid,
half_overwrite_events,dma_te,uart_ore,transport_crc_fail,transport_gap,
scope_skipped,confirmed_optical_tx,aligned_frames,compared_bits,error_bits,
optical_crc_bad,missing_frames,unaligned_frames,ambient_adc,snr_mdb,snr_valid,
validity_flags
```

`METRICS`는 고정2조각 payload로 직렬화한다. 두 조각 모두 `window_id:u32, fragment:u8, total_fragments:u8=2, mode:u8, node_id:u8`의8B prefix를 갖는다. 나머지96B에 아래 field를 little-endian으로 기록하고 사용하지 않은 tail은0이다.

| fragment | data field 순서 (모두 u32, 별도 표시 제외) |
|---|---|
| 0 | elapsed_cycles, core_hz, idle_loops, baseline_loops, baseline_cycles, expected_samples, retrieved_samples, consumed_samples, half_overwrite_events, dma_te, uart_ore, transport_crc_fail, transport_gap, scope_skipped, validity_flags |
| 1 | confirmed_optical_tx, aligned_frames, compared_bits:u64, error_bits:u64, optical_crc_bad, missing_frames, unaligned_frames, ambient_adc, snr_mdb:i32, snr_valid:u32, capture_n, capture_min_error:i32, capture_max_error:i32, capture_sum_error:i64, capture_sum_error_sq:u64, overcapture_events |

fragment0 data=60B, fragment1 data=80B이며8B prefix를 더해도 각각104B payload 이내다. period 통계는 diagnostic phase에서만 유효하다. phase/rate/stress는 해당 epoch의 CONTROL/manifest에 포함하며 standalone CSV에 반복 저장한다. validity_flags는 bit0 CPU valid, bit1 sample count valid, bit2 diagnostic period valid, bit3 reference ledger valid, bit4 calibration stable, bit5 canceled; 나머지0으로 정의한다. samples가 없는 노드는 해당 sample flag를0으로 두고 N/A 처리한다. fragment가 하나라도 유실되면 그 window를 완전한 측정치로 집계하지 않는다.

## 8. 수락 시험

호스트에서 실제 실행한 범위는 `reports/VALIDATION.md`에 기록한다. 보드 연결 후에는 다음을 통과해야 발표 수치로 사용한다.

| 시험 | 수락 조건 |
|---|---|
| clock | SYSCLK72MHz, APB/ADC/SPI/UART 설정과 실제 관측 일치 |
| optical driver | 부팅·전환·오류 시 기본 OFF, 고/저 레벨·정격 충족 |
| ADC 경로 | 1s 활성 구간에서 trigger≈64,000; drain 후 E≥R≥C; 정확한 elapsed와 함께 확인 |
| CPU | calibration 반복 범위≤2%; mode마다 동일 작업·전송량; valid flag 정상 |
| jitter | nominal1125 timer ticks; overcapture=0; 점퍼 제거 시N/A로 변화 |
| circular ownership | foreground를 의도적으로8ms 이상 지연시키면 overwrite/invalid가 검출됨 |
| DMA cursor | polling을8ms 이상 막으면 카운터가 정상0-loss로 남지 않고 invalid가 됨 |
| BER | aligned payload에 알려진1bit 오류 주입 시 error_bits가 정확히1 증가; CRC bad도 분모에 포함 |
| frame loss | 마지막 광 frame을 차단해도 tail deadline 후 missing 증가 |
| gateway | 목표31.9KB/s에서10분 soak, 링 overflow/CRC error 없음; PC 정지 시credit/backpressure 확인 |
| switch | 버튼/PC 각각100회 전환, 반쪽 frame 혼입 없음, 전환 epoch/ACK 일치 |
| 자동 보고서 | startup 시험 후 실측 파일 생성, invalid/partial 숨기지 않음, 임의 예시 숫자로 보완하지 않음 |

하드웨어 테스트는 아직 수행하지 않았다. 이 문서가 설명하는 측정 모듈 외에 현재 `firmware/stm32`에는 startup/vector/linker/전체 ISR/복조/FFT, `firmware/uno`에는 gateway, `pc`에는 UI·자동 비교 코드가 추가되어 있다. 실제 빌드/업로드는 `BUILD_RUN.md`를 따른다.
