# SPDX-License-Identifier: GPL-3.0-or-later
# pokemon-gen3-3ds-link.bin (include/gen3_link.h): the programs for Luma3DS and for open_agb_firm in one file. The top
# CMakeLists.txt builds it.
cmake_minimum_required(VERSION 3.20)
project(pokemon_gen3_3ds_link_programs C ASM)

set(NAME luma) # The program for Luma3DS, see include/gba_wifi.h
set(OUT_DIR "${CMAKE_BINARY_DIR}" CACHE PATH "Where the file goes")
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
list(PREPEND WIFI "${GBA}/wifi/main.c" "${GBA}/wifi/tmio.c" "${GBA}/wifi/start.s" "${GBA}/wifi/input_redirection.c")
add_executable(wifi ${WIFI})
add_binary(wifi "${ARM11};-mno-unaligned-access;-fPIE;-fvisibility=hidden" "${GBA}/wifi/linker.ld")
target_include_directories(wifi PRIVATE "${GBA}/include" "${ROOT}/include")
target_compile_options(wifi PRIVATE $<$<COMPILE_LANGUAGE:C>:-O2>)
target_compile_definitions(wifi PRIVATE $<$<COMPILE_LANGUAGE:C>:NDEBUG HOST_NAME="Nintendo 3DS">)
target_link_options(wifi PRIVATE -pie -Wl,--gc-sections,--no-dynamic-linker,-z,notext)
target_link_libraries(wifi PRIVATE c gcc) # Only memcpy() and similar from newlib. No startup code and no system.
add_custom_command(OUTPUT wifi.bin
	COMMAND ${CMAKE_COMMAND} "-DREADELF=${READELF}" "-DELF=$<TARGET_FILE:wifi>" -P "${GBA}/check_wifi.cmake"
	COMMAND ${CMAKE_OBJCOPY} -O binary --set-section-flags .bss=alloc,load,contents $<TARGET_FILE:wifi> wifi.bin
	DEPENDS wifi "${GBA}/check_wifi.cmake")

# What runs in AgbBg. It contains both.
set(FILES main.c game_link.c gen3_patch.c gen3_rfu.c gen3_tunnel.c message.c libc.c start.s svc.s wifi.s)
list(TRANSFORM FILES PREPEND "${GBA}/source/")
add_executable(${NAME} ${FILES} gen3_client.h)
add_binary(${NAME} "${ARM11};-mno-unaligned-access" "${GBA}/linker.ld")
target_include_directories(${NAME} PRIVATE "${GBA}/include" "${ROOT}/include" "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_options(${NAME} PRIVATE $<$<COMPILE_LANGUAGE:C>:-O2 -fno-tree-loop-distribute-patterns>)
option(WIRELESS_LOG "Show and broadcast what the games do with the Wireless Adapter" OFF)
target_compile_definitions(${NAME} PRIVATE $<$<COMPILE_LANGUAGE:C>:WIRELESS_LOG=$<BOOL:${WIRELESS_LOG}>>)
set_source_files_properties("${GBA}/source/wifi.s" PROPERTIES OBJECT_DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/wifi.bin"
	COMPILE_DEFINITIONS "WIFI_BIN=\"${CMAKE_CURRENT_BINARY_DIR}/wifi.bin\"")
target_link_options(${NAME} PRIVATE -Wl,--gc-sections -Wl,--no-warn-rwx-segments)
target_link_libraries(${NAME} PRIVATE gcc)
add_custom_command(OUTPUT ${NAME}.bin
	COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${NAME}> ${NAME}.bin
	DEPENDS ${NAME})

# The same for open_agb_firm (include/gba_wifi_oaf.h): One program that works at any address.
set(OAF oaf)
set(FILES game_link.c gen3_patch.c gen3_rfu.c gen3_tunnel.c)
list(TRANSFORM FILES PREPEND "${GBA}/source/")
add_executable(${OAF} "${GBA}/oaf/main.c" ${FILES} ${WIFI} gen3_client.h)
add_binary(${OAF} "${ARM11};-mno-unaligned-access;-fPIE;-fvisibility=hidden" "${GBA}/oaf/linker.ld")
target_include_directories(${OAF} PRIVATE "${GBA}/oaf/include" "${GBA}/include" "${ROOT}/include" "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_options(${OAF} PRIVATE $<$<COMPILE_LANGUAGE:C>:-O2 -fno-tree-loop-distribute-patterns>)
target_compile_definitions(${OAF} PRIVATE GWO $<$<COMPILE_LANGUAGE:C>:NDEBUG HOST_NAME="Nintendo 3DS" WIRELESS_LOG=$<BOOL:${WIRELESS_LOG}>>)
target_link_options(${OAF} PRIVATE -pie -Wl,--gc-sections,--no-dynamic-linker,-z,notext)
target_link_libraries(${OAF} PRIVATE c gcc)
add_custom_command(OUTPUT ${OAF}.bin
	COMMAND ${CMAKE_COMMAND} "-DREADELF=${READELF}" "-DELF=$<TARGET_FILE:${OAF}>" -DCODE_END=__code_end__ -P "${GBA}/check_wifi.cmake"
	COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${OAF}> ${OAF}.bin
	DEPENDS ${OAF} "${GBA}/check_wifi.cmake")

# Both in one file, so that there is only one to copy to the SD card.
add_executable(link "${GBA}/link.s")
add_binary(link "-march=armv5t" "${GBA}/link.ld")
set_source_files_properties("${GBA}/link.s" PROPERTIES OBJECT_DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/${NAME}.bin;${CMAKE_CURRENT_BINARY_DIR}/${OAF}.bin"
	COMPILE_DEFINITIONS "LUMA_BIN=\"${CMAKE_CURRENT_BINARY_DIR}/${NAME}.bin\";OAF_BIN=\"${CMAKE_CURRENT_BINARY_DIR}/${OAF}.bin\"")
add_custom_command(TARGET link POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E make_directory "${OUT_DIR}"
	COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:link> "${OUT_DIR}/pokemon-gen3-3ds-link.bin")
