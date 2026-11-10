MCU := atmega328p
F_CPU := 16000000UL
CC := avr-gcc
OBJCOPY := avr-objcopy
SIZE := avr-size
CFLAGS := -mmcu=$(MCU) -DF_CPU=$(F_CPU) -std=gnu11 -Os -Wall -Wextra -Werror -ffunction-sections -fdata-sections
COMMON := ../common/prj2_protocol.c
BUILD := ../../build

.PHONY: all clean upload
all: $(BUILD)/uno.hex

$(BUILD):
	mkdir -p $@

$(BUILD)/uno.elf: main.c $(COMMON) ../common/prj2_protocol.h | $(BUILD)
	$(CC) $(CFLAGS) -Wl,--gc-sections,-Map,$(BUILD)/uno.map -mmcu=$(MCU) -o $@ main.c $(COMMON)
	$(SIZE) -C --mcu=$(MCU) $@

$(BUILD)/uno.hex: $(BUILD)/uno.elf
	$(OBJCOPY) -O ihex -R .eeprom $< $@

# Example: make upload PORT=/dev/ttyACM0
upload: $(BUILD)/uno.hex
	@test -n "$(PORT)" || (echo "Set PORT=/dev/ttyACM0"; exit 2)
	avrdude -p $(MCU) -c arduino -b 115200 -P $(PORT) -U flash:w:$<:i

clean:
	rm -f $(BUILD)/uno.elf $(BUILD)/uno.hex $(BUILD)/uno.map
