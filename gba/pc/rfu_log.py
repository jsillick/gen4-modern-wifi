#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Shows what GBA games on consoles in the same network do with the Wireless Adapter (RfuLogPacket in gen3_rfu.h).

Usage: rfu_log.py [output file]"""
import socket, struct, sys, time

SIZE = 64
NAMES = {0x10: 'reset', 0x11: 'link status', 0x13: 'system status', 0x14: 'slot status', 0x16: 'game config', 0x17: 'system config',
         0x19: 'open', 0x1A: 'children?', 0x1B: 'close', 0x1C: 'search', 0x1D: 'parents?', 0x1E: 'end search', 0x1F: 'connect',
         0x20: 'connected?', 0x21: 'end connect', 0x24: 'send', 0x25: 'send+wait', 0x26: 'receive', 0x27: 'wait', 0x30: 'disconnect',
         0x37: 'wait again', 0x3D: 'stop', 2: 'hello', 0xD0: '  data arrived', 0xF0: 'REFUSED', 0xE7: 'event timeout', 0xE8: 'event data',
         0xE9: 'event disconnected',
         0xB0: 'EXCHANGE BROKEN', 0xB1: 'EXCHANGE DAMAGED', 0xB2: 'end of exchange missed', 0xA0: 'PAUSE (x4 ms)', 0xA1: 'WI-FI PAUSE (x4 ms)', 0xA2: '  frames'}
NAMES.update({0xA8 + i: '  game: ' + t for i, t in enumerate(['FAILED TRIES', 'bytes in the first one', 'KEYINPUT low', 'high', 'KEYCNT low', 'high', 'VCOUNT', 'command'])})
NAMES.update({0x90 + i: '  our side: ' + t for i, t in enumerate(['PADCNT high', 'low', 'PAD_VAL high', 'low', 'PAD_SEL high', 'low', 'out high', 'low', 'active, linked, isRfu, pos high', 'low'])})
NAMES.update({0xC0 + i: '  caller' for i in range(6)})

out = open(sys.argv[1], 'a', buffering=1) if len(sys.argv) > 1 else None
def show(text):
    print(text, flush=True)
    if out: out.write(text + '\n')

s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(('', 4952))
seen, errors = {}, {}
show('Listening, ' + time.strftime('%H:%M:%S'))
while True:
    data, (ip, _) = s.recvfrom(2048)
    if len(data) != 28 + SIZE * 4 or data[:4] != b'G3LG': continue
    console, now, state, error, _, info, params, count = struct.unpack_from('<IIBBHIII', data, 4)
    log = [struct.unpack_from('<HBB', data, 28 + i * 4) for i in range(SIZE)]
    key = (ip, console)
    first = max(seen.get(key, 0), count - SIZE, 0)
    if first > count: first = max(count - SIZE, 0)
    if first > seen.get(key, 0): show(f'{ip} ... {first - seen.get(key, 0)} missing')
    for n in range(first, count):
        ms, command, value = log[n % SIZE]
        ago = (now - ms) & 0xFFFF
        show(f'{time.time() - ago / 1000:.3f} {ip} {ms:5} {command:02X} {value:02X}  {NAMES.get(command, "")}')
    seen[key] = count
    if error and errors.get(key) != (info, params):
        errors[key] = (info, params)
        show(f'{ip} ERROR {info & 0xFFFF:04X}, parameters {params & 0xFFFF:04X} {params >> 16:04X}, game state {info >> 16:04X}, adapter state {state}')
