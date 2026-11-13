# Laser가 켜지지 않을 때

## 현재 본 프로그램의 조건

#1의 D12=PA6=CN10-13은 광 출력 핀이 맞다. 그러나 #1은 TX_REFERENCE를 #3에 보내고 대응 CREDIT_ACK를 받은 후에만 `optical_start()`를 호출한다. 응답이 없으면300ms 간격으로 재시도하고 약1.2초 뒤 pause한다. 따라서 Laser/Flame/Joystick만 연결하고 #3 UART를 연결하지 않았다면 광 출력이 시작되지 않는다.

본 프로그램으로 시험할 때는 #1 PA9(D8)→#3 PA3(D0), #3 PA2(D1)→#1 PA10(D2), 공통GND가 필요하다. #3의 USART2/ST-LINK solder bridge 설정도 `WIRING.md`대로 적용한다. 응답 대기로 pause된 #1은 배선을 연결한 뒤 reset하거나 전체 PC 제어 절차로 재시작한다.

## 배선 확인

`S→D12, +→5V, −→GND`라고 연결했다면,5V는 **전원 핀**이며 디지털 D5와 다르다. 다만 S/+/- 표기만으로 모듈 내부 driver 유무나 S가 논리 입력인지 전류 공급 단자인지 단정할 수 없다. 모듈의 모델/회로가 확인되기 전에는 PA6을 레이저의 전원 공급으로 사용하지 않는다. 광원 driver 연결은 `WIRING.md`의 조건을 따른다.

## #1만 사용하는 출력 진단

본 프로그램과 별개의 진단 이미지다. Laser/Flame/Joystick·UART·#3·Uno·PC 대시보드가 없어도 PA6 출력을 확인할 수 있다. 내부 HSI8MHz를 사용하므로 ST-LINK의 외부8MHz clock 연결 문제도 우회한다.

```sh
make -C firmware/stm32 laser-test
```

생성물: `build/stm32-node1-laser-test.elf` 및 `.bin`. #1에만 업로드한다. STM32CubeProgrammer에서 ELF를 선택하거나 BIN을0x08000000에 기록한다. OpenOCD는 #1만 연결한 상태에서:

```sh
openocd -f interface/stlink.cfg -f target/stm32f1x.cfg \
  -c 'program build/stm32-node1-laser-test.elf verify reset exit'
```

1. 먼저 레이저 S선을 D12에서 분리한다.
2. #1에 진단 이미지를 올리면 LD2가0.5초 간격으로 켜졌다 꺼진다.
3. B1을 한 번 놓은 뒤 누르고 있는 동안에만 D12가0/약3.3V로0.5초마다 바뀐다. 놓으면 LOW다. 멀티미터의 응답이 느리면 중간값처럼 보일 수 있으므로 범위/파형도 확인한다.
4. LD2도 동작하지 않으면 이미지/업로드 대상/전원을 먼저 확인한다.
5. LD2는 동작하지만 D12가 바뀌지 않으면 B1·핀 위치·접지를 확인한다.
6. D12가 정상적으로 바뀌면 MCU 출력은 확인된 것이다. 모듈 전원·S의 실제 회로·3.3V 제어 호환성·driver를 확인한 뒤 광원 시험으로 진행한다.

이 테스트는 Li-Fi 송수신이나 BER 시험을 하지 않는다. 점검 후에는 원래 `stm32-node1.elf`를 다시 올린다. 진단 이미지의 빌드/링크만 확인했으며 실제 보드에는 업로드하지 않았다.
