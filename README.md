# pokemon-gen3-3ds-link

Trade, battle and use the Union Room in Pokémon Ruby, Sapphire, Emerald, FireRed and LeafGreen (English) between two
consoles of the 3DS family over your own Wi-Fi network. The games think they are connected with a Link Cable or a Wireless
Adapter.

It is one file on the SD card, `sd:/_nds/pokemon-gen3-3ds-link.bin`, for both ways to play GBA games on the 3DS hardware:

| Loader | GBA games |
| ------ | --------- |
| [Luma3DS](https://github.com/jsillick/Luma3DS) (this fork) | Installed on the HOME Menu |
| [open_agb_firm](https://github.com/jsillick/open_agb_firm) (this fork) | `.gba` files on the SD card |

Without the file, or with one for another version, the loaders start games as before.

## How to use it

1. Copy `pokemon-gen3-3ds-link.bin` to `sd:/_nds/` on both consoles and install one of the loaders above.
2. Luma3DS: turn on Modern Wi-Fi in Rosalina's menu under "DS and GBA Wi-Fi options". open_agb_firm doesn't need this.
3. Connect both consoles to the same network in System Settings. It needs WPA2 or WPA.
4. Start a game on each console and use the Cable Club as with a real cable. With Luma3DS wait for "Wi-Fi link ready" on the
   bottom screen first.

Any two of the five games work together as far as the games allow it. FireRed, LeafGreen and Emerald also find a Wireless
Adapter, so the Union Room and the other wireless features work the same way, between two consoles. While the other console runs
Ruby or Sapphire, which only know the cable, it's as if the adapter was not plugged in.

Trades, battles over the cable and wireless battles in the Direct Corner were tested on a New 3DS XL and a New 2DS XL. Union
Room battles were only tested in an emulator.

## Remote input

Other devices can press buttons at the same time, also during trades and battles, with any app for Luma3DS's InputRedirection.
It's off unless `modern_wifi = 1` and `remote_input = 1` are set in `sd:/_nds/wifi_options.ini`, which Rosalina's menu does. With Luma3DS this works in all
GBA games, with open_agb_firm in the five games above. Anyone in your network can use it while it's on. In open_agb_firm this is
new and was not tested on a console yet.

The address for the app can differ from the one that the console has in the 3DS system, for example in ftpd. To get the same one, put
it in `sd:/_nds/wifi_address.txt`, for example `192.168.1.50`, and nothing else. The games then ask the router for it. The router
decides, so it must be free and belong to your network.

It's in the same program because only one can use the Wi-Fi chip. The code that reads the packets (`gba/wifi/input_redirection.c`)
is a copy from the separate project for remote input.

## Building

Needs CMake and devkitARM (set `DEVKITARM` if it isn't in `/opt/devkitpro/devkitARM`). The same build also runs the tests on the
PC, against a simulated Wi-Fi chip and router:

```
cmake -B build && cmake --build build && ctest --test-dir build --output-on-failure
```

The result is `build/bin/pokemon-gen3-3ds-link.bin`.

Some tests need other repositories and are skipped without them: `-DLUMA_DIR=<Luma3DS>`, `-DOAF_DIR=<open_agb_firm with its
submodules>` and `-DINPUT_DIR=<pokemon-input-redirection>`.

## How it works

`gba/` has the programs and [its README](gba/README.md) explains them, `source/wifi` is the driver and the network code.

The two loaders run code in very different places, so the file contains one program for each, built from the same sources.
`include/gen3_link.h` is the header of the file, `gba_wifi.h` the interface for Luma3DS and `gba_wifi_oaf.h` the one for
open_agb_firm. `ds_wifi_options.h` reads the options file. `wifi_address.h` reads the file with the wanted address. Loaders keep a copy of these headers. The magic numbers in them double
as versions: a loader ignores a program with another one, so mismatched versions mean no Wi-Fi, not a crash.

## Older versions

This repository was called pokemon-modern-wifi and also had modern Wi-Fi for Nintendo WFC in the Gen 4 DS games. For those,
nds-bootstrap now has its own support for WPA2. The last version with our code for DS games is
[158a565](https://github.com/jsillick/pokemon-gen3-3ds-link/tree/158a565).

## License

GPL-3.0-or-later, with parts of some files under MIT, Apache-2.0 or zlib as their SPDX headers say. See `LICENSE` and `LICENSES/`.

## How this was made

I wrote this project with [Claude Code](https://claude.com/claude-code), Anthropic's AI coding assistant. Claude wrote
most of the code and the tests. I decided what to build and how it should work, reviewed the changes, and tested it on my own
consoles (a New 3DS XL and a New 2DS XL). Commits that Claude helped with have a `Co-Authored-By: Claude` line.

## Credits

* **Max Thomas** and **Daz Jones** for DSiWifi, the base of the Atheros Wi-Fi driver
* **derrek** and **[@profi200](https://github.com/profi200)** for the TMIO driver of libn3ds and for open_agb_firm
* **[Luma3DS](https://github.com/LumaTeam/Luma3DS)** for the font and **[libctru](https://github.com/devkitPro/libctru)** for the system calls of the program for Luma3DS
