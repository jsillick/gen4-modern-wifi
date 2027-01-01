# SPDX-License-Identifier: GPL-3.0-or-later
# usage: same_code_test.py copy original [copy original ...]
# Compares C files without comments, empty lines and the folders of includes.
import re, sys
def code(path):
    text = re.sub(r'/\*.*?\*/', '', open(path).read(), flags=re.S)
    text = re.sub(r'//.*', '', text)
    text = re.sub(r'#include "(?:.*/)?', '#include "', text)
    return [line.rstrip() for line in text.splitlines() if line.strip()]
for copy, original in zip(sys.argv[1::2], sys.argv[2::2]):
    assert code(copy) == code(original), copy + ' differs from ' + original
print('Same code')
