# SPDX-License-Identifier: GPL-3.0-or-later
# The program for GBA games on the 3DS: gen4-modern-wifi-gba.bin (include/gba_wifi.h). The top CMakeLists.txt builds it.
cmake_minimum_required(VERSION 3.20)
project(gen4_modern_wifi_gba C ASM)

set(NAME gen4-modern-wifi-gba)
set(OUT_DIR "${CMAKE_BINARY_DIR}" CACHE PATH "Where the binary goes")
get_filename_component(ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(GBA "${CMAKE_CURRENT_SOURCE_DIR}")
string(REPLACE objcopy readelf READELF "${CMAKE_OBJCOPY}")

set(C_FLAGS -g -std=gnu11 -Wall -Wextra -Werror -ffreestanding -fomit-frame-pointer -ffunction-sections -fdata-sections)
# Unaligned accesses are not enabled in the AGB_FIRM kernel. ARMv5T is the newest version without instructions that need
# 8 byte alignment in this mode (ldrd, strd), which the compiler also uses for pairs of 32 bit values.
set(ARM11 -march=armv5t -marm -mfloat-abi=soft -mtp=soft)

function(add_binary target flags linker)
	set_target_properties(${target} PROPERTIES SUFFIX ".elf")
	target_compile_options(${target} PRIVATE ${flags} $<$<COMPILE_LANGUAGE:C>:${C_FLAGS}>
		$<$<COMPILE_LANGUAGE:ASM>:-x assembler-with-cpp>)
	target_link_options(${target} PRIVATE ${flags} -g -nostdlib -T "${linker}" -Wl,-Map,${target}.map)
	set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${linker}")
endfunction()

# The code for the Pokemon games. It runs on the GBA's processor.
add_executable(game "${GBA}/game/start.s" "${GBA}/game/client.c")
add_binary(game "-mcpu=arm7tdmi;-mthumb;-mthumb-interwork" "${GBA}/game/linker.ld")
target_include_directories(game PRIVATE "${GBA}/include")
target_compile_options(game PRIVATE $<$<COMPILE_LANGUAGE:C>:-Os -fno-function-sections -fno-data-sections -fno-tree-loop-distribute-patterns>)
target_link_libraries(game PRIVATE gcc)
add_custom_command(OUTPUT gen3_client.h
	COMMAND ${CMAKE_OBJCOPY} -O binary -j .all $<TARGET_FILE:game> gen3_client.bin
	COMMAND ${CMAKE_COMMAND} -DIN=gen3_client.bin -DOUT=gen3_client.h -DNAME=gen3_client_bin -P "${GBA}/bin2h.cmake"
	DEPENDS game "${GBA}/bin2h.cmake")

# The Wi-Fi code. It works at any address.
set(WIFI ar6k_boot ar6k_htc ar6k_sdio ar6k_wmi net wifi wpa wpa_crypto)
list(TRANSFORM WIFI PREPEND "${ROOT}/source/wifi/")
list(TRANSFORM WIFI APPEND ".c")
add_executable(wifi "${GBA}/wifi/main.c" "${GBA}/wifi/tmio.c" "${GBA}/wifi/start.s" "${GBA}/wifi/input_redirection.c" ${WIFI})
add_binary(wifi "${ARM11};-mno-unaligned-access;-fPIE;-fvisibility=hidden" "${GBA}/wifi/linker.ld")
target_include_directories(wifi PRIVATE "${GBA}/include" "${ROOT}/include")
target_compile_options(wifi PRIVATE $<$<COMPILE_LANGUAGE:C>:-O2>)
target_compile_definitions(wifi PRIVATE __ARM11__ $<$<COMPILE_LANGUAGE:C>:NDEBUG HOST_NAME="Nintendo 3DS">)
target_link_options(wifi PRIVATE -pie -Wl,--gc-sections,--no-dynamic-linker,-z,notext)
target_link_libraries(wifi PRIVATE c gcc) # Only memcpy() and similar from newlib. No startup code and no system.
add_custom_command(OUTPUT wifi.bin
	COMMAND ${CMAKE_COMMAND} "-DREADELF=${READELF}" "-DELF=$<TARGET_FILE:wifi>" -P "${GBA}/check_wifi.cmake"
	COMMAND ${CMAKE_OBJCOPY} -O binary --set-section-flags .bss=alloc,load,contents $<TARGET_FILE:wifi> wifi.bin
	DEPENDS wifi "${GBA}/check_wifi.cmake")

# What runs in AgbBg. It contains both.
set(FILES main.c game_link.c gen3_patch.c gen3_tunnel.c message.c radio_link.c libc.c start.s svc.s wifi.s)
list(TRANSFORM FILES PREPEND "${GBA}/source/")
list(APPEND FILES "${GBA}/radio/ds_radio.c")
add_executable(${NAME} ${FILES} gen3_client.h)
add_binary(${NAME} "${ARM11};-mno-unaligned-access" "${GBA}/linker.ld")
target_include_directories(${NAME} PRIVATE "${GBA}/include" "${ROOT}/include" "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_options(${NAME} PRIVATE $<$<COMPILE_LANGUAGE:C>:-O2 -fno-tree-loop-distribute-patterns>)
set_source_files_properties("${GBA}/source/wifi.s" PROPERTIES OBJECT_DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/wifi.bin"
	COMPILE_DEFINITIONS "WIFI_BIN=\"${CMAKE_CURRENT_BINARY_DIR}/wifi.bin\"")
target_link_options(${NAME} PRIVATE -Wl,--gc-sections -Wl,--no-warn-rwx-segments)
target_link_libraries(${NAME} PRIVATE gcc)

# A test for the radio of the DS that runs instead of everything else. Shows its results on the bottom screen.
add_executable(ds-radio-test ${FILES} gen3_client.h "${GBA}/radio/test.c")
add_binary(ds-radio-test "${ARM11};-mno-unaligned-access" "${GBA}/linker.ld")
target_include_directories(ds-radio-test PRIVATE "${GBA}/include" "${ROOT}/include" "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_options(ds-radio-test PRIVATE $<$<COMPILE_LANGUAGE:C>:-O2 -fno-tree-loop-distribute-patterns -Wno-unused-function>)
target_compile_definitions(ds-radio-test PRIVATE DS_RADIO_TEST)
target_link_options(ds-radio-test PRIVATE -Wl,--gc-sections -Wl,--no-warn-rwx-segments)
target_link_libraries(ds-radio-test PRIVATE gcc)
add_custom_command(TARGET ds-radio-test POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E make_directory "${OUT_DIR}"
	COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:ds-radio-test> "${OUT_DIR}/ds-radio-test.bin")

add_custom_command(TARGET ${NAME} POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E make_directory "${OUT_DIR}"
	COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${NAME}> "${OUT_DIR}/${NAME}.bin")
