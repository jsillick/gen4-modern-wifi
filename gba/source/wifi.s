@ SPDX-License-Identifier: GPL-3.0-or-later
@ The binary of gba/wifi, including zeros for its variables. CMakeLists.txt sets the path.
.section .wifi, "awx", %progbits
.align 5
.global g_wifiCode
g_wifiCode:
    .incbin WIFI_BIN
.global g_wifiCodeEnd
g_wifiCodeEnd:
