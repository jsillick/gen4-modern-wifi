# SPDX-License-Identifier: GPL-3.0-or-later
# One build of an option file (see ds_wifi_module.h): a flat binary for its slot below the core of one console.
cmake_minimum_required(VERSION 3.20)
project(pokemon_modern_wifi_module C ASM)

set(NAME "" CACHE STRING "Name of the binary")
set(ADDRESS "" CACHE STRING "Its slot")
set(SOURCES "" CACHE STRING "Its files in source/")
set(OUT_DIR "${CMAKE_BINARY_DIR}" CACHE PATH "Where the binary goes")

get_filename_component(ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(ARM7 -mcpu=arm7tdmi -mthumb -mthumb-interwork)
list(TRANSFORM SOURCES PREPEND "${ROOT}/source/")

add_executable(${NAME} ${SOURCES})
set_target_properties(${NAME} PROPERTIES SUFFIX ".elf")
target_include_directories(${NAME} PRIVATE "${ROOT}/include")
target_compile_options(${NAME} PRIVATE ${ARM7}
	$<$<COMPILE_LANGUAGE:C>:-g -O2 -std=gnu11 -Wall -Wextra -Werror -ffreestanding -fomit-frame-pointer -ffunction-sections -fdata-sections>)
target_compile_definitions(${NAME} PRIVATE NDEBUG)
target_link_options(${NAME} PRIVATE ${ARM7} -g -nostdlib -Wl,--gc-sections -T "${ROOT}/linker_module.ld"
	-Wl,--defsym=__run_start__=${ADDRESS} -Wl,-Map,${NAME}.map)
target_link_libraries(${NAME} PRIVATE c gcc)
set_property(TARGET ${NAME} APPEND PROPERTY LINK_DEPENDS "${ROOT}/linker_module.ld")

add_custom_command(TARGET ${NAME} POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E make_directory "${OUT_DIR}"
	COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${NAME}> "${OUT_DIR}/${NAME}.bin")
