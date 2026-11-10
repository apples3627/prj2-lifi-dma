# PRJ2 — DMA 기반 Li-Fi 및 실시간 신호 분석

대상: **NUCLEO-F103RB 3대 + Arduino Uno(ATmega328P, 16 MHz) 1대**.
현재 범위는 요청한 **Step 1·2**다. 전체 보드 펌웨어, Uno 브릿지, Python 대시보드(Step 3–5)는 설계 확인 후 작성한다.

## 읽는 순서

1. [Step 1: 배선·DMA 배정·통신 규격](docs/STEP1_HARDWARE_PROTOCOL.md)
2. [Step 2: 정량 비교·계측 C 코드·자동 실험](docs/STEP2_MEASUREMENT.md)
3. [검증 결과](reports/VALIDATION.md)

## 이번에 제공하는 코드

- `firmware/common/prj2_metrics.h`, `.c`: CPU idle 추정, 기간 오차 통계, 손실 분리, BER, 순번 검사, CRC.
- `firmware/measurement/stm32f103_probe.h`, `.c`: CMSIS 레지스터만 사용하는 SysTick/DWT, ADC 트리거 계수, 진단용 입력 캡처, DMA/IRQ 전환 전제와 ADC 데이터 이동 설정.
- `tests/test_metrics.c`: 계산·래핑·오류 분류의 호스트 테스트.
- `tests/run_tests.sh`: 호스트 검증. 실제 보드 검증을 대신하지 않는다.

CMSIS 디바이스/코어 헤더와 시작 코드 사용은 허용한다. HAL/LL, Arduino core, `analogRead`, `digitalWrite`, `Serial`, `Wire`, `SPI` 라이브러리는 사용하지 않는다. 표준 C의 정수형·산술·테스트용 assert는 주변장치 라이브러리가 아니다.

## 확정한 핵심 선택

- #1↔#3, #2↔#3은 UART DMA. #3↔Uno만 SPI DMA. Uno USART0는 PC 전용.
- STM32의 DMA ON은 ADC·광 출력·UART·SPI 데이터 이동을 DMA로 수행한다. Uno에는 DMA가 없으므로 두 모드 모두 인터럽트 브릿지다.
- DMA OFF의 기준은 **같은 하드웨어 타이머 트리거 + 인터럽트 데이터 이동**이다. Polling은 별도 확장 실험이다.
- 연속 ADC 64 kS/s, 광 링크 1/2/4 kbit/s(Manchester OOK), PC UART 500 kbaud.
- PC 표시용 파형은 256점 × 20회/s 스냅샷이다. 표시를 위해 생략한 표본은 전송 손실로 계산하지 않는다.
- #3 USER 버튼 짧게: 모드 전환 요청, 길게: 자동 비교 요청. 전환 완료 여부는 ACK/epoch로 확인한다.
- 향후 PC 프로그램은 시작 시 자동 비교를 실행하고 실측 CSV/JSON·그래프·HTML 보고서를 저장한다. **현재 실측 결과나 대시보드가 구현된 상태는 아니다.**

보드 모델은 사용자 확인 완료. 센서 키트의 정확한 모듈 회로/레이저 구동 방식/수광 응답 속도는 모델마다 다르므로 Step 1의 전기·응답 확인 절차를 적용한다.
