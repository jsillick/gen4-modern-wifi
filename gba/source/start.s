/*
*   This file is part of Luma3DS
*   Copyright (C) 2016-2021 Aurora Wright, TuxSH
*
*   This program is free software: you can redistribute it and/or modify
*   it under the terms of the GNU General Public License as published by
*   the Free Software Foundation, either version 3 of the License, or
*   (at your option) any later version.
*
*   This program is distributed in the hope that it will be useful,
*   but WITHOUT ANY WARRANTY; without even the implied warranty of
*   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
*   GNU General Public License for more details.
*
*   You should have received a copy of the GNU General Public License
*   along with this program.  If not, see <http://www.gnu.org/licenses/>.
*
*   Additional Terms 7.b and 7.c of GPLv3 apply to this file:
*       * Requiring preservation of specified reasonable legal notices or
*         author attributions in that material or in the Appropriate Legal
*         Notices displayed by works containing it.
*       * Prohibiting misrepresentation of the origin of that material,
*         or requiring that modified versions of such material be marked in
*         reasonable ways as different from the original version.
*/

.syntax unified
.cpu mpcore

@ GbwHeader, see include/gba_wifi.h. Luma3DS reads the first part and fills in the second one.
.section .header, "a", %progbits
    .ascii "GBW1"
    .word __load_start__    @ Where Luma must put this.
    .word __run_start__     @ Where everything runs. All other addresses are relative to this.
    .word __run_limit__     @ Luma changes this to the end of the file it has loaded.
    .word __data__          @ GbwData.
    .word agbInputHook      @ Thumb, bit 0 set.
    .word agbInitHook       @ Same. But this one is called at the load address.
    .word agbPresentHook    @ Thumb, bit 0 set.
    .word agbLoadedHook     @ Thumb, bit 0 set.
initOriginal:
    .word 0                 @ Filled in by Luma: The function agbInitHook was hooked into.
presentOriginal:
    .word 0                 @ Same for agbPresentHook.
loadedOriginal:
    .word 0                 @ Same for agbLoadedHook.
.global g_agbBg
g_agbBg:
    .word 0, 0, 0, 0        @ Filled in by Luma: Addresses of AgbBg's variables. See agb_bg.h
.global g_remoteInput
g_remoteInput:
    .word 0                 @ Filled in by Luma: Whether other devices can press buttons.

@ Called once on start instead of initOriginal. This is after AgbBg did its own copy to AXIWRAM and before the GBA is
@ started. Runs at the load address so it can only use absolute addresses from the literal pool.
.section .text.agbInitHook, "ax", %progbits
.thumb
.align 2
.global agbInitHook
.thumb_func
.type agbInitHook, %function
agbInitHook:
    bx pc
    nop
.arm
    push {r0-r5, lr}
    ldr r0, =__run_start__
    ldr r1, =__load_start__
    ldr r2, [r1, #12]       @ End of the file.
copyLoop:
    ldr r3, [r1], #4
    str r3, [r0], #4
    cmp r0, r2
    blo copyLoop

    ldr r0, =__run_start__
    sub r1, r2, r0
    svc 0x7A                @ Flushes the data cache and invalidates the instruction cache for this range.

    ldr r12, =initOriginal
    ldr r12, [r12]
    pop {r0-r5, lr}
    bx r12
.pool

@ Replaces 2 instructions in the function of AgbBg that overrides the GBA buttons once per frame:
@   movs r0, #0x40
@   ands r0, r4
@ r4 = overridden buttons that are pressed, r6 = mask of overridden buttons. Same bit order as the GBA KEYINPUT.
@ Must preserve everything else that isn't scratch. The caller has saved lr.
.section .text.agbInputHook, "ax", %progbits
.thumb
.align 2
.global agbInputHook
.thumb_func
.type agbInputHook, %function
agbInputHook:
    push {r1-r3, lr}
    bl agbInputGetPressed
    orrs r4, r0
    orrs r6, r0
    movs r0, #0x40
    ands r0, r4
    pop {r1-r3, pc}

@ Called instead of presentOriginal for each screen and frame. agbPresentFrame can change all arguments.
@ Keep the stack layout in sync with PresentArgs in message.c
.section .text.agbPresentHook, "ax", %progbits
.thumb
.align 2
.global agbPresentHook
.thumb_func
.type agbPresentHook, %function
agbPresentHook:
    bx pc
    nop
.arm
    push {r0-r4, lr}
    mov r0, sp
    bl agbPresentFrame
    pop {r0-r4, lr}
    ldr r12, =presentOriginal
    ldr r12, [r12]
    bx r12
.pool

@ Called instead of loadedOriginal after the game was loaded. That one fills the rest of the GBA's ROM area with 0xFF.
.section .text.agbLoadedHook, "ax", %progbits
.thumb
.align 2
.global agbLoadedHook
.thumb_func
.type agbLoadedHook, %function
agbLoadedHook:
    bx pc
    nop
.arm
    push {r4, lr}
    ldr r12, =loadedOriginal
    ldr r12, [r12]
    blx r12
    mov r4, r0
    bl linkPatchGame
    mov r0, r4
    pop {r4, lr}
    bx lr
.pool
