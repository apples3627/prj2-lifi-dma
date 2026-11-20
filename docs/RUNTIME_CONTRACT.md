# 구현 공통 계약 v1

Step1/2의 wire 규격을 구현한다. 이 파일은 세 펌웨어/PC 사이의 구체적인 실행 계약이다.

- header LE: `<BBBBHHIIHH` = version,type,source,flags,run,epoch,seq,timestamp_us,length,reserved. CRC16 CCITT-FALSE LE, COBS + zero. 최대128B.
- `firmware/common/prj2_protocol.h`의 p2_encode는 delimiter 포함 길이 반환, p2_decode는 delimiter 제외 입력. SPI cell은 항상128B로0 padding한다.
- CONTROL payload `<IBBBBH`: command_id,opcode,mode,rate,reserved,target_epoch. SET_MODE=1, SET_RATE=2, SET_AMC=3(mode=bool), CALIBRATE=4, SET_TEST=5(mode=bool), DIAGNOSTIC=6, GET_STATUS=7, START=8, STOP=9.
- ACK payload `<IBBH`: command_id,state,reason,applied_epoch. state0 pending,1 applied,2failed. #3의 applied ACK는 필요한 노드들의 ACK를 받은 뒤에만 보낸다.
- PC는 모든 제어를 source0으로 #3에 보내며, #3이 두 UART 노드를 조정한다. 동일 command_id 재전송은 중복 적용하지 않는다.
- HELLO `<IHHI`: boot_id,version,capabilities,clock_hz. source1/2/3/4. 각 보드는 약1s 주기로 또는 GET_STATUS에서 보낸다.
- flag bit0 DMA, bit1 diagnostic, bit2 invalid. 사용자 설정된 run/epoch는 각 frame에 반영한다.
- METRICS Step2 두 fragment 유지: prefix `<IBBBB` window_id,fragment,total=2,mode,node. fragment0: 15개u32 = elapsed_cycles,core_hz,idle_loops,baseline_loops,baseline_cycles,expected,retrieved,consumed,half_overwrite,dma_te,uart_ore,transport_crc,transport_gap,scope_skipped,validity_flags. fragment1: confirmed_tx:u32,aligned:u32,bits:u64,errors:u64,crc_bad:u32,missing:u32,unaligned:u32,ambient:u32,snr_mdb:i32,snr_valid:u32,capture_n:u32,min_error:i32,max_error:i32,sum_error:i64,sum_sq:u64,overcapture:u32. 무효·측정불가는 valid flags로 N/A, 가짜0금지.
- WAVE: `<IIIHHBB` capture_id,first_sample_index,fs,total256,offset,count<=43,format0 + uint16 samples. FFT: `<IIHHBBH` capture_id,fs,n256,first_bin,count<=44,format0,scale_q + uint16 magnitudes. magnitude physical amplitude = value / 2**scale_q; 기본scale0.
- RX_CANDIDATE: `<IIIIHB` candidate_id,optical_seq,start_sample_index,chip_period_q16(현재 구현: samples/**bit**, Q16.16),status,len16 +payload16+crc8. status bit0 header_valid,bit1 aligned,bit2 crc_ok,bit3 inverted optical polarity.
- TX_REFERENCE `<IBB` optical_seq,rate,len16 +payload16. TX_DONE `<I` optical_seq.
- RX_STATUS(0x13, source 2만, 44 B; ACK 관련 필드는 항상 0) 수신기 상태·오류 코드·카운터 보고, 1 s 또는 코드 변경 100 ms 이내. 레이아웃과 코드 표는 [WEB_CONTROL.md](WEB_CONTROL.md).
- REAR_STATE(0x14, source 2, 16 B) 뒷차 브레이크 상태(100 ms 이동 중 / 1 s). 브레이크는 앞차 브레이크 페달(속도 프레임 bit15 필드) x 90°를 #2가 자동으로 표현하며(앞차가 다시 속도를 낼 때까지 유지) CONTROL opcode 11은 제거됐다. 뒷차는 자기 속도와 앞차와의 간격을 시뮬레이션해 제동 = x·(1−e^(−k/d))(k = 100 m, 목표 간격 32 m)로 감속하고, 광 프레임이 1.5초 없으면(빔 차단) 앞차를 모른 채 속도를 유지해 충돌한다(웹이 유선 TX_REFERENCE로 계산). rear_speed_x10은 최대 1100, [14..15]는 간격 x10(flags bit4)이다. 레이아웃은 [WEB_CONTROL.md](WEB_CONTROL.md).
- CREDIT payload `<BBHI`: stream_type,reserved,credit_frames,last_accepted_seq. credit는 교환마다 새 절대 잔여 허용량(중복 합산 금지), WAVE 응답에는 transport_seq를 사용한다.
- default: DMA,High(`DEFAULT_RATE`, 0 Low/1 Mid/2 High),AMC off until system ready; ADC64k, PC500k, SPI562.5k, UART1M. #3 button toggles through same coordinator. no HAL/LL/Arduino core.
- Runtime reports/빌드산출물/테스트 fixture는 GitHub에 추적하지 않는다. 실행 소스·빌드/설치도구·사용문서만 추적한다.

## 구현 확정 사항 (설계 초안보다 우선)

- #3 SPI 송신 DMA 요청원은 TIM3_UP이며 목적지는 SPI1_DR.40µs마다1byte를 clock한다. byte 내부 SCK562.5kHz, byte 간 여유약25.78µs. DMA OFF도 같은TIM3주기의 ISR. SPI1 RX는 DMA1ch2, 송신은ch3. #3 LDR는TIM4_CC4,100Hz.
- METRICS는 fragment0 payload68B, fragment1 payload88B를 기본 사용한다.104B로 zero-pad한 payload도 PC가 허용한다.
- METRICS sample/BER/error counters는 epoch 누적이며 CPU는1초 window. #2에만 ADC누락 valid 분모를 제공한다.
- CONTROL opcode10은 #3→PC 버튼의 자동실험 시작/취소 요청이며 PC→보드 명령으로는 허용하지 않는다.
- STOP/GET_STATUS/START는 epoch를 증가시키지 않는다. STOP은 counter/ledger를 보존하여 tail deadline을 기다린다. SET_MODE/SET_RATE/보정/시험/적응/진단은 새epoch를 적용한다.
- RX_CANDIDATE status bit4는 PRBS payload 표시다. SNR/capture 매핑은 나머지 규격을 유지한다.
- #1은 TX_REFERENCE와 TX_DONE을 best-effort로 보내며 부팅 후 독립적으로 광 송신한다. #3은 구버전 송신기 호환을 위해 TX_REFERENCE의 optical_seq를 CREDIT_ACK로 회신한다. WAVE는 transport_seq를 ACK한다. WAVE는한 frame씩 stop-and-wait,100ms timeout최대3회재전송.
- METRICS1Hz/노드,파형최대20Hz,FFT최대10Hz. PC로 reference 복사는최대1Hz이며 #1→#3 reference는모든 frame에존재한다. UART 원본 채널은1Mbaud.
- Uno는 telemetry bytes와CRC를 그대로 PC에 전달한다. telemetry CRC검증은PC가 수행하며 PC→보드 CONTROL은Uno에서도검증한다.
- HELLO.boot_id는 현재 STM32의 device ID-derived 식별값이며 Uno는고정1이다. 재부팅마다 고유한 nonce를 보장하지 않는다. 시험 중 재부팅은run/epoch/순번/ACK 불일치로무효화하고 새실험을시작한다.
- 실제 구현/제한은 STM32_IMPLEMENTATION.md, UNO_IMPLEMENTATION.md, PC_USAGE.md 참조.
- 광 line coding: 현재 구현: NRZ OOK + PN9 whitening (STM32_IMPLEMENTATION 참조). RX_CANDIDATE의 chip_period_q16은 samples/bit(Q16.16)이다.
