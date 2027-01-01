# GBA games on the 3DS

`pokemon-gen3-3ds-link.bin` contains two programs that run next to a GBA game on the 3DS (`../include/gen3_link.h`).

Luma3DS adds the first one to AgbBg, the only process on the ARM11 in GBA mode (`../include/gba_wifi.h`). It has 3 parts:

- `source/`: The main program. Shows messages on the bottom screen, presses buttons for remote input, and connects
  the game with the other console (`game_link.c`, `gen3_tunnel.c` for the cable, `gen3_rfu.c` for the Wireless
  Adapter). `gen3_patch.c` changes the game after AgbBg has loaded it.
- `wifi/`: The Wi-Fi code, built from here and `../source/wifi`. It has its own stack and gets some time regularly.
- `game/`: Code that is added to the game, for its own processor. It replaces `LinkMain1()`, `LinkVSync()`,
  `GetMultiplayerId()` and `GetSioMultiSI()`, and for the Wireless Adapter `STWI_start_Command()`, `STWI_intr_timer()` and
  `AgbRFU_checkID()`.

open_agb_firm runs the second one alone on a CPU core (`../include/gba_wifi_oaf.h`). `oaf/main.c` replaces `source/main.c` there,
most of the rest is the same.

`include/gen3_proto.h` says how the game talks to the ARM11 and why it works this way.

With `-DGEN3_LINK_LOG=ON` for the top `CMakeLists.txt` it shows the reason of a communication error of the Wireless
Adapter on the bottom screen, and broadcasts everything the game does with it to the local network. `pc/rfu_log.py` on a
computer shows that. This is only for finding errors.

## Tests

`../tests` runs most of it. `pc/emulator_test.c` needs a GBA emulator as well: It connects two games in mGBA with the link
test screen that is still in them, or two copies of a game in `pc/fake_game` (one for the cable, one for the Wireless
Adapter). With a script it presses buttons instead, to play the real games. After building everything (`GEN` is
`build/programs`, for `gen3_client.h`):

```
make -C gba/pc/fake_game
gcc -O2 <C_DEFINES of libmgba> -iquote gba/include -iquote $GEN gba/pc/emulator_test.c gba/source/gen3_{tunnel,rfu,patch}.c <libmgba> -o emulator_test
./emulator_test game1.gba game2.gba [loss in %] [delay in ms] [screenshot prefix] [script] [save 1] [save 2]
```
