# SPDX-License-Identifier: GPL-3.0-or-later
# Tests on the PC, built from the top CMakeLists.txt.
cmake_minimum_required(VERSION 3.20)
project(gen3_link_tests LANGUAGES C CXX)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
enable_testing()

get_filename_component(ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
if(NOT PROGRAMS_DIR)
	set(PROGRAMS_DIR "${ROOT}/build/programs")
endif()
set(LINK_BIN "${PROGRAMS_DIR}/../bin/pokemon-gen3-3ds-link.bin")
set(INC "${CMAKE_CURRENT_BINARY_DIR}")
set(WIFI ar6k_boot ar6k_htc ar6k_wmi net wifi wpa wpa_crypto)
list(TRANSFORM WIFI PREPEND "${ROOT}/source/wifi/")
list(TRANSFORM WIFI APPEND ".c")

function(add_test_program name)
	add_executable(${name} ${ARGN})
	set_target_properties(${name} PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)
	target_include_directories(${name} PRIVATE "${INC}")
	# The same for all build types: The checks use assert() and the sanitizers need symbols for line numbers.
	target_compile_options(${name} PRIVATE -g -O1 -UNDEBUG -w)
	target_compile_definitions(${name} PRIVATE IO_MAP=0x400000000000ull "HOST_NAME=\"Nintendo 3DS\"") # See pc.h
	if(APPLE)
		target_compile_definitions(${name} PRIVATE _XOPEN_SOURCE=700 _DARWIN_C_SOURCE) # For ucontext.h
	endif()
endfunction()

function(sanitize name)
	target_compile_options(${name} PRIVATE ${ARGN} -fno-sanitize=alignment)
	target_link_options(${name} PRIVATE ${ARGN})
endfunction()

function(extract output input)
	add_custom_command(OUTPUT "${INC}/${output}"
		COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/extract.py" "${input}" "${INC}/${output}" ${ARGN}
		DEPENDS "${input}" "${CMAKE_CURRENT_SOURCE_DIR}/extract.py"
		VERBATIM
	)
endfunction()

# The Wi-Fi code against a simulated chip and router.
list(APPEND WIFI "${ROOT}/source/wifi/ar6k_sdio.c")
add_test_program(sim sim.c ${WIFI})

# When it connects again, remote input and packets for the other console.
add_test_program(gba_host_test gba_host_test.c "${ROOT}/gba/wifi/input_redirection.c")
# The link cable of GBA games between 2 consoles with a bad network. gba/pc has a test with real games.
add_test_program(gba_tunnel_test "${ROOT}/gba/pc/tunnel_test.c" "${ROOT}/gba/source/gen3_tunnel.c" "${ROOT}/gba/source/gen3_rfu.c")
add_test_program(gba_rfu_test "${ROOT}/gba/pc/rfu_test.c" "${ROOT}/gba/source/gen3_rfu.c")
foreach(name gba_host_test gba_tunnel_test gba_rfu_test)
	target_include_directories(${name} PRIVATE "${ROOT}/gba/include")
endforeach()

# The program for open_agb_firm: the buttons, and the space behind the game.
add_test_program(gba_oaf_test gba_oaf_test.c "${ROOT}/gba/source/game_link.c" "${ROOT}/gba/source/gen3_tunnel.c" "${ROOT}/gba/source/gen3_rfu.c")
target_include_directories(gba_oaf_test PRIVATE gba_oaf "${ROOT}/gba/include" "${ROOT}/include")

foreach(name sim gba_host_test gba_tunnel_test gba_rfu_test)
	target_include_directories(${name} PRIVATE "${ROOT}/include" "${ROOT}/source")
endforeach()
foreach(name sim gba_tunnel_test gba_rfu_test gba_oaf_test)
	sanitize(${name} -fsanitize=address,undefined)
endforeach()
sanitize(gba_host_test -fsanitize=undefined)

add_test(NAME wifi_byte_writes COMMAND sim bytes)
add_test(NAME wifi_single_blocks COMMAND sim single) # Falls back to writing byte by byte.
# Other security of the router: WPA1 with TKIP or AES, WPA2 with TKIP, WPA2 and WPA1 at the same time. Untested on a console.
foreach(mode wpa2 wpa1 wpa1_aes wpa2_tkip mixed peer)
	add_test(NAME wifi_${mode} COMMAND sim ${mode})
endforeach()
add_test(NAME gba_host COMMAND gba_host_test)
add_test(NAME gba_host_no_networks COMMAND gba_host_test config)
add_test(NAME gba_host_no_firmware COMMAND gba_host_test fw)
add_test(NAME gba_oaf COMMAND gba_oaf_test)
add_test(NAME gba_tunnel COMMAND gba_tunnel_test)
add_test(NAME gba_rfu COMMAND gba_rfu_test)
# The finished programs.
add_test(NAME gba_header COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/gba_header_test.py"
	"${PROGRAMS_DIR}/luma.bin" "${ROOT}/include")
add_test(NAME gba_oaf_header COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/gba_oaf_header_test.py"
	"${PROGRAMS_DIR}/oaf.bin" "${ROOT}/include")
add_test(NAME link_file COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/link_test.py"
	"${LINK_BIN}" "${PROGRAMS_DIR}/luma.bin" "${PROGRAMS_DIR}/oaf.bin" "${ROOT}/include")
set_property(TEST gba_header gba_oaf_header link_file PROPERTY SKIP_RETURN_CODE 77)

get_property(names DIRECTORY PROPERTY TESTS)
set_property(TEST ${names} PROPERTY TIMEOUT 60)

set(LUMA_DIR "" CACHE PATH "Luma3DS (jsillick/Luma3DS)")
# The parts of Luma3DS for this: Reading the firmware from a made up system module, the networks from a
# simulated flash chip and adding our program to AgbBg. Only with -DLUMA_DIR=<Luma3DS>.
if(LUMA_DIR)
	get_filename_component(ARM9 "${LUMA_DIR}/arm9/source" ABSOLUTE)
	# The original lzss_decompress() only works with addresses of 32 bits.
	extract(lzss.inc "${ARM9}/firm.c" --replace "-(v1 >> 24)" "-(int)(v1 >> 24)" --replace "-(v1 & 0xFFFFFF)" "-(int)(v1 & 0xFFFFFF)"
		"int lzss_decompress")
	add_test_program(firmware_test firmware_test.c "${INC}/lzss.inc")
	extract(settings.inc "${ARM9}/wifi_settings.c" --defines "(?!REG_)[A-Z_0-9]+ " --replace REG_CFG11_SPI regCfg
		--replace REG_NSPI_CNT regCnt --replace REG_NSPI_CS regCs --replace REG_NSPI_BLKLEN regBlklen --replace REG_NSPI_FIFO regFifo
		--replace REG_NSPI_STAT regStat "static bool waitTransfer" "static bool waitFifo" "static bool readFlash" "static u16 crc16"
		"static u16 get16" "u32 readWifiNetworks")
	add_test_program(settings_test settings_test.cpp "${INC}/settings.inc")
	extract(agb_wifi.inc "${ARM9}/agb_wifi.c" --all --replace "(*(vu32 *)0x10011000)" "((u32)rand())")
	add_test_program(agb_patch_test agb_patch_test.c "${INC}/agb_wifi.inc")
	foreach(name firmware_test settings_test agb_patch_test)
		target_compile_options(${name} PRIVATE -iquote "${ARM9}") # Not -I, it has a strings.h
		sanitize(${name} -fsanitize=address,undefined)
	endforeach()
	add_test(NAME gba_firmware COMMAND firmware_test)
	add_test(NAME gba_settings COMMAND settings_test)
	add_test(NAME gba_patch COMMAND agb_patch_test "${LINK_BIN}")
	set_property(TEST gba_patch PROPERTY SKIP_RETURN_CODE 77)
	set_property(TEST gba_firmware gba_settings gba_patch PROPERTY TIMEOUT 60)
	# Both repositories have a copy of these.
	foreach(h gen3_link.h gba_wifi.h wifi_address.h)
		add_test(NAME luma_same_${h} COMMAND ${CMAKE_COMMAND} -E compare_files "${ROOT}/include/${h}" "${ARM9}/twl_wifi/${h}")
	endforeach()
endif()

# The parts of open_agb_firm for the same: Reading the firmware from a made up eMMC and the networks. Only with
# -DOAF_DIR=<open_agb_firm with its submodules>.
set(OAF_DIR "" CACHE PATH "open_agb_firm (jsillick/open_agb_firm)")
if(OAF_DIR)
	get_filename_component(OAF "${OAF_DIR}" ABSOLUTE)
	set(LIBN3DS "${OAF}/libraries/libn3ds")
	# FatFs makes the disks for the tests of open_agb_firm's reader.
	add_library(oaf_fatfs STATIC "${LIBN3DS}/libraries/fatfs/source/ff.c" "${LIBN3DS}/libraries/fatfs/source/ffunicode.c"
		"${LIBN3DS}/source/arm9/fatfs/ffsystem.c")
	foreach(name fat firmware networks remote_input)
		add_executable(oaf_${name}_test oaf/${name}_test.c)
		target_link_libraries(oaf_${name}_test PRIVATE oaf_fatfs)
		add_test(NAME oaf_${name} COMMAND oaf_${name}_test)
		set_property(TEST oaf_${name} PROPERTY TIMEOUT 60)
	endforeach()
	foreach(name oaf_fatfs oaf_fat_test oaf_firmware_test oaf_networks_test oaf_remote_input_test)
		set_target_properties(${name} PROPERTIES C_STANDARD 23)
		# oaf/include has simple versions of some headers for the hardware.
		target_include_directories(${name} PRIVATE oaf/include "${OAF}/include" "${OAF}/source" "${LIBN3DS}/include"
			"${LIBN3DS}/source" "${LIBN3DS}/libraries" "${LIBN3DS}/libraries/fatfs/source")
		target_compile_definitions(${name} PRIVATE __ARM9__)
		target_compile_options(${name} PRIVATE -g -O1 -UNDEBUG -Wno-deprecated-declarations -fsanitize=address,undefined
			-fno-sanitize-recover=all)
		target_link_options(${name} PRIVATE -fsanitize=address,undefined)
	endforeach()
	# Both repositories have a copy of these.
	foreach(h gen3_link.h ds_wifi.h gba_wifi_oaf.h ds_wifi_options.h wifi_address.h)
		add_test(NAME oaf_same_${h} COMMAND ${CMAKE_COMMAND} -E compare_files "${ROOT}/include/${h}" "${OAF}/include/${h}")
	endforeach()
else()
	message(STATUS "Skipping the tests of open_agb_firm, they need -DOAF_DIR=<open_agb_firm>")
endif()

# The options file that the menus write and the loaders read.
add_test_program(options_test options_test.c)
sanitize(options_test -fsanitize=address,undefined)
add_test(NAME options COMMAND options_test)
# The same for the file with the wanted address.
add_test_program(address_test address_test.c)
sanitize(address_test -fsanitize=address,undefined)
add_test(NAME address COMMAND address_test)

# Remote input has its own repository (pokemon-input-redirection). The code that reads the packets is a copy from there: only
# the comments and where the header is differ. With -DINPUT_DIR=<pokemon-input-redirection> this checks it.
set(INPUT_DIR "" CACHE PATH "pokemon-input-redirection")
if(INPUT_DIR)
	get_filename_component(INPUT "${INPUT_DIR}/core" ABSOLUTE)
	add_test(NAME same_input_redirection COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/same_code_test.py"
		"${ROOT}/gba/wifi/input_redirection.c" "${INPUT}/source/wifi/input_redirection.c"
		"${ROOT}/gba/include/input_redirection.h" "${INPUT}/include/wifi/input_redirection.h")
endif()
