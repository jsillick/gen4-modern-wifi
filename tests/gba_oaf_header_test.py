# SPDX-License-Identifier: GPL-3.0-or-later
# usage: gba_oaf_header_test.py pokemon-modern-wifi-gba-oaf.bin include_dir
# Checks what open_agb_firm relies on (gba_wifi_oaf.h).
import os, re, struct, sys
if not os.path.exists(sys.argv[1]):
    print("Build the binaries first.")
    sys.exit(77) # Skipped.
ROOM = 0x70000 # GEN3_PROGRAM_SIZE in open_agb_firm.
data = open(sys.argv[1], 'rb').read()
text = open(os.path.join(sys.argv[2], 'gba_wifi_oaf.h')).read()
want = {n: int(re.search(r'#define %s\s+\(?(0x[0-9A-Fa-f]+)' % n, text)[1], 16) for n in ('GWO_MAGIC', 'GWO_ALIGN')}
magic, file_size, mem_size, code_size, start = struct.unpack_from('<5I', data)
assert magic == want['GWO_MAGIC'], 'wrong magic'
assert file_size == len(data) and file_size % 32 == 0 and mem_size % 32 == 0
assert code_size % want['GWO_ALIGN'] == 0 and 20 <= start < code_size < file_size <= mem_size <= ROOM
assert start % 4 == 0, 'the start must be ARM code'
print('GBA open_agb_firm header OK,', ROOM - mem_size, 'bytes left')
