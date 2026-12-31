# SPDX-License-Identifier: GPL-3.0-or-later
# The emulator and the DS test program for check.py, which builds this. Not part of the normal build.
cmake_minimum_required(VERSION 3.20)
project(emulator_tests LANGUAGES C CXX)
include(ExternalProject)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_package(Threads REQUIRED)
if(NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_CXX_STANDARD 20)
get_filename_component(ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)

# melonDS as it is, at the version we tested. Only its core library.
set(MELONDS "${CMAKE_BINARY_DIR}/melonDS" CACHE PATH "Where melonDS's source is or gets downloaded to")
set(MELONDS_BUILD "${CMAKE_BINARY_DIR}/melonDS-build")
set(MELONDS_LIBS "${MELONDS_BUILD}/src/libcore.a" "${MELONDS_BUILD}/src/teakra/src/libteakra.a")
ExternalProject_Add(melonds
	GIT_REPOSITORY https://github.com/melonDS-emu/melonDS.git
	GIT_TAG 068ef39083b4983819ee4ee25c748ff4be59f049
	UPDATE_DISCONNECTED ON
	SOURCE_DIR "${MELONDS}"
	BINARY_DIR "${MELONDS_BUILD}"
	CMAKE_ARGS -DCMAKE_BUILD_TYPE=Release -DBUILD_QT_SDL=OFF -DENABLE_OGLRENDERER=OFF -DENABLE_GDBSTUB=OFF -DENABLE_LTO_RELEASE=OFF
	BUILD_BYPRODUCTS ${MELONDS_LIBS}
	INSTALL_COMMAND "")

# The simulated chip and router of the PC tests, for each emulated console.
set(GEN "${CMAKE_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${GEN}")
add_custom_command(OUTPUT "${GEN}/sim_chip.inc"
	COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/emu/make_chip.py" "${ROOT}/tests/sim.c" "${GEN}/sim_chip.inc"
	DEPENDS "${ROOT}/tests/sim.c" emu/make_chip.py VERBATIM)
# Alone, because include/ has a types.h like melonDS.
configure_file("${ROOT}/include/ds_wifi.h" "${GEN}/ds_wifi.h" COPYONLY)

add_library(crypto STATIC "${ROOT}/source/wifi/wpa_crypto.c")
target_include_directories(crypto PRIVATE "${ROOT}/include")
target_compile_options(crypto PRIVATE -w)

# Before melonDS's library, so our DSi_NWifi replaces its own one.
add_executable(emu emu/main.cpp emu/platform.cpp emu/chip.cpp emu/relay.cpp "${GEN}/sim_chip.inc" "${CMAKE_BINARY_DIR}/LocalMP.cpp")
file(WRITE "${CMAKE_BINARY_DIR}/LocalMP.cpp.in" "#include \"net/LocalMP.cpp\"\n")
configure_file("${CMAKE_BINARY_DIR}/LocalMP.cpp.in" "${CMAKE_BINARY_DIR}/LocalMP.cpp" COPYONLY)
add_dependencies(emu melonds)
target_include_directories(emu PRIVATE "${MELONDS}/src" "${MELONDS_BUILD}/src" "${GEN}")
target_compile_definitions(emu PRIVATE JIT_ENABLED)
target_compile_options(emu PRIVATE -fwrapv)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang") # macOS
	set(CHIP_OPTIONS "-Wno-c++11-narrowing;-w")
else()
	set(CHIP_OPTIONS "-fpermissive;-w")
	target_compile_options(emu PRIVATE -fno-lifetime-dse) # Otherwise GCC drops the memset() in zeroed.h.
endif()
set_source_files_properties(emu/chip.cpp PROPERTIES COMPILE_OPTIONS "${CHIP_OPTIONS}")
target_link_libraries(emu PRIVATE crypto ${MELONDS_LIBS} Threads::Threads)

# Our own DS program, which stands in for a game.
if(DEFINED ENV{DEVKITARM})
	set(DEVKITARM "$ENV{DEVKITARM}")
else()
	set(DEVKITARM /opt/devkitpro/devkitARM)
endif()
set(ARM_FLAGS -O2 -std=gnu11 -Wall -ffreestanding -nostdlib -fno-tree-loop-distribute-patterns "-I${GEN}")
set(P "${CMAKE_CURRENT_SOURCE_DIR}/program")
set(CC "${DEVKITARM}/bin/arm-none-eabi-gcc")
set(OBJCOPY "${DEVKITARM}/bin/arm-none-eabi-objcopy")
add_custom_command(OUTPUT program.nds
	COMMAND "${CC}" ${ARM_FLAGS} -mcpu=arm946e-s -marm "${P}/arm9.c" "-Wl,-T,${P}/arm9.ld" -o arm9.elf
	COMMAND "${CC}" ${ARM_FLAGS} -mcpu=arm7tdmi -mthumb -mthumb-interwork "${P}/arm7.s" "${P}/arm7.c" "-Wl,-T,${P}/arm7.ld" -lgcc -o arm7.elf
	COMMAND "${OBJCOPY}" -O binary arm9.elf arm9.bin
	COMMAND "${OBJCOPY}" -O binary arm7.elf arm7.bin
	COMMAND Python3::Interpreter "${P}/make_nds.py" arm9.bin arm7.bin program.nds
	DEPENDS program/arm9.c program/arm9.ld program/arm7.c program/arm7.s program/arm7.ld program/shared.h program/make_nds.py
		"${ROOT}/include/ds_wifi.h" VERBATIM)
add_custom_target(program ALL DEPENDS program.nds)
