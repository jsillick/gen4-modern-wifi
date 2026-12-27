# gen4-modern-wifi

Modern Wi-Fi (WPA2, and untested WPA) for Nintendo Wi-Fi Connection in Pokémon Gen 4 DS games (Diamond, Pearl,
Platinum, HeartGold, SoulSilver), on the 3DS and the DSi. A small
program runs on the ARM7 next to the game, joins one of the networks from the console's own settings and carries the
game's Nintendo WFC traffic over that connection.

It is a separate binary that the loaders read from the SD card. If the file is there, modern Wi-Fi is on. If it isn't,
the loaders start games as before.

| File on the SD card        | Console | Read by |
| -------------------------- | ------- | ------- |
| `sd:/_nds/gen4-modern-wifi-3ds.bin` | 3DS    | [Luma3DS](https://github.com/jsillick/Luma3DS), for DS games that the 3DS starts itself, for example cartridges. nds-bootstrap uses the copy Luma3DS leaves in memory. |
| `sd:/_nds/gen4-modern-wifi-dsi.bin` | DSi    | [nds-bootstrap](https://github.com/jsillick/nds-bootstrap), [TWiLight Menu++](https://github.com/jsillick/TWiLightMenu)'s cartridge launcher, and [hiyaCFW](https://github.com/jsillick/hiyaCFW) for cartridges started from the DSi menu. |
| `sd:/_nds/gen4-modern-wifi-gba.bin` | 3DS    | Luma3DS, for GBA games that are installed on the HOME Menu. See below. |

## GBA games

On the 3DS this also connects the link cable of Pokémon Ruby, Sapphire, Emerald, FireRed and LeafGreen (English)
wirelessly, for trades and battles between two consoles. Both need `gen4-modern-wifi-gba.bin` and Modern Wi-Fi. Start a
game on each, wait for "Link ready" on the bottom screen and use the Cable Club as with a real cable. Any two of the five
games work together as far as the games allow it. The Wireless Adapter isn't supported.

- With remote input off, the consoles talk directly to each other with the radio of the DS, which is still in the 3DS. No
  router is needed.
- With remote input on, other devices can press buttons in all GBA games. The link then uses the local network, so both
  consoles need the same one and the message is "Wi-Fi link ready".

The setting must be the same on both consoles. The code is in `gba/`.

## Online services

Nintendo's servers are gone, so the games need a replacement such as [Wiimmfi](https://wiimmfi.de/game), set as the DNS
in System Settings or in the game's Nintendo WFC settings. This project only provides the connection: what works
online is up to that service. Check its game list for the current status of each game.

## Building

Needs CMake and devkitARM (set `DEVKITARM` if it isn't in `/opt/devkitpro/devkitARM`). The same build also runs the
tests on the PC, against a simulated Wi-Fi chip and router:

```
cmake -B build && cmake --build build && ctest --test-dir build --output-on-failure
```

Copy `build/bin/gen4-modern-wifi-3ds.bin` and `build/bin/gen4-modern-wifi-dsi.bin` to `sd:/_nds/`. Each runs at a fixed
address, which is why there is one file per console (see `CMakeLists.txt`). For GBA games on the 3DS copy
`build/bin/gen4-modern-wifi-gba.bin`, too.

Then turn on Modern Wi-Fi in Rosalina's menu (3DS) or in TWiLight Menu++'s settings (3DS and DSi). Both keep the
options in `sd:/_nds/wifi_options.ini`, and without that file it stays off.

Remote input has its own files in `build/bin`, which go to `sd:/_nds/` too: `gen4-modern-wifi-input-3ds.bin` and
`gen4-modern-wifi-input-dsi.bin` (still a placeholder that does nothing). The loaders put them into their slot below the
core when the option is on (`include/ds_wifi_module.h`).

## Interface

`include/` has what the loaders need: `ds_wifi.h` (the binary's header and the shared state), `ds_wifi_twl.h` (how
Luma3DS adds it to the 3DS's DS launcher), `ds_wifi_wl.h` (nds-bootstrap's patch of the game's wireless) and
`ds_wifi_options.h` (the options file, which the menus write and the loaders read), `ds_wifi_module.h` (the option
files) and `gba_wifi.h` (how Luma3DS adds the program for GBA games to the 3DS's GBA mode). Loaders keep a copy of these
headers. `DSL_MAGIC` (GBA: `GBW_MAGIC`) doubles as the interface version: a loader ignores a binary with another one, so mismatched
versions mean no modern Wi-Fi, not a crash.

## Tests

Some optional tests need files that are not part of this repository (game code or the 3DS's DS launcher), see
`tests/CMakeLists.txt`. Never commit those.

## License

GPL-3.0-or-later, with some files under MIT or Apache-2.0 as their SPDX headers say. See `LICENSE` and `LICENSES/`.

## How this was made

I wrote this project with [Claude Code](https://claude.com/claude-code), Anthropic's AI coding assistant. Claude wrote
most of the code and the tests. I decided what to build and how it should work, reviewed the changes, and tested every
step on my own consoles (a New 3DS XL, a New 2DS XL and a DSi) with real Pokémon cartridges and ROMs. Commits that
Claude helped with have a `Co-Authored-By: Claude` line.

## Credits

* **Max Thomas** for DSiWifi, the base of the Atheros Wi-Fi driver
* **[@adlerjohn](https://github.com/adlerjohn)** for [gen4-wpa](https://github.com/adlerjohn/gen4-wpa), the base of the Nintendo WFC hooks for DS games
* **[@profi200](https://github.com/profi200)** for the TMIO driver of libn3ds
