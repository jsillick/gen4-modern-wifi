# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Jake Sillick
# Needs devkitARM and gbafix.
PREFIX := $(DEVKITARM)/bin/arm-none-eabi-
CFLAGS := -mcpu=arm7tdmi -mthumb -mthumb-interwork -O2 -std=gnu11 -Wall -Wextra -ffreestanding -fno-tree-loop-distribute-patterns
OUT    := ../../../build

all: $(OUT)/fake_game.gba $(OUT)/fake_rfu.gba

$(OUT)/fake_game.gba: main.c
$(OUT)/fake_rfu.gba: rfu.c
$(OUT)/%.gba: start.s linker.ld
	$(PREFIX)gcc $(CFLAGS) -nostartfiles -T linker.ld $(filter %.s %.c,$^) -lc -lgcc -o $(@:.gba=.elf)
	$(PREFIX)objcopy -O binary $(@:.gba=.elf) $@
	gbafix $@ "-t$(if $(findstring rfu,$(notdir $@)),FAKE RFU,FAKE GAME)" -cBPEE -m01
