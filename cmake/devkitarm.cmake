# SPDX-License-Identifier: GPL-3.0-or-later
# devkitARM for the ARM7 core. Set DEVKITARM if it isn't in /opt/devkitpro/devkitARM.
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR arm)
if(DEFINED ENV{DEVKITARM})
	set(DEVKITARM "$ENV{DEVKITARM}")
else()
	set(DEVKITARM /opt/devkitpro/devkitARM)
endif()
set(CMAKE_C_COMPILER "${DEVKITARM}/bin/arm-none-eabi-gcc")
set(CMAKE_ASM_COMPILER "${DEVKITARM}/bin/arm-none-eabi-gcc")
set(CMAKE_OBJCOPY "${DEVKITARM}/bin/arm-none-eabi-objcopy" CACHE FILEPATH "")
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
