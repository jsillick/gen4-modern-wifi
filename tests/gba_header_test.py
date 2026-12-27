# SPDX-License-Identifier: GPL-3.0-or-later
# usage: gba_header_test.py gen4-modern-wifi-gba.bin include_dir
# Checks what loaders of the program for GBA games rely on (gba_wifi.h).
import os, re, struct, sys
if not os.path.exists(sys.argv[1]):
    print("Build the binaries first.")
    sys.exit(77) # Skipped.
data = open(sys.argv[1], 'rb').read()
text = open(os.path.join(sys.argv[2], 'gba_wifi.h')).read()
want = {n: int(re.search(r'#define %s\s+\(?(0x[0-9A-Fa-f]+)' % n, text)[1], 16) for n in ('GBW_MAGIC', 'GBW_MAX_FIRMWARE_SIZE', 'GBW_CALIBRATION_SIZE')}
magic, load, run, end, gbw, *hooks = struct.unpack_from('<9I', data)
assert magic == want['GBW_MAGIC'], 'wrong magic'
assert load % 32 == 0 and run % 32 == 0
assert struct.unpack_from('<8I', data, 36) == (0,) * 8, 'the loader fills this in'
assert len(data) == gbw - run and len(data) % 32 == 0, 'the file must end where the data of the loader begins'
network = 32 + 32 + 4 # DswNetwork
left = end - gbw - 64 - 3 * network - want['GBW_CALIBRATION_SIZE'] - 4 - want['GBW_MAX_FIRMWARE_SIZE']
assert left >= 0, 'not enough space'
for hook in hooks:
    assert hook & 1 and 0x44 <= hook - run < len(data), 'wrong hook'
print('GBA header OK,', left, 'bytes left')
