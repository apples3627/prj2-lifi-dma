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
- RX_CANDIDATE: `<IIIIHB` candidate_id,optical_seq,start_sample_index,chip_period_q16,status,len16 +payload16+crc8. status bit0 header_valid,bit1 aligned,bit2 crc_ok,bit3 inverted optical polarity.
- TX_REFERENCE `<IBB` optical_seq,rate,len16 +payload16. TX_DONE `<I` optical_seq.
- CREDIT payload `<BBHI`: stream_type,reserved,credit_frames,last_accepted_seq. credit는 교환마다 새 절대 잔여 허용량(중복 합산 금지), ACK 대상으로TX_REFERENCE seq를 지정한다.
- default: DMA,Low,AMC off until system ready; ADC64k, PC500k, SPI562.5k, UART1M. #3 button toggles through same coordinator. no HAL/LL/Arduino core.
- Runtime reports/빌드산출물/테스트 fixture는 GitHub에 추적하지 않는다. 실행 소스·빌드/설치도구·사용문서만 추적한다.
