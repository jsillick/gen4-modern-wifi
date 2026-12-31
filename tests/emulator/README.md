# Emulator tests

These run the real `pokemon-modern-wifi-dsi.bin` in an emulator: [melonDS](https://github.com/melonDS-emu/melonDS), without a
window and against the simulated Wi-Fi chip and router of the PC tests (`tests/sim.c`). They are not part of the normal
build or of ctest. Build the core first (see the main README), then:

```
tests/emulator/check.py                                   # only our own DS test program, seconds
tests/emulator/check.py --roms FOLDER --saves FOLDER      # with your games, about 2 minutes
tests/emulator/check.py --roms FOLDER --quick             # without the trade, which takes longest
tests/emulator/check.py --roms FOLDER --only wfc          # only tests with this text in the game or name
```

This needs Linux on x86-64 or macOS on Apple Silicon, CMake, Python 3, a C++20 compiler, git and devkitARM. The first run downloads and builds melonDS.
Instead of the options you can set `POKEMON_ROMS` and `POKEMON_SAVES`. `--core` and `--elf` test another build of the core,
`-j` sets the number of threads (default: all cores). The exit code is 0 when everything passed.

## With games

Use your own dumps. `check.py` finds the Gen 4 and 5 games by the code in their header. A save (`.sav`) needs the name of the
game's file or of the game, such as `Platinum.sav`, and has to be past the start of the story. Without saves in another folder
it looks next to the games. It only works on copies of them. Games or saves you don't have are skipped.

| Games | Tests |
|---|---|
| Diamond, Pearl, Platinum, HeartGold, SoulSilver | the save loads in DS mode, in DSi mode and with the core, which has found its functions in the game and stays idle; the game's own Nintendo WFC connection test goes through the core |
| SoulSilver | Union Room alone and with two consoles; a trade between them |
| Black, White, Black 2, White 2 | the save loads in DS mode. The core doesn't support them |
| one of the Gen 4 games | a wrong Wi-Fi password and a damaged core, which must fail |

The Union Room tests need a SoulSilver save in front of the door of a Pokémon Center, with two different Pokémon at the start of
the party and nothing else in the way (`scripts/union-walk.txt` is the way there). Both consoles use that save. To talk to the
other player the script looks for the colours of their hair, so set `--hair OWN OTHER` if yours differ from the default.

The tests compare the screen with reference pictures. The first run takes those from the games in DS mode **without** the core.
It does so again when a game, a save or a script changed, or with `--make-refs`.

**Everything the tests make is in `build/emulator/`: pictures of the games, parts of saves, logs. Never commit any of it, or
games, saves and firmware.** After a failure see the `log.txt` and the last pictures in `build/emulator/results/`.

## How it works

| Path | Content |
|---|---|
| `check.py` | builds, runs all tests and prints the table |
| `emu/` | the program around melonDS, the chip and a small made-up network with DHCP, DNS and the server for the connection test |
| `program/` | our own DS program, which stands in for a game |
| `scripts/` | what to press in the Union Room |

The emulated consoles have no way to a real network. There is no BIOS or firmware of a console in it: melonDS brings its own
free BIOS and makes up the firmware's settings.

`build/emulator/emu` can be used alone, too. `--script -` reads the commands from the standard input, so you can play by hand:

| Command | |
|---|---|
| `run N` | N frames |
| `tap KEYS`, `press KEYS`, `release KEYS`, `touch X Y` | buttons and touch screen |
| `wait MAX COND` | until COND is true, fails after MAX frames |
| `mash KEY PAUSE MAX COND` | the same while pressing KEY |
| `expect COND` | fails if COND is not true now |
| `on 0`, `on 1`, `on all` | which of two consoles (`--two`) the next commands are for |
| `talkto OWN OTHER MAX` | walks to the other player in the Union Room, by the colours of their hair |
| `shot NAME`, `ref NAME`, `keep NAME` | saves a picture, a reference picture, or remembers one as `@NAME` |
| `savefile NAME` | writes the save |
| `print VALUES` | |

COND is `pic NAME [top\|bottom\|left] [PERCENT]` (how much may differ), `notpic ...` or `VALUE OP NUMBER` with `==`, `!=`, `>=` or `<=`.
VALUE is a name such as `connected` or `chipcmds` (see `value()` in `emu/main.cpp`), a variable of the core like `g_done`, or an address.

## Limits

* The WFC test ends where the login server would be needed.
* Gen 5 runs in DS mode only: its DSi mode needs a DSi BIOS.
* The chip, router and radio are simulations. Timing, range and the quirks of real hardware need real consoles, and so do
  Luma3DS, nds-bootstrap, TWiLight Menu++ and the 3DS version of the core.

## melonDS

melonDS is a separate project under the GPL-3.0-or-later. Nothing of its source is in this repository: the build downloads it at the fixed
commit in `CMakeLists.txt` and uses it unchanged. The melonDS project doesn't want contributions made with AI, and this code was
written with it, so please don't send any of it there.
