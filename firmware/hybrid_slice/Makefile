CROSS ?= aarch64-linux-gnu-
CC := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy

BUILD_DIR ?= build

CFLAGS := -ffreestanding -nostdlib -mgeneral-regs-only -O2 -Wall -Wextra
LDFLAGS := -Wl,--build-id=none

all: $(BUILD_DIR)/fw.bin

$(BUILD_DIR)/fw.elf: start.S slice.c linker.ld
	@mkdir -p $(BUILD_DIR)
	$(CC) $(CFLAGS) -T linker.ld start.S slice.c -o $@ $(LDFLAGS)

$(BUILD_DIR)/fw.bin: $(BUILD_DIR)/fw.elf
	$(OBJCOPY) -O binary $< $@

clean:
	rm -rf $(BUILD_DIR)

.PHONY: all clean
