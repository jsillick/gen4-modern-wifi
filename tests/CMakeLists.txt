# SPDX-License-Identifier: GPL-3.0-or-later
# Tests of the Wi-Fi core on the PC, built from the top CMakeLists.txt.
cmake_minimum_required(VERSION 3.20)
project(ds_wifi_tests LANGUAGES C CXX)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
enable_testing()

get_filename_component(ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
if(NOT CORE_BIN_DIR)
	set(CORE_BIN_DIR "${ROOT}/build/bin")
endif()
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
extract(ar6k_sdio.c "${ROOT}/source/wifi/ar6k_sdio.c" --all --replace 0x04004C04 "(IO_MAP + 0x04004C04)")
list(APPEND WIFI "${INC}/ar6k_sdio.c")
add_test_program(sim sim.c ${WIFI} "${ROOT}/source/wifi/game_net.c")

# The same for GBA games on the 3DS.
add_test_program(sim_arm11 sim.c ${WIFI} "${ROOT}/source/wifi/game_net.c")
target_compile_definitions(sim_arm11 PRIVATE __ARM11__)
# When it connects again there, remote input and packets for the other console.
add_test_program(gba_host_test gba_host_test.c "${ROOT}/gba/wifi/input_redirection.c")
target_compile_definitions(gba_host_test PRIVATE __ARM11__)
# The link cable of GBA games between 2 consoles with a bad network. gba/pc has a test with real games.
add_test_program(gba_tunnel_test "${ROOT}/gba/pc/tunnel_test.c" "${ROOT}/gba/source/gen3_tunnel.c" "${ROOT}/gba/source/gen3_rfu.c")
add_test_program(gba_rfu_test "${ROOT}/gba/pc/rfu_test.c" "${ROOT}/gba/source/gen3_rfu.c")
foreach(name gba_host_test gba_tunnel_test gba_rfu_test)
	target_include_directories(${name} PRIVATE "${ROOT}/gba/include")
endforeach()

# The program for open_agb_firm: the buttons, and the space behind the game.
add_test_program(gba_oaf_test gba_oaf_test.c "${ROOT}/gba/source/game_link.c" "${ROOT}/gba/source/gen3_tunnel.c" "${ROOT}/gba/source/gen3_rfu.c")
target_compile_definitions(gba_oaf_test PRIVATE __ARM11__)
target_include_directories(gba_oaf_test PRIVATE gba_oaf "${ROOT}/gba/include" "${ROOT}/include")

# When it connects again and what it does without settings.
extract(arm7_main.inc "${ROOT}/source/arm7/main.c" --all --replace 0x04000006 "(IO_MAP + 0x04000006)"
	--replace 0x04000208 "(IO_MAP + 0x04000208)")
add_test_program(arm7_test arm7_test.c "${INC}/arm7_main.inc")

# When host.c connects, gives up and goes back to waiting for the game.
set(HOST_C "${ROOT}/source/arm7/host.c")
extract(host.inc "${HOST_C}" --defines "(?!REG_)[A-Z_]+ *(\\(|BIT\\()")
extract(host2.inc "${HOST_C}" "static void callCore" "static void lostConnection" "static void giveUp" "static void connect")
add_test_program(host_test host_test.c "${INC}/host.inc" "${INC}/host2.inc")

# Nintendo WFC of DS games over our connection.
add_test_program(game_wm_test game_wm_test.c "${ROOT}/source/wifi/game_net.c")
# Its lookups in the real code of games, with DS_ARM7_DIR (see below).
# And the halt that gives the core the game's spare time (main.c).
extract(idle.inc "${ROOT}/source/arm7/main.c" --defines "(WRAM_|VENEER_|MAX_VENEERS|IDLE_SCAN_WORDS)"
	"static bool isHalt" "static void checkIdle")
add_test_program(game_wm_games_test game_wm_games_test.c "${ROOT}/source/wifi/game_net.c" "${INC}/idle.inc")

# The networks of System Settings as the game's WFC connections. With -DDS_ARM7_DIR=<folder of game.arm7 files> it also
# looks for the functions in the games' code (from ndstool -x game.nds -7 game.arm7, never part of the repository).
# Files are named by game: D_, P_, PL_, HG_, SS_ (Pokémon Gen 4) must be found.
set(DS_ARM7_DIR "" CACHE PATH "ARM7 binaries of games for game_nvram_test and game_wm_games_test")
add_test_program(game_nvram_test game_nvram_test.c)

# How DS games are changed.
extract(launcher.inc "${ROOT}/source/arm7/launcher.c" --defines "(VENEER|LDR_|BX_)" --replace 0x02E00000 "(IO_MAP + 0x02E00000)"
	"static u32* findVblank"
	"static bool patchKeysArm" "static bool patchKeysThumb" "static u32 patchKeys" "static bool usesSdk5"
	"static void writeMirrorCheck" "static u32* patchMirrorCheck")
add_test_program(launcher_test launcher_test.c "${INC}/launcher.inc")

foreach(name sim sim_arm11 gba_host_test gba_tunnel_test gba_rfu_test arm7_test host_test launcher_test game_wm_test game_wm_games_test game_nvram_test)
	target_include_directories(${name} PRIVATE "${ROOT}/include" "${ROOT}/source")
endforeach()
foreach(name sim sim_arm11 gba_tunnel_test gba_rfu_test host_test game_wm_test game_wm_games_test game_nvram_test)
	sanitize(${name} -fsanitize=address,undefined)
endforeach()
sanitize(arm7_test -fsanitize=undefined)
sanitize(gba_oaf_test -fsanitize=address,undefined)
sanitize(gba_host_test -fsanitize=undefined)

add_test(NAME wifi_arm7 COMMAND sim)
add_test(NAME wifi_arm7_reuse_firmware COMMAND sim reuse)
add_test(NAME wifi_arm7_damaged_firmware COMMAND sim damaged)
add_test(NAME wifi_arm7_reuse_firmware_ds_mode COMMAND sim reuse_ds)
add_test(NAME wifi_arm7_damaged_firmware_ds_mode COMMAND sim damaged_ds)
add_test(NAME wifi_arm7_game_frames COMMAND sim game)
add_test(NAME wifi_arm7_byte_writes COMMAND sim bytes)
add_test(NAME wifi_arm7_single_blocks COMMAND sim single) # Falls back to writing byte by byte.
# Other security of the router: WPA1 with TKIP or AES, WPA2 with TKIP, WPA2 and WPA1 at the same time. Untested on a console.
foreach(security wpa1 wpa1_aes wpa2_tkip mixed)
	add_test(NAME wifi_arm7_${security} COMMAND sim ${security})
endforeach()
foreach(mode wpa2 wpa1 wpa1_aes wpa2_tkip mixed peer)
	add_test(NAME wifi_gba_${mode} COMMAND sim_arm11 ${mode})
endforeach()
add_test(NAME gba_host COMMAND gba_host_test)
add_test(NAME gba_host_no_networks COMMAND gba_host_test config)
add_test(NAME gba_host_no_firmware COMMAND gba_host_test fw)
add_test(NAME gba_oaf COMMAND gba_oaf_test)
add_test(NAME gba_tunnel COMMAND gba_tunnel_test)
add_test(NAME gba_rfu COMMAND gba_rfu_test)
add_test(NAME reconnect_arm7 COMMAND arm7_test)
add_test(NAME reconnect_arm7_no_networks COMMAND arm7_test config)
add_test(NAME host COMMAND host_test)
add_test(NAME launcher COMMAND launcher_test)
add_test(NAME game_wfc COMMAND game_wm_test)
if(DS_ARM7_DIR)
	add_test(NAME game_nvram COMMAND game_nvram_test "${DS_ARM7_DIR}")
	add_test(NAME game_wfc_games COMMAND game_wm_games_test "${DS_ARM7_DIR}")
else()
	add_test(NAME game_nvram COMMAND game_nvram_test)
	add_test(NAME game_wfc_games COMMAND game_wm_games_test)
endif()
# The finished program.
add_test(NAME header COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/header_test.py"
	"${CORE_BIN_DIR}/pokemon-modern-wifi-3ds.bin" "${ROOT}/include")
add_test(NAME gba_header COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/gba_header_test.py"
	"${CORE_BIN_DIR}/pokemon-modern-wifi-gba.bin" "${ROOT}/include")
add_test(NAME gba_oaf_header COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/gba_oaf_header_test.py"
	"${CORE_BIN_DIR}/pokemon-modern-wifi-gba-oaf.bin" "${ROOT}/include")
set_property(TEST header gba_header gba_oaf_header PROPERTY SKIP_RETURN_CODE 77)

get_property(names DIRECTORY PROPERTY TESTS)
set_property(TEST ${names} PROPERTY TIMEOUT 60)

# arm9/source/twl_wifi.c of Luma3DS on TwlBg's DS launcher. Only on macOS (CommonCrypto) and only with Luma3DS and a
# copy of the launcher: -DLUMA_DIR=<Luma3DS> -DTWL_LAUNCHER=<launcher.srl> [-DTWL_LAUNCHER_DEC=<decrypted launcher.srl>]
set(LUMA_DIR "" CACHE PATH "Luma3DS (jsillick/Luma3DS)")
set(TWL_LAUNCHER "" CACHE FILEPATH "DS launcher from TwlBg (not part of this repo)")
set(TWL_LAUNCHER_DEC "" CACHE FILEPATH "The same, decrypted")
if(APPLE AND TWL_LAUNCHER AND LUMA_DIR)
	set(STUBS "${CMAKE_CURRENT_BINARY_DIR}/arm9_stubs")
	foreach(h twl_wifi.h memory.h crypto.h fatfs/ff.h)
		file(WRITE "${STUBS}/${h}" "#include \"${CMAKE_CURRENT_SOURCE_DIR}/twl_wifi_stubs.h\"\n")
	endforeach()
	get_filename_component(LUMA "${LUMA_DIR}" ABSOLUTE)
	# A copy next to the stubs, so that its includes find them and not the real headers next to it. ds_wifi.h is ours.
	configure_file("${LUMA}/arm9/source/twl_wifi.c" "${STUBS}/twl_wifi.c" COPYONLY)
	foreach(h ds_wifi.h ds_wifi_twl.h ds_wifi_options.h ds_wifi_module.h)
		configure_file("${ROOT}/include/${h}" "${STUBS}/twl_wifi/${h}" COPYONLY)
	endforeach()
	add_executable(launcher_patch_test launcher_patch_test.c "${STUBS}/twl_wifi.c")
	target_include_directories(launcher_patch_test BEFORE PRIVATE "${STUBS}" "${CMAKE_CURRENT_SOURCE_DIR}")
	target_compile_options(launcher_patch_test PRIVATE -w)
	add_test(NAME launcher_patch COMMAND launcher_patch_test "${TWL_LAUNCHER}" "${CORE_BIN_DIR}/pokemon-modern-wifi-3ds.bin" "${CORE_BIN_DIR}/pokemon-modern-wifi-dsi.bin" ${TWL_LAUNCHER_DEC})
	set_tests_properties(launcher_patch PROPERTIES SKIP_RETURN_CODE 77)
endif()

# The rest of Luma3DS that is for GBA games: Reading the firmware from a made up system module, the networks from a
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
	add_test(NAME gba_patch COMMAND agb_patch_test "${CORE_BIN_DIR}/pokemon-modern-wifi-gba.bin")
	set_property(TEST gba_patch PROPERTY SKIP_RETURN_CODE 77)
	set_property(TEST gba_firmware gba_settings gba_patch PROPERTY TIMEOUT 60)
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
	foreach(h ds_wifi.h gba_wifi_oaf.h ds_wifi_options.h)
		add_test(NAME oaf_same_${h} COMMAND ${CMAKE_COMMAND} -E compare_files "${ROOT}/include/${h}" "${OAF}/include/${h}")
	endforeach()
else()
	message(STATUS "Skipping the tests of open_agb_firm, they need -DOAF_DIR=<open_agb_firm>")
endif()

# The options file that the menus write and the loaders read.
add_test_program(options_test options_test.c)
sanitize(options_test -fsanitize=address,undefined)
add_test(NAME options COMMAND options_test)

# The option files as built (ds_wifi_module.h).
add_test_program(module_test module_test.c)
sanitize(module_test -fsanitize=address,undefined)
add_test(NAME modules COMMAND module_test "${CORE_BIN_DIR}/pokemon-modern-wifi-input-3ds.bin"
	"${CORE_BIN_DIR}/pokemon-modern-wifi-input-dsi.bin")
