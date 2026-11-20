NODE ?= 1
ROOT := ../..
CMSIS_INCLUDE ?= $(ROOT)/.deps/cmsis/include
OUT := $(ROOT)/build/stm32-node$(NODE)
ifeq ($(TX_ON_INPUT),1)
ifneq ($(NODE),1)
$(error TX_ON_INPUT=1 requires NODE=1)
endif
OUT := $(OUT)-input-tx
TX_FLAGS := -DPRJ2_TX_ON_INPUT=1
else ifeq ($(TX_ON_INPUT),speed)
ifneq ($(NODE),1)
$(error TX_ON_INPUT=speed requires NODE=1)
endif
OUT := $(OUT)-speed-tx
TX_FLAGS := -DPRJ2_TX_ON_INPUT=1 -DPRJ2_TX_SPEED=1
else ifeq ($(TX_ON_INPUT),draw)
ifneq ($(NODE),1)
$(error TX_ON_INPUT=draw requires NODE=1)
endif
OUT := $(OUT)-draw-tx
TX_FLAGS := -DPRJ2_TX_ON_INPUT=1 -DPRJ2_TX_DRAW=1
endif
CC := arm-none-eabi-gcc
CFLAGS := -mcpu=cortex-m3 -mthumb -std=c11 -Os -g3 -ffreestanding -fno-builtin -ffunction-sections -fdata-sections -Wall -Wextra -Werror -DSTM32F103xB -DNODE=$(NODE) -I$(CMSIS_INCLUDE) -I../common -I../measurement
HEADERS := $(wildcard *.h ../common/*.h ../measurement/*.h $(CMSIS_INCLUDE)/*.h)
SOURCES := startup.c board.c main.c ../common/prj2_protocol.c ../common/prj2_metrics.c ../common/prj2_signal.c ../measurement/stm32f103_probe.c
.PHONY: all clean laser-test temp-test uart-test
all: $(OUT).bin
$(OUT).elf: $(SOURCES) $(HEADERS) board.h linker.ld ../common/prj2_protocol.h ../common/prj2_signal.h ../common/prj2_twiddle.inc
	mkdir -p $(ROOT)/build
	$(CC) $(CFLAGS) $(TX_FLAGS) -nostdlib -Wl,--gc-sections,-Map,$(OUT).map -Tlinker.ld $(SOURCES) -lgcc -o $@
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
