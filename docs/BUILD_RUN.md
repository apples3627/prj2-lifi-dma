# 빌드·업로드·PC 실행 안내

이 저장소는 STM32 세 보드와 Uno 한 보드에 서로 다른 firmware를 올린다. Python 대시보드만 실행해서 광 링크가 만들어지는 것은 아니다. 먼저 `WIRING.md`대로 배선하고 아래 순서로 준비한다.

## 1. 준비물과 파일

| 대상 | 생성 이미지 | 역할 |
|---|---|---|
| NUCLEO #1 | build/stm32-node1.elf 및 .bin | 센서 수집·광 송신 |
| NUCLEO #2 | build/stm32-node2.elf 및 .bin | 광 수신·복조·파형 |
| NUCLEO #3 | build/stm32-node3.elf 및 .bin | BER/FFT·모드 제어·Uno 연결 |
| Uno | build/uno.elf 및 .hex | SPI→USB UART 브릿지 |

소스는 `firmware/`, PC는 `pc/`, 설치·업로드 보조 도구는 `scripts/`에 있다. `.deps/`, `.venv/`, `build/`, `reports/`는 설치·실행 시 생성되며 GitHub에는 포함하지 않는다.

## 2. 빌드 도구 설치

### macOS

Homebrew가 설치되어 있다면:

```sh
brew install arm-none-eabi-gcc openocd avrdude
```

AVR compiler는 Arduino IDE의 Boards Manager에서 **Arduino AVR Boards**를 설치해 얻을 수 있다. 이는 compiler/헤더 설치에만 쓰며, 프로젝트는 Arduino core나 `setup/loop/Serial` 등을 링크하지 않는다. 제공한 빌드 스크립트는 macOS/Linux의 일반적인 Arduino toolchain 폴더를 검색한다. compiler만 직접 설치한 경우 해당 `bin`을 PATH에 넣는다.

예시(설치 버전은 실제 폴더에 맞춤):

```sh
export PATH="$HOME/Library/Arduino15/packages/arduino/tools/avr-gcc/7.3.0-atmel3.6.1-arduino7/bin:$PATH"
avr-gcc --version
arm-none-eabi-gcc --version
```

### Ubuntu / Debian

```sh
sudo apt update
sudo apt install build-essential gcc-arm-none-eabi binutils-arm-none-eabi gcc-avr avr-libc avrdude openocd python3-venv
```

USB serial 접근 권한이 없으면 배포판의 dialout/uucp 설정을 적용하고 로그아웃 후 다시 로그인한다. ST-LINK는 OpenOCD 패키지의 udev rules를 사용한다.

### Windows

GNU Arm Embedded toolchain, AVR-GCC(Arduino AVR Boards에 포함), GNU Make, OpenOCD/또는 STM32CubeProgrammer, Python3.12를 설치한다. compiler `bin`을 PATH에 추가한다. Git Bash 또는 WSL에서 빌드할 수 있다. WSL의 USB 장치 연결은 별도 설정이 필요하므로 처음에는 Windows에서 STM32CubeProgrammer/avrdude로 업로드하고 PC 대시보드도 Windows에서 COM 포트를 여는 구성이 단순하다.

## 3. 네 보드 이미지 생성

저장소 루트에서:

```sh
python3 scripts/fetch_cmsis.py
sh scripts/build_all.sh
```

CMSIS 다운로드는 고정 commit의 register/core 헤더만 받는다. HAL/LL 드라이버나 CMSIS-DSP 라이브러리를 받지 않는다. 첫 실행에는 인터넷이 필요하다. `make`의 끝에 각 이미지의 Flash/SRAM 크기를 확인한다.

개별 빌드:

```sh
make -C firmware/stm32 NODE=1
make -C firmware/stm32 NODE=2
make -C firmware/stm32 NODE=3
make -C firmware/uno
```

## 4. STM32 업로드

처음에는 Nucleo를 **한 대만 USB로 연결**한다. 광원 전원은 분리한다.

```sh
sh scripts/flash_stm32.sh 1
```

연결 보드를 #2로 바꾸고 `2`, #3으로 바꾸고 `3`을 실행한다. 세 보드가 동시에 연결되어 있으면 ST-LINK serial을 두 번째 인자로 지정한다.

```sh
sh scripts/flash_stm32.sh 2 ACTUAL_STLINK_SERIAL
```

#1 펌웨어는 앞차(기본 80 km/h 주행, 슬라이드 가변저항 = 브레이크 페달) 빌드 하나뿐이다. 감속/가속 상수 `FRONT_DECEL`(기본 50 %/s)·`FRONT_ACCEL`(기본 12 %/s)은 빌드 옵션이 아니라 firmware/stm32/main.c의 상수다. `sh scripts/flash_stm32.sh 1`로 업로드한다(`TX_ON_INPUT=speed sh scripts/flash_stm32.sh 1`도 계속 허용되지만 다른 값은 오류다).

광 링크 빌드 옵션(환경 변수, 값을 바꾸면 다시 빌드):

```sh
DEFAULT_RATE=0 sh scripts/flash_stm32.sh 1   # 부팅 시 광 속도(0 Low 1 kbit/s, 1 Mid 2 kbit/s, 2 High 4 kbit/s; 기본 2 High). #2, #3도 같은 값으로 올린다
DEFAULT_RATE=0 sh scripts/flash_stm32.sh 2
DEFAULT_RATE=0 sh scripts/flash_stm32.sh 3
TX_INTERVAL_MS=1000 sh scripts/flash_stm32.sh 1   # #1 송신 간격(기본 0 = 프레임 연속 송신; 1000 = 변화 시 + 300 ms 반복 + 1초 keep-alive)
```

세 보드의 `DEFAULT_RATE`는 반드시 같아야 한다. 속도는 PC/웹(SET_RATE)에서 바꿀 수 있고 대시보드 기본 상태도 High다. 기본값이 High(프레임 72 ms)인 이유와 CPU 여유는 [STM32_IMPLEMENTATION.md](STM32_IMPLEMENTATION.md)를 참고한다. 수신 레이저 진폭이 약하면 CRC/bit 오류가 많이 나므로 레이저를 정렬(contrast 1000 이상)한 뒤 BER을 판단한다.

#2 브레이크(드라이버 내장 모듈, [WIRING.md](WIRING.md) 6.4)는 환경 변수로 빌드 옵션을 준다. 값을 바꾸면 강제로 다시 빌드한다.

```sh
sh scripts/flash_stm32.sh 2
# 권장(COM 5 V, DIP M0 OFF M1 OFF M2 ON M4 ON = 1/8 마이크로스텝)
BRAKE_PULSES_90=400 sh scripts/flash_stm32.sh 2   # 90° 행정의 펄스 수(기본 50 = full step 1.8°/펄스; 1/2, 1/4, 1/8 마이크로스텝이면 100, 200, 400)
BRAKE_DIR_INVERT=1 sh scripts/flash_stm32.sh 2    # 브레이크가 반대로 돌 때
BRAKE_COM_GND=1 sh scripts/flash_stm32.sh 2       # 모듈 COM을 GND에 연결할 때(push-pull, active high 3.3 V)
BRAKE_FULL_DECEL=50 sh scripts/flash_stm32.sh 2   # 옛 #1 펌웨어(브레이크 값 없음) 호환용 감도(%/s, 기본 100)
BRAKE_SELFTEST=0 sh scripts/flash_stm32.sh 2       # 전원 켤 때 0°→90°→0° 자가 점검 끄기(기본 켜짐)
BRAKE_SELFTEST=2 sh scripts/flash_stm32.sh 2       # 모터 시험: 광 링크 무시, 0°↔90°를 2초씩 계속 왕복
BRAKE_PULSE_US=200 sh scripts/flash_stm32.sh 2     # STP 펄스 폭(µs, 기본 50)
BRAKE_PULSES_90=400 sh scripts/flash_stm32.sh 2   # 마이크로스텝 1/8 등으로 90° 펄스 수 변경
```

`BRAKE_EN_FREE=1`은 브레이크가 완전히 풀렸을 때 EN을 활성화한다(기본은 EN 비활성 = 드라이버 상시 활성).

스크립트는 OpenOCD `program ... verify reset exit`를 사용한다. 업로드 성공 후 해당 보드의 라벨과 firmware node 번호를 맞춰 둔다. Windows에서 STM32CubeProgrammer를 쓰면 ST-LINK의 serial을 선택하고 해당 `.elf`를 업로드한다. `.bin`을 사용할 때의 시작 주소는 `0x08000000`이다.

클럭 오류가 나면 임의로 baud/sample값을 바꾸기 전에 Nucleo의 ST-LINK MCO8MHz/HSE bypass 연결부터 확인한다.

## 5. Uno 업로드

PC 대시보드와 serial monitor를 모두 닫는다. Uno의 포트를 확인한 후:

```sh
make -C firmware/uno upload PORT=/dev/cu.usbmodemXXXX
```

Linux는 `/dev/ttyACM0`, Windows는 `COM5`처럼 실제 포트명으로 바꾼다. Uno bootloader 업로드 속도115200과 실행 중 통신 속도500000은 서로 다르다. 정상 Uno bootloader를 사용하며 fuse/bootloader 변경은 하지 않는다. 업로드 실패 시 board/port/케이블/다른 프로그램의 포트 점유를 먼저 확인한다.

## 6. PC 환경 설치

Python3.12를 권장한다. 저장소 루트에서:

```sh
python3.12 -m venv .venv
source .venv/bin/activate
python -m pip install -r pc/requirements.txt
python -m pc.dashboard --list-ports
```

Windows PowerShell에서는 활성화 대신 `.venv\Scripts\python.exe`를 직접 호출할 수도 있다:

```powershell
py -3.12 -m venv .venv
.venv\Scripts\python.exe -m pip install -r pc/requirements.txt
.venv\Scripts\python.exe -m pc.dashboard --list-ports
```

## 7. 실제 보드 실행

처음 배선 확인에는 자동 시험을 끈다:

```sh
python -m pc.dashboard --port /dev/cu.usbmodemXXXX --baud 500000 --no-auto
```

네 node 상태, 파형, CRC/BER, 광원 동작을 확인한 뒤 정상 시작은:

```sh
python -m pc.dashboard --port /dev/cu.usbmodemXXXX --baud 500000
```

기본 시작은 연결·HELLO 확인 후 자동 DMA/IRQ 비교를 진행한다. mode/rate 변경은 #3의 적용 ACK를 기다린다. PC에 요청한 값과 보드가 실제 적용한 값이 다르면 실패로 표시한다. 보고서는 `reports/`에 저장한다. 자동 실험 중 수동 변경은 기존 실험을 취소/부분 결과로 처리하므로 실험 종료 후 변경하는 것이 비교에 편하다.

화면 항목과 자동 보고서 상세는 `PC_USAGE.md`를 확인한다. firmware의 실제 지원 동작/제약은 `STM32_IMPLEMENTATION.md`, `UNO_IMPLEMENTATION.md`가 기준이다.

## 8. 보드 없이 화면/보고서 확인

```sh
python -m pc.dashboard --simulate --duration 5
python -m pc.dashboard --simulate --headless --duration 5
```

이 모드는 **합성 데이터**이며 실제 DMA 성능·BER 측정이 아니다. 화면과 보고서에 simulation 표시가 들어간다.5초 실행은 UI/파일 생성 확인용이며 전체 자동 비교 실험을 대체하지 않는다.

## 9. 문제 해결

| 증상 | 확인 순서 |
|---|---|
| Uno 포트가 보이지 않음 | 데이터 USB 케이블, 장치 드라이버, 실제 port 목록 |
| Uno만 보이고 STM32 상태 없음 | READY/MISO/CS 방향·레벨 변환, #3 이미지, SPI 연결 |
| #3만 보이고 #1 없음 | #3 USART3 PB10/PB11, TX↔RX 교차, #1 firmware |
| #2 없음 | PA9↔PA10 연결, #2 firmware, 공통GND |
| PA0 고정/포화 | BPW34 cathode/anode 방향, MCP6022 3.3V 전원, 3번 핀 GND 연결, Cf(1nF) 유무·발진, Rf 값(포화 시 낮춤), 수광 후드·레이저 조준 |
| Low만 되고 High 실패 | 센서 응답/광량/배선 확인; 허용 속도를 낮춰 시험 |
| 지터가 N/A | #2 PA6→PB7 점퍼, diagnostic 결과 valid/overcapture; 실제 ADC aperture 지터와는 다른 지표 |
| CPU가 N/A | baseline calibration과 valid flags, clock error 여부 |
| 통신 CRC/drop 증가 | 공통GND, 레벨 변환, 짧은 SPI 배선, USB 처리량, overrun counters |
| 자동 시험 timeout | 네 보드 HELLO/command ACK와 run/epoch를 확인; 보고서는 partial/failed로 남음 |

실제 보드에서 얻은 성능 수치는 하드웨어 시험 후에만 보고서/발표에 사용한다. 저장소의 빌드 성공은 광 링크의 전기적·시간적 동작까지 검증했다는 뜻이 아니다.
