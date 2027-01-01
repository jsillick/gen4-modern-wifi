# SPDX-License-Identifier: GPL-3.0-or-later
# Modern Wi-Fi (WPA/WPA2) for Nintendo WFC of Pokémon Gen 4 DS games: a program on the ARM7 next to the game. One flat
# binary for each console, because it runs at a fixed address. Copy the files in build/bin to sd:/_nds/:
#  pokemon-modern-wifi-3ds.bin: Luma3DS puts it into the DS launcher of TwlBg. In the extra RAM that only the 3DS has,
#                            before nds-bootstrap's cache.
#  pokemon-modern-wifi-dsi.bin: nds-bootstrap and TWiLight Menu++'s cartridge launcher load it on the DSi, at the top of the
#                            memory that nds-bootstrap leaves to it.
#  pokemon-modern-wifi-gba.bin: For GBA games on the 3DS (gba/). Luma3DS puts it into AgbBg.
#
#   cmake -B build && cmake --build build && ctest --test-dir build --output-on-failure
#
# The binaries need devkitARM (cmake/devkitarm.cmake), the tests run on the PC with its own compiler.
cmake_minimum_required(VERSION 3.20)
project(pokemon_modern_wifi LANGUAGES C)
if(POLICY CMP0225)
	cmake_policy(SET CMP0225 NEW)
endif()
include(ExternalProject)

set(CORE_BIN_DIR "${CMAKE_BINARY_DIR}/bin")

function(add_core name address limit stack host)
	ExternalProject_Add(${name}
		SOURCE_DIR "${CMAKE_SOURCE_DIR}/core"
		BINARY_DIR "${CMAKE_BINARY_DIR}/${name}"
		CMAKE_ARGS "-DCMAKE_TOOLCHAIN_FILE=${CMAKE_SOURCE_DIR}/cmake/devkitarm.cmake" -DNAME=${name}
			-DADDRESS=${address} -DLIMIT=${limit} -DSTACK=${stack} "-DHOST_NAME=${host}" "-DOUT_DIR=${CORE_BIN_DIR}"
		INSTALL_COMMAND ""
		BUILD_ALWAYS ON)
endfunction()

add_core(pokemon-modern-wifi-3ds 0x0DFCC000 0x0DFE0000 0x0DFFE000 "Nintendo 3DS")
add_core(pokemon-modern-wifi-dsi 0x0CF98000 0x0CFCC000 0x0CFCC000 "Nintendo DSi")

# Option files (include/ds_wifi_module.h), each in its slot below the core: DSW_MODULE_SLOT(core, 0) for remote input.
function(add_module name address sources)
	ExternalProject_Add(${name}
		SOURCE_DIR "${CMAKE_SOURCE_DIR}/module"
		BINARY_DIR "${CMAKE_BINARY_DIR}/${name}"
		CMAKE_ARGS "-DCMAKE_TOOLCHAIN_FILE=${CMAKE_SOURCE_DIR}/cmake/devkitarm.cmake" -DNAME=${name}
			-DADDRESS=${address} "-DSOURCES=${sources}" "-DOUT_DIR=${CORE_BIN_DIR}"
		INSTALL_COMMAND ""
		BUILD_ALWAYS ON)
endfunction()

add_module(pokemon-modern-wifi-input-3ds 0x0DFAC000 input/input.c)
add_module(pokemon-modern-wifi-input-dsi 0x0CF78000 input/input.c)

# For GBA games on the 3DS. Luma3DS adds it to AgbBg, see include/gba_wifi.h.
option(POKEMON_WIFI_GBA_LOG "GBA games: Show and broadcast what they do with the Wireless Adapter, see gba/README.md" OFF)
ExternalProject_Add(pokemon-modern-wifi-gba
	SOURCE_DIR "${CMAKE_SOURCE_DIR}/gba"
	BINARY_DIR "${CMAKE_BINARY_DIR}/pokemon-modern-wifi-gba"
	CMAKE_ARGS "-DCMAKE_TOOLCHAIN_FILE=${CMAKE_SOURCE_DIR}/cmake/devkitarm.cmake" "-DOUT_DIR=${CORE_BIN_DIR}" "-DWIRELESS_LOG=${POKEMON_WIFI_GBA_LOG}"
	INSTALL_COMMAND ""
	BUILD_ALWAYS ON)

option(POKEMON_WIFI_TESTS "Build the tests (on the PC)" ON)
if(POKEMON_WIFI_TESTS)
	enable_testing()
	add_subdirectory(tests)
endif()
