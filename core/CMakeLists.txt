# SPDX-License-Identifier: GPL-3.0-or-later
# One build of the core: a flat binary for a fixed address. The top CMakeLists.txt builds one for each console.
cmake_minimum_required(VERSION 3.20)
project(pokemon_modern_wifi_core C ASM)

set(NAME "" CACHE STRING "Name of the binary")
set(ADDRESS "" CACHE STRING "Where it runs. It can't be moved later.")
set(LIMIT "" CACHE STRING "End of the memory it may use")
set(STACK "" CACHE STRING "Stack when started without nds-bootstrap (launcher.s)")
set(HOST_NAME "" CACHE STRING "DHCP host name, the same as the system's")
set(OUT_DIR "${CMAKE_BINARY_DIR}" CACHE PATH "Where the binary goes")

get_filename_component(ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(ARM7 -mcpu=arm7tdmi -mthumb -mthumb-interwork)

# The same order as before, so the binary doesn't change.
set(FILES
	arm7/host.c arm7/launcher.c arm7/launcher.s arm7/main.c arm7/tmio.c arm7/start.s
	wifi/ar6k_boot.c wifi/ar6k_htc.c wifi/ar6k_sdio.c wifi/ar6k_wmi.c wifi/net.c wifi/wifi.c wifi/wpa.c wifi/wpa_crypto.c
	wifi/game_net.c arm7/game_wm.c arm7/game_nvram.c arm7/game_nvram_stack.s arm7/modules.c)
list(TRANSFORM FILES PREPEND "${ROOT}/source/")

add_executable(${NAME} ${FILES})
set_target_properties(${NAME} PROPERTIES SUFFIX ".elf")
target_include_directories(${NAME} PRIVATE "${ROOT}/include" "${ROOT}/source")
target_compile_options(${NAME} PRIVATE ${ARM7}
	$<$<COMPILE_LANGUAGE:C>:-g -O2 -std=gnu11 -Wall -Wextra -Werror -ffreestanding -fomit-frame-pointer -ffunction-sections -fdata-sections>
	$<$<COMPILE_LANGUAGE:ASM>:-x assembler-with-cpp>)
target_compile_definitions(${NAME} PRIVATE
	$<$<COMPILE_LANGUAGE:C>:NDEBUG HOST_NAME="${HOST_NAME}">
	$<$<COMPILE_LANGUAGE:ASM>:STACK=${STACK}>)
# No startup code and no system, only memcpy() and similar from newlib.
target_link_options(${NAME} PRIVATE ${ARM7} -g -nostdlib -Wl,--gc-sections -T "${ROOT}/linker_arm7.ld"
	-Wl,--defsym=__run_start__=${ADDRESS} -Wl,--defsym=__run_limit__=${LIMIT} -Wl,-Map,${NAME}.map)
target_link_libraries(${NAME} PRIVATE c gcc)
set_property(TARGET ${NAME} APPEND PROPERTY LINK_DEPENDS "${ROOT}/linker_arm7.ld")

add_custom_command(TARGET ${NAME} POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E make_directory "${OUT_DIR}"
	COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${NAME}> "${OUT_DIR}/${NAME}.bin")
