# SPDX-License-Identifier: GPL-3.0-or-later
# The link cable and the Wireless Adapter of the Gen 3 Pokémon games over Wi-Fi, for the 3DS. Makes build/bin/pokemon-gen3-3ds-link.bin
# for sd:/_nds/, which Luma3DS and open_agb_firm read.
#
#   cmake -B build && cmake --build build && ctest --test-dir build --output-on-failure
#
# The programs need devkitARM (cmake/devkitarm.cmake), the tests run on the PC with its own compiler.
cmake_minimum_required(VERSION 3.20)
project(pokemon_gen3_3ds_link LANGUAGES C)
if(POLICY CMP0225)
	cmake_policy(SET CMP0225 NEW)
endif()
include(ExternalProject)

option(GEN3_LINK_LOG "Show and broadcast what the games do with the Wireless Adapter, see gba/README.md" OFF)
set(PROGRAMS_DIR "${CMAKE_BINARY_DIR}/programs")
ExternalProject_Add(programs
	SOURCE_DIR "${CMAKE_SOURCE_DIR}/gba"
	BINARY_DIR "${PROGRAMS_DIR}"
	CMAKE_ARGS "-DCMAKE_TOOLCHAIN_FILE=${CMAKE_SOURCE_DIR}/cmake/devkitarm.cmake" "-DOUT_DIR=${CMAKE_BINARY_DIR}/bin" "-DWIRELESS_LOG=${GEN3_LINK_LOG}"
	INSTALL_COMMAND ""
	BUILD_ALWAYS ON)

option(GEN3_LINK_TESTS "Build the tests (on the PC)" ON)
if(GEN3_LINK_TESTS)
	enable_testing()
	add_subdirectory(tests)
endif()
