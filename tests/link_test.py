# SPDX-License-Identifier: GPL-3.0-or-later
# usage: link_test.py pokemon-gen3-3ds-link.bin luma.bin oaf.bin include_dir
# The finished file must contain both programs (gen3_link.h).
import os, re, struct, sys
if not all(os.path.exists(p) for p in sys.argv[1:4]):
    print("Build the binaries first.")
    sys.exit(77) # Skipped.
data, luma, oaf = (open(p, 'rb').read() for p in sys.argv[1:4])
text = open(os.path.join(sys.argv[4], 'gen3_link.h')).read()
magic, size, *parts = struct.unpack_from('<6I', data)
assert magic == int(re.search(r'GEN3_LINK_MAGIC\s+\((0x[0-9A-Fa-f]+)', text)[1], 16), 'wrong magic'
assert size == len(data), 'wrong size'
end = 24
for (offset, length), program in zip((parts[:2], parts[2:]), (luma, oaf)):
    assert offset % 32 == 0 and offset >= end
    assert data[offset:offset + length] == program and length == len(program), 'not the same program'
    end = offset + length
print('File OK,', len(data), 'bytes')
