# SPDX-License-Identifier: GPL-3.0-or-later
# cmake -DIN=file.bin -DOUT=file.h -DNAME=array -P bin2h.cmake
file(READ "${IN}" hex HEX)
string(REGEX REPLACE "(................................)" "\\1\n" hex "${hex}")
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," hex "${hex}")
file(WRITE "${OUT}" "static const unsigned char ${NAME}[] __attribute__((aligned(4))) = {\n${hex}\n};\n")
