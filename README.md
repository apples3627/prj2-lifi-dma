# PRJ2 — DMA Li-Fi / oscilloscope / BER dashboard

**NUCLEO-F103RB 3대 + Arduino Uno 1대**로 구성하는 레지스터 직접 제어 프로젝트다. STM32 HAL/LL, Arduino core/Serial/Wire/SPI API, CMSIS-DSP를 사용하지 않는다. STM32의 CMSIS 레지스터 헤더와 AVR의 디바이스 헤더·ISR 매크로만 사용한다.

## 먼저 읽기

1. [핀 연결·보드 설정](docs/WIRING.md)
2. [설치·빌드·업로드·실행](docs/BUILD_RUN.md)
3. [PC 화면·자동 비교·보고서](docs/PC_USAGE.md)
4. [STM32 구현 상세](docs/STM32_IMPLEMENTATION.md), [Uno 구현 상세](docs/UNO_IMPLEMENTATION.md)
5. [패킷 규격과 구현 변경점](docs/RUNTIME_CONTRACT.md)
6. [레이저가 켜지지 않을 때: #1 단독 출력 진단](docs/LASER_TROUBLESHOOTING.md)
7. [STM32 한 대씩 연결해 UART로 입력·수광 진단](docs/STM32_TEMP_TEST.md)
8. [웹 페이지에서 명령 보내기·DMA ON/OFF 비교](docs/WEB_CONTROL.md)

## 기능

- #1 앞차: 전원을 켜면 기본 100 % = 80 km/h로 주행. 슬라이드 가변저항은 앞차 브레이크 페달 0~100 %(`sh scripts/flash_stm32.sh 1`, A0/PA0 1 kS/s, 5V 구동·10kΩ/15kΩ 분압): 누르는 동안 페달 × `FRONT_DECEL`(펌웨어 상수 main.c, 기본 50 %/s)로 감속하고 2 % 미만이면 `FRONT_ACCEL`(기본 12 %/s)로 80 km/h까지 다시 가속, B1 = 비상정지(브레이크 100 %, 페달을 3 % 움직이면 해제). 속도·브레이크 변화 시 송신 + 300ms 확인 + 1초 keep-alive, GPIO에 직결한 레이저 NRZ OOK 광 송신(PN9 whitening), 원본 기준 데이터 전달.
- #2: BPW34 포토다이오드 + MCP6022 TIA 수광부, 타이머 기반64 kS/s ADC, DMA circular 또는 EOC IRQ, 주변광 보상 NRZ 복조(PN9 de-whitening)·CRC, 연속256점 파형 snapshot.
- 단방향 광 링크: #1 D12 레이저 → #2 A0 BPW34 TIA. 역방향(ACK) 링크는 제거됨. #2 D12는 64 kHz 진단 펄스이므로 부하를 연결하지 않는다.
- 뒷차 브레이크: #2에 스텝모터(SBD-KH56KM2-901, 드라이버 내장 모듈, STP/DIR/EN = D7/D6/D5, 스텝 펄스, 0~90°). 조작 없이 광으로 받은 앞차 브레이크 페달 값 × 90°만큼 돈다(앞차 정지 = 90°). 값이 커지면 즉시 따라가고, 실제 뒤따르는 차처럼 앞차가 다시 속도를 낼 때까지 브레이크를 유지한다(페달을 줄여도 각도는 안 내려가고, 수신한 앞차 속도가 오르기 시작하면 현재 페달 값으로 돌아감). 광 링크가 끊겨도 충돌 방지를 위해 그대로 유지한다. 뒷차 속도 = 앞차 속도. 상태 프레임 REAR_STATE(0x14). 배선은 [WIRING.md](docs/WIRING.md) 6.4.
- 수신 상태: #2 수신기가 RX_STATUS(0x13)로 에러 코드·카운터를 보고하고, 대시보드 "송수신 데이터" 탭과 `web/link-monitor.js`가 #1 송신·#2 수신 프레임과 함께 표시.
- #3: UART 두 링크 통합, 원본/수신 BER·프레임 누락, Q15 FFT256, OOK SNR 추정, 주변광 ADC,3단계 적응형 속도.
- Uno: SPI slave와 PC 전용 USART0 500 kbaud 사이의 비차단 링버퍼 브릿지.
- PC: 파형·FFT·BER·CPU·손실 표시, 모드/속도/적응 제어, 시작 시 자동 ABBA/BAAB 비교와 CSV/JSON/PNG/HTML 저장.
- #3 B1 짧게: DMA ON/OFF. 길게1.5초: 연결된 PC에 자동 시험 시작/취소 요청.

## 빠른 시작

저장소 루트에서 빌드:

```sh
python3 scripts/fetch_cmsis.py
sh scripts/build_all.sh
```

각 보드 업로드는 `docs/BUILD_RUN.md` 참조. PC:

```sh
python3.12 -m venv .venv
source .venv/bin/activate
python -m pip install -r pc/requirements.txt
python -m pc.dashboard --list-ports
python -m pc.dashboard --port /dev/cu.usbmodemXXXX --no-auto
```

배선 확인 후 `--no-auto`를 빼면 자동 비교를 시작한다. 실제 포트명으로 바꾼다.

보드 없이 화면/보고서 확인:

```sh
python -m pc.dashboard --simulate --duration 5
python -m pc.dashboard --simulate --headless --fast-auto
```

`--simulate` 결과는 **합성 데이터**로 명시되며 하드웨어 성능이 아니다.

## 검증 범위

네 보드의 완전한 firmware 링크 및 메모리 한도, C/Python 패킷 호환, CRC/버퍼 경계, NRZ 복조, FFT/SNR, 자동 비교와 보고서 생성, Qt 화면 렌더링을 소프트웨어로 검증했다. 실제 보드 업로드·광학 응답·전기 신호·실측 CPU/BER는 이 작업 환경에서 확인하지 않았다. 실물 센서가 High 속도를 처리할 수 있는지는 별도로 확인해야 한다.

`build/`, `.deps/`, `.venv/`, `reports/`, 로컬 검증용 `tests/`는 Git에 포함하지 않는다. GitHub에는 실행 소스·의존성 설정·빌드 도구·사용 문서만 올린다. 초기 설계 문서 Step1/2보다 **RUNTIME_CONTRACT 및 구현 안내**의 현재 동작을 우선한다.
