@ SPDX-License-Identifier: GPL-3.0-or-later
@ SPDX-FileCopyrightText: 2026 Jake Sillick
@ Gen3LinkHeader and both programs, see include/gen3_link.h

    .section .all, "a"
start:
    .ascii "G3L1"
    .word end - start
    .word luma - start, lumaEnd - luma
    .word oaf - start, oafEnd - oaf
    .align 5
luma:
    .incbin LUMA_BIN
lumaEnd:
    .align 5
oaf:
    .incbin OAF_BIN
oafEnd:
    .align 5
end:
