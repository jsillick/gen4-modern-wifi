# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Jake Sillick
# Needs devkitARM and gbafix.
PREFIX := $(DEVKITARM)/bin/arm-none-eabi-
CFLAGS := -mcpu=arm7tdmi -mthumb -mthumb-interwork -O2 -std=gnu11 -Wall -Wextra -ffreestanding -fno-tree-loop-distribute-patterns
OUT    := ../../../build/fake_game

$(OUT).gba: main.c start.s linker.ld
	$(PREFIX)gcc $(CFLAGS) -nostartfiles -T linker.ld start.s main.c -lc -lgcc -o $(OUT).elf
	$(PREFIX)objcopy -O binary $(OUT).elf $@
	gbafix $@ "-tFAKE GAME" -cBPEE -m01
