# STM32 보드별 UART 진단

Nucleo를 한 대씩 ST-LINK USB로 Mac에 연결한다. 보드 간 UART/SPI 점퍼를 분리하고 아래 명령에서 보드 번호를 선택한다. 스크립트는 해당 보드의 진단 이미지를 빌드하고 업로드·검증·리셋한다.

```sh
sh scripts/flash_stm32_temp_test 1
sh scripts/flash_stm32_temp_test 2
sh scripts/flash_stm32_temp_test 3
```

연결한 보드에 해당하는 명령 한 줄만 실행한다. ST-LINK가 여러 대 연결돼 있다면 두 번째 인자로 대상의 ST-LINK 시리얼 번호를 지정할 수 있다. 이 번호는 `/dev/cu.usbmodem...` 포트 이름과 별개다.

Mac에서 `ls /dev/cu.usbmodem*`로 STM32를 연결했을 때 생긴 포트를 확인한다. 실제 포트 이름으로 바꿔 아래 명령을 실행한다. `screen`을 종료하려면 `Ctrl-A`, `K`, `y` 순서로 누른다.

```sh
screen /dev/cu.usbmodemXXXX 115200
```

출력은 115200 baud, 8N1의 읽을 수 있는 CSV 텍스트이며 약 100ms마다 갱신된다. USART2 TX(PA2)에서 ST-LINK 가상 COM 포트로 보낸다.

| 보드 | 배선과 동작 | UART 출력 |
|---|---|---|
| #1 슬라이더 | `슬라이드 가변저항 출력 → A0`(5V 구동, 10kΩ/15kΩ 분압), `BPW34 TIA 출력 → A2`. 슬라이더를 움직이고 A2 수광부에 빛을 비춘다. | `ms,slider,pd_ao,pa6`: `slider`는 A0 ADC 원시값, `pd_ao`는 A2 BPW34 TIA ADC 원시값, `pa6`은 레이저 제어 핀 출력 상태. |
| #2 BPW34 | MCP6022 1번 핀(U1A OUT) → A0, GND 공통([WIRING 6.2절](WIRING.md#62-2-bpw34-수광부-mcp6022-tia)). 수광부를 가렸다가 레이저를 비춘다. | `pd_ao`와 최근 약 100ms의 `min`, `max`, `span`, `samples`. 어두울 때 0~30, 레이저 ON에서 1900~3500이 목표다. 4095 부근에 고정되면 Rf를 낮춘다. |
| #3 조도 | `AO → A0`, GND 공통. 센서를 가렸다가 빛을 비춘다. AO 전압은 0~3.3V로 유지한다. | `light_ao`와 최근 약 100ms의 `min`, `max`, `span`, `samples`. |

#1의 D12(PA6)는 부팅 때 LOW다. 보드의 B1을 놓았다가 누르고 있는 동안만 0.5초 간격으로 바뀐다. 레이저를 분리한 상태에서 핀 전압과 `pa6` 값을 먼저 확인할 수 있다.

#3의 ST-LINK VCP 연결을 본 프로젝트 배선에 맞춰 분리했다면 USB 시리얼로 텍스트가 전달되지 않을 수 있다. 이때는 #3 **D8(PA9)** 에서도 같은 출력이 나가므로 **3.3V USB-UART 어댑터의 RX와 GND**를 연결해 115200 baud로 읽는다. 기존 점퍼 설정에서 VCP 경로를 확인하려면 [배선 안내](WIRING.md#2-nucleo-설정)를 참고한다.

진단 이미지는 `build/stm32-node1-temp-test.elf`처럼 보드별로 생성된다. 시스템 시험으로 돌아갈 때는 해당 보드에 `sh scripts/flash_stm32.sh 1`처럼 원래 이미지를 다시 올린다.
