#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Turns the simulated chip + WPA2 router of tests/sim.c into the body of a C++ struct, so that each
# emulated console can have its own. Usage: make_chip.py <sim.c> <out.inc>
import re, sys
src = open(sys.argv[1]).read().split('\n')
def find(start): return next(i for i, l in enumerate(src) if l.startswith(start))
def one(s, a, b):
    assert s.count(a) == 1, (a, s.count(a)); return s.replace(a, b)
body = '\n'.join(src[find('// ---- AES (encryption only'):find('static bool noBlockWrites')])
body = re.sub(r'#ifdef __ARM11__.*?#endif\n', '', body, flags=re.S)
# State inside functions becomes state of the struct.
body = one(body, 'static u16 channel; static u8 filter;', '')
body = one(body, '{ static u32 first = 0; if(first', '{ if(first')
body = one(body, 'static const u8 nonce[32];', 'static const u8 nonce[32] = {0};')
body = one(body, 'fromHost(&tx[f])', 'onHost(&tx[f])')
body = one(body, 'Nintendo 3DS', 'Nintendo DSi') # DHCP host name of the DSi binary
body = re.sub(r'(?m)^static ', '', body)
body = re.sub(r'([;}]) static ', r'\1 ', body)
body = one(body, 'const u8 MAC[6] = {', 'u8 MAC[6] = {') # The console's own one
body = one(body, ', AP[6] = {', '; const u8 AP[6] = {')
body = one(body, ', OURS[4] = {', '; u8 OURS[4] = {') # The address from DHCP, too
open(sys.argv[2], 'w').write('u16 channel = 0; u8 filter = 0; u32 first = 0;\n' + body + '\n')
