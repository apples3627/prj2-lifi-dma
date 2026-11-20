NODE ?= 1
ROOT := ../..
CMSIS_INCLUDE ?= $(ROOT)/.deps/cmsis/include
OUT := $(ROOT)/build/stm32-node$(NODE)
# #1 has a single build (slide pot speed + KY-008 TX).
# TX_ON_INPUT=speed is accepted for old commands; the joystick/draw builds
# were removed with the joystick, temperature sensor and rotary encoder.
ifneq ($(filter 1 draw,$(TX_ON_INPUT)),)
$(error TX_ON_INPUT=$(TX_ON_INPUT) was removed with the joystick; build NODE=1 without it)
endif
# #2 brake module options (see docs/WIRING.md 6.4)
BRAKE_PULSES_90 ?= 50
BRAKE_DIR_INVERT ?= 0
BRAKE_COM_GND ?= 0
BRAKE_EN_FREE ?= 0
BRAKE_FULL_DECEL ?= 100
BRAKE_SELFTEST ?= 1
BRAKE_PULSE_US ?= 50
RX_MIN_CONTRAST ?= 150
DEFAULT_RATE ?= 2
TX_INTERVAL_MS ?= 0
BRAKE_FLAGS := -DBRAKE_PULSES_90=$(BRAKE_PULSES_90) -DBRAKE_DIR_INVERT=$(BRAKE_DIR_INVERT) -DBRAKE_COM_GND=$(BRAKE_COM_GND) -DBRAKE_EN_FREE=$(BRAKE_EN_FREE) -DBRAKE_FULL_DECEL=$(BRAKE_FULL_DECEL) -DBRAKE_SELFTEST=$(BRAKE_SELFTEST) -DBRAKE_PULSE_US=$(BRAKE_PULSE_US) -DP2_DEMOD_MIN_CONTRAST=$(RX_MIN_CONTRAST)u -DP2_DEFAULT_RATE=$(DEFAULT_RATE) -DTX_INTERVAL_MS=$(TX_INTERVAL_MS)
# The stamp file holds the last brake options so a change forces a rebuild.
BRAKE_STAMP := $(OUT).brake
BRAKE_OLD := $(shell cat $(BRAKE_STAMP) 2>/dev/null)
ifneq ($(BRAKE_OLD),$(BRAKE_FLAGS))
$(shell mkdir -p $(ROOT)/build && echo '$(BRAKE_FLAGS)' > $(BRAKE_STAMP))
endif
CC := arm-none-eabi-gcc
CFLAGS := -mcpu=cortex-m3 -mthumb -std=c11 -Os -g3 -ffreestanding -fno-builtin -ffunction-sections -fdata-sections -Wall -Wextra -Werror -DSTM32F103xB -DNODE=$(NODE) -I$(CMSIS_INCLUDE) -I../common -I../measurement
HEADERS := $(wildcard *.h ../common/*.h ../measurement/*.h $(CMSIS_INCLUDE)/*.h)
SOURCES := startup.c board.c main.c ../common/prj2_protocol.c ../common/prj2_metrics.c ../common/prj2_signal.c ../measurement/stm32f103_probe.c
.PHONY: all clean laser-test temp-test uart-test
all: $(OUT).bin
$(OUT).elf: $(SOURCES) $(HEADERS) $(BRAKE_STAMP) board.h linker.ld ../common/prj2_protocol.h ../common/prj2_signal.h ../common/prj2_twiddle.inc
	mkdir -p $(ROOT)/build
	$(CC) $(CFLAGS) $(BRAKE_FLAGS) -nostdlib -Wl,--gc-sections,-Map,$(OUT).map -Tlinker.ld $(SOURCES) -lgcc -o $@
	arm-none-eabi-size $@
$(OUT).bin: $(OUT).elf
	arm-none-eabi-objcopy -O binary $< $@
laser-test: $(ROOT)/build/stm32-node1-laser-test.bin
$(ROOT)/build/stm32-node1-laser-test.elf: laser_test.c linker.ld $(HEADERS)
	mkdir -p $(ROOT)/build
	$(CC) $(CFLAGS) -nostdlib -Wl,--gc-sections -Tlinker.ld laser_test.c -lgcc -o $@
	arm-none-eabi-size $@
$(ROOT)/build/stm32-node1-laser-test.bin: $(ROOT)/build/stm32-node1-laser-test.elf
	arm-none-eabi-objcopy -O binary $< $@
temp-test: $(OUT)-temp-test.bin
$(OUT)-temp-test.elf: temp_test.c linker.ld $(HEADERS)
	mkdir -p $(ROOT)/build
	$(CC) $(CFLAGS) -nostdlib -Wl,--gc-sections -Tlinker.ld temp_test.c -lgcc -o $@
	arm-none-eabi-size $@
$(OUT)-temp-test.bin: $(OUT)-temp-test.elf
	arm-none-eabi-objcopy -O binary $< $@
UART_TEST_PEER ?= $(NODE)
UART_TEST_BAUD ?= 1000000
UART_TEST_OUT := $(OUT)-uart-test-peer$(UART_TEST_PEER)-$(UART_TEST_BAUD)
uart-test: $(UART_TEST_OUT).bin
$(UART_TEST_OUT).elf: uart_test.c linker.ld $(HEADERS) ../common/prj2_protocol.c
	mkdir -p $(ROOT)/build
	$(CC) $(CFLAGS) -DUART_TEST_PEER=$(UART_TEST_PEER) -DUART_TEST_BAUD=$(UART_TEST_BAUD) \
		-nostdlib -Wl,--gc-sections -Tlinker.ld uart_test.c ../common/prj2_protocol.c -lgcc -o $@
	arm-none-eabi-size $@
$(UART_TEST_OUT).bin: $(UART_TEST_OUT).elf
	arm-none-eabi-objcopy -O binary $< $@
clean:
	rm -f $(OUT).elf $(OUT).bin $(OUT).map $(OUT)-temp-test.elf $(OUT)-temp-test.bin
