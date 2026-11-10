# Uno gateway 구현

`firmware/uno/main.c`는 ATmega328P16MHz의 레지스터만 사용한다. avr-libc의 디바이스 정의/ISR/atomic 매크로와 compiler runtime은 사용하지만 Arduino core는 링크하지 않는다.

- USART0: U2X0=1, UBRR0=3,8N1,500kbaud. PC 전용.
- TX ring512B, RX ring64B.16bit TX index는 atomic 접근한다. 완전한 프레임 공간을 확인하고 한 번에 commit한다.
- SPI slave mode0: PB2 SS, PB3 MOSI, PB4 MISO, PB5 SCK. PD2는 READY.
-128B RX/TX cell,128B 보류 command cell. READY high 전에 전체 수신/전송 공간을 예약하고 SPDR byte0을 준비한다.
- SS falling에서 READY low. SPI_STC에서 byte 저장·다음 SPDR만 처리한다. SS rising이 마지막 SPI IRQ보다 먼저 처리되면 pending SPIF를 먼저 읽는다.
- Timer0 overflow 약1.024ms. 약40ms 중단된 cell을 감지하고 재동기화한다.
- USART UDRE는 비차단 송신, RX는 status→UDR 순서로 오류를 확인한다. GPIO·타이머·SPI·USART 모두 레지스터 직접 접근이다.

**STM32는 byte 시작 간격40µs로 전송해야 한다.** SCK562.5kHz 자체만 맞추고 bytes를 연속 DMA로 내보내면 Uno의 single-buffered SPI 송신기가 다음 MISO byte를 준비하지 못한다. #3의 TIM3_UP DMA pacing이 이 조건을 만든다. SPI ISR과 다른 ISR의 지연을 고려한 여유를 두었지만 실물 logic analyzer로 SPDR 준비/SCK 간격을 확인해야 한다.

STM32 telemetry는 이미 COBS/CRC16으로 frame화되어 있으므로 Uno는 delimiter/128B 경계를 유지해 원래 bytes를 PC로 전달한다. **telemetry CRC의 최종 검증은 PC**가 담당한다. Uno가 불필요하게 decode/re-encode하지 않아 AVR 처리 여유를 확보한다. PC→STM32 CONTROL은 Uno에서 COBS/CRC/길이/type를 확인하고 한 개 command cell에 넣는다. command는 한 cell에 한 번만 보내며 host는 APPLIED ACK를 기다리고 같은 ID로 재전송한다.

source4 HELLO와 오류는 같은 PC UART에 통합한다. HELLO는약1초 주기다. PC 정체/USB bridge 손실은 USART0에 하드웨어 RTS/CTS가 없으므로 완전하게 감지할 수 없다. PC의 CRC/seq 및 frame 불완전 검출도 함께 사용한다.

현재 링크 결과: Flash 약3.0KB, 정적 SRAM1246B. 남은 약802B가 stack/ISR 여유다. encode의126B scratch와 status의128B wire 배열이 있으므로 ISR에서 encode나 printf를 호출하지 않는다. 실제 SRAM/stack high-water와 장시간 데이터 전송은 실물 시험 대상이다.

```sh
make -C firmware/uno
make -C firmware/uno upload PORT=/dev/cu.usbmodemXXXX
```

출력은루트 `build/uno.elf`, `uno.hex`, `uno.map`. Uno bootloader 업로드115200과 실행500000 baud를 혼동하지 않는다.

근거: [Microchip ATmega328P datasheet, SPI buffering](https://ww1.microchip.com/downloads/en/DeviceDoc/Atmel-7810-Automotive-Microcontrollers-ATmega328P_Datasheet.pdf), SPI chapter.
