# SPDX-License-Identifier: GPL-3.0-or-later
"""Puts the two parts of the test program into a DS program file. usage: make_nds.py arm9.bin arm7.bin out.nds"""
import struct, sys

arm9, arm7 = (open(p, 'rb').read() for p in sys.argv[1:3])
ARM9_OFFSET, ARM9_ADDR, ARM7_ADDR = 0x200, 0x02000000, 0x02380000
arm9 = arm9.ljust(0x8000, b'\0') # Behind the header instead of 0x4000, where the encrypted part of games is.
arm7_offset = ARM9_OFFSET + len(arm9)

def crc16(data):
    crc = 0xFFFF
    for b in data:
        crc ^= b
        for _ in range(8): crc = crc >> 1 ^ (0xA001 if crc & 1 else 0)
    return crc

header = bytearray(0x200)
header[0:18] = b'WIFI TEST'.ljust(12, b'\0') + b'TEST' + b'00'
struct.pack_into('<8I', header, 0x20, ARM9_OFFSET, ARM9_ADDR, ARM9_ADDR, len(arm9), arm7_offset, ARM7_ADDR, ARM7_ADDR, len(arm7))
struct.pack_into('<II', header, 0x80, arm7_offset + len(arm7), 0x4000)
struct.pack_into('<H', header, 0x15E, crc16(header[:0x15E]))
data = bytes(header).ljust(ARM9_OFFSET, b'\0') + arm9 + arm7
open(sys.argv[3], 'wb').write(data.ljust(0x20000, b'\0'))
