@ SPDX-License-Identifier: GPL-3.0-or-later AND Zlib
@ SPDX-FileCopyrightText: 2026 Jake Sillick
@ The system calls are based on svc.s of libctru under the zlib License (LICENSES/Zlib.txt) and were changed:
@ SPDX-FileCopyrightText: libctru contributors (https://github.com/devkitPro/libctru)

.syntax unified
.arm
.cpu mpcore

.macro SVC_BEGIN name
    .section .text.\name, "ax", %progbits
    .global \name
    .type \name, %function
    .align 2
\name:
.endm

SVC_BEGIN svcCreateThread
    push {r0, r4}
    ldr r0, [sp, #0x8]
    ldr r4, [sp, #0xC]
    svc 0x08
    ldr r2, [sp], #4
    str r1, [r2]
    ldr r4, [sp], #4
    bx lr

SVC_BEGIN svcExitThread
    svc 0x09
    b .

SVC_BEGIN svcSleepThread
    svc 0x0A
    bx lr

SVC_BEGIN svcGetSystemTick
    svc 0x28
    bx lr

SVC_BEGIN svcStoreProcessDataCache
    svc 0x53
    bx lr
