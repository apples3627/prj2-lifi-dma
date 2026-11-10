# 검증 기록 — 2026-11-10

## 실제 수행

- GNU Arm16.2.0과 AVR GCC7.3.0으로 네 보드의 ELF/BIN/HEX 전체 링크.
- `-Wall -Wextra -Werror` 빌드 통과. STM32 linker의 최소3KB stack 여유 검사 통과.
- CPU 계산10,000개 큰 정수 입력, timer/counter wrap, 누락/BER/CRC 벡터 검사.
- COBS/CRC 패킷10,000회 round trip 및 malformed/overflow 후 재동기화.
- C firmware codec과 Python codec을 payload 길이0~104 전체에 대해 byte 단위 대조.
- Manchester 세 속도×두 극성×여덟 시작 위치, 총48개 입력의 payload 복원.
- FFT peak/amplitude와 알려진 ON/OFF waveform SNR 검사.
- 잘못된 ACK source, 누락 HELLO, epoch가 다른 조각, 불완전 frame, CPU baseline invalid의 PC 처리 검사.
- 합성 device를 통과한12개 비교 구간 전체 실행, 마지막 baseline 재검사, CSV/JSON/PNG/HTML 생성.
- Qt 대시보드를 실제 렌더링해 파형·FFT·BER·CPU 표시 및 synthetic 라벨 확인.

## 이미지 크기

| 이미지 | text | data | bss | RAM 정적 합계 |
|---|---:|---:|---:|---:|
| STM32 #1 | 9,364B | 4B | 5,648B | 5,652B |
| STM32 #2 | 10,204B | 4B | 8,240B | 8,244B |
| STM32 #3 | 13,408B | 16B | 10,104B | 10,120B |
| Uno | 3,044B | 0B | 1,246B | 1,246B |

STM32는128KB Flash/20KB SRAM, Uno는32KB Flash/2KB SRAM 한도 안이다. 정적 메모리 수치는 stack의 실측 최대 사용량을 뜻하지 않는다.

## 아직 수행하지 않은 검사

연결된 STM32/Uno를 확인하지 못해 실제 flash, 센서 응답, GPIO/SPI/UART 전기 파형, SPI ISR의 실측 최악 지연, 광학 BER/SNR,10분 부하 시험,100회 mode 전환 시험은 수행하지 않았다. 실제 부품/배선에서는 이 검증이 필요하다. 생성된 synthetic 보고서는 하드웨어 측정 자료가 아니다.

검증용 소스/fixture와 생성 보고서는 로컬 `tests/`, `reports/`에 보관하고 사용자 요청에 따라 GitHub에는 포함하지 않았다. 실행에 필요한 전체 소스·빌드/설치/업로드 도구·사용 문서는 추적한다.
