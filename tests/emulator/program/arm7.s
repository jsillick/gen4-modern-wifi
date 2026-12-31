@ SPDX-License-Identifier: GPL-3.0-or-later
@ Loaded to main RAM, copies itself to where games run. The parts below have the same instructions that the core looks
@ for in NitroSDK games (launcher.c, main.c). Written for this test, no code of a game.
    .cpu arm7tdmi
    .arm
    .section .start, "ax"
    .global _start
_start:
    mov r12, #0x04000000
    str r12, [r12, #0x208]
    adr r0, image
    ldr r1, =__start__
    ldr r2, =__end__
1:  ldr r3, [r0], #4
    str r3, [r1], #4
    cmp r1, r2
    blo 1b
    ldr r2, =__bss_end__
    mov r3, #0
2:  cmp r1, r2
    strlo r3, [r1], #4
    blo 2b
    ldr pc, =entry
    .pool
    .balign 4
image:

    .text
    .arm
    .global entry
    .type entry, %function
entry:
    msr cpsr_c, #0xD2
    ldr sp, =0x0380FF80
    msr cpsr_c, #0x1F
    ldr sp, =0x0380E000
    ldr r0, =irqHandler
    ldr r1, =0x0380FFFC
    str r0, [r1]
    ldr r0, =main7
    bx r0
    .pool

    .type irqHandler, %function
irqHandler:
    stmdb sp!, {lr}
    mov r12, #0x04000000
    add r12, r12, #0x210
    ldmia r12, {r1, r2}
    and r1, r1, r2
    str r1, [r12, #4]
    mrs r0, cpsr                 @ Handlers run on the system stack, like in NitroSDK.
    stmdb sp!, {r0}
    mrs r0, spsr
    stmdb sp!, {r0}
    msr cpsr_c, #0x9F
    stmdb sp!, {lr}
    ldr r1, table
    ldr r0, [r1]
    adr lr, afterIrq
    bx r0
table: .word irqTable
    .word afterIrq
afterIrq:
    ldmia sp!, {lr}
    msr cpsr_c, #0x92
    ldmia sp!, {r0}
    msr spsr_cxsf, r0
    ldmia sp!, {r0}
    ldmia sp!, {pc}
    .global irqTable
irqTable: .word vblank

    .global keys
    .type keys, %function
keys:
    stmdb sp!, {lr}
    ldr r2, regExt
    ldrh r1, [r2]
    and r1, r1, #3
    mov r1, r1, lsl #10
    ldr r0, extKeys
    strh r1, [r0]
    ldmia sp!, {lr}
    bx lr
    nop
regExt:  .word 0x04000136
extKeys: .word 0x027FFFA8

    .global halt
    .type halt, %function
halt:                            @ The veneer of the halt
    ldr r12, [pc]
    bx r12
    .word swiHalt
    .thumb
    .balign 4
    swi 5
    bx lr
    .thumb_func
swiHalt:
    swi 6
    bx lr
    swi 7
    bx lr
    .balign 4
