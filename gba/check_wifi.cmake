# SPDX-License-Identifier: GPL-3.0-or-later
# start.s can only handle one type of relocation, and newlib for newer Arm versions has unaligned accesses.
# cmake -DREADELF=... -DELF=... -P check_wifi.cmake
execute_process(COMMAND "${READELF}" -rW "${ELF}" OUTPUT_VARIABLE relocs COMMAND_ERROR_IS_FATAL ANY)
string(REGEX MATCHALL "R_ARM_[A-Z0-9_]+" types "${relocs}")
list(REMOVE_DUPLICATES types)
if(NOT types STREQUAL "R_ARM_RELATIVE")
	message(FATAL_ERROR "Unsupported relocation: ${types}")
endif()
execute_process(COMMAND "${READELF}" -A "${ELF}" OUTPUT_VARIABLE attributes COMMAND_ERROR_IS_FATAL ANY)
if(NOT attributes MATCHES "Tag_CPU_arch: v(4T|5T)\n")
	message(FATAL_ERROR "Not for ARMv5T")
endif()
