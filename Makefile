# SPDX-License-Identifier: GPL-3.0-or-later
# Modern Wi-Fi (WPA/WPA2) for Nintendo WFC of DS games: a program on the ARM7 next to the game. One flat binary for
# each console, because it runs at a fixed address. Copy the files in bin/ to sd:/_nds/:
#  gen4-modern-wifi-3ds.bin: Luma3DS puts it into the DS launcher of TwlBg. In the extra RAM that only the 3DS has, before
#           nds-bootstrap's cache.
#  gen4-modern-wifi-dsi.bin: nds-bootstrap and TWiLight Menu++'s cartridge launcher load it on the DSi, at the top of the memory that
#           nds-bootstrap leaves to it.
.PHONY: all clean 3ds dsi

all: 3ds dsi

3ds:
	@$(MAKE) --no-print-directory -f core.mk NAME=gen4-modern-wifi-3ds BUILD=build/3ds ADDRESS=0x0DFCC000 LIMIT=0x0DFE0000 \
		STACK=0x0DFFE000 HOST_NAME="Nintendo 3DS"

dsi:
	@$(MAKE) --no-print-directory -f core.mk NAME=gen4-modern-wifi-dsi BUILD=build/dsi ADDRESS=0x0CF98000 LIMIT=0x0CFCC000 \
		STACK=0x0CFCC000 HOST_NAME="Nintendo DSi"

clean:
	@rm -rf build bin
