# GBA games on the 3DS

`gen4-modern-wifi-gba.bin` runs next to a GBA game on the 3DS. Luma3DS adds it to AgbBg, the only process on the ARM11 in
GBA mode (`../include/gba_wifi.h`). It has these parts:

- `source/`: The main program. Shows messages on the bottom screen, presses buttons for remote input, and connects
  the game with the other console (`game_link.c`, `gen3_tunnel.c`). `gen3_patch.c` changes the game after AgbBg has
  loaded it.
- `radio/`: The radio of the DS, for the link without a router (`source/radio_link.c`). It's a part of the 3DS's Wi-Fi chip
  and only gets a clock after that chip has started its firmware, so the Wi-Fi code does that first. `ds-radio-test.bin`
  runs `radio/test.c` in any GBA game instead: Two consoles look for each other and show how well the connection works.
  Luma3DS only loads it if it replaces `gen4-modern-wifi-gba.bin`. The radio disturbs the GBA's processor, so the game stops
  it for 1 ms per frame and only then the radio is used ("Radio window" in `include/gen3_proto.h`).
- `wifi/`: The Wi-Fi code, built from here and `../source/wifi`. It has its own stack and gets some time regularly.
- `game/`: Code that is added to the game, for its own processor. It replaces `LinkMain1()`, `LinkVSync()`,
  `GetMultiplayerId()` and `GetSioMultiSI()`.

`include/gen3_proto.h` says how the game talks to the ARM11 and why it works this way.

## Tests

`../tests` runs most of it. `pc/emulator_test.c` needs a GBA emulator as well: It connects two games in mGBA with the link
test screen that is still in them, or two copies of `pc/fake_game`. After building everything (`GEN` is
`build/gen4-modern-wifi-gba`, for `gen3_client.h`):

```
make -C gba/pc/fake_game
gcc -O2 <C_DEFINES of libmgba> -iquote gba/include -iquote $GEN gba/pc/emulator_test.c gba/source/gen3_tunnel.c gba/source/gen3_patch.c <libmgba> -o emulator_test
./emulator_test game1.gba game2.gba [loss in %] [delay in ms] [screenshot prefix]
./emulator_test game.gba
```
