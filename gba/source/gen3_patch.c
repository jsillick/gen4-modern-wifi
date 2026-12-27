/*
*   This file is part of Luma3DS
*   Copyright (C) 2016-2021 Aurora Wright, TuxSH
*
*   This program is free software: you can redistribute it and/or modify
*   it under the terms of the GNU General Public License as published by
*   the Free Software Foundation, either version 3 of the License, or
*   (at your option) any later version.
*
*   This program is distributed in the hope that it will be useful,
*   but WITHOUT ANY WARRANTY; without even the implied warranty of
*   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
*   GNU General Public License for more details.
*
*   You should have received a copy of the GNU General Public License
*   along with this program.  If not, see <http://www.gnu.org/licenses/>.
*
*   Additional Terms 7.b and 7.c of GPLv3 apply to this file:
*       * Requiring preservation of specified reasonable legal notices or
*         author attributions in that material or in the Appropriate Legal
*         Notices displayed by works containing it.
*       * Prohibiting misrepresentation of the origin of that material,
*         or requiring that modified versions of such material be marked in
*         reasonable ways as different from the original version.
*/


// Connects the link code of the Pokemon games to gen3_tunnel.c. See gba/game.

#include "gen3_patch.h"
#include "gen3_client.h"

typedef struct
{
    char code[5];
    uint8_t revision;
    uint32_t linkMain1, linkVSync, getMultiplayerId, getSioMultiSI; // Offsets in the ROM.
    G3Vars vars;
} Game;

#define RS(c, r)              {c, r, 0x8848, 0x8BEC, 0x7E5C, 0x86BC, {0x03003070, 0x03000457, 0x03003060, 0x03004030, 1}}
#define FRLG(c, r, main, vsync, id, si) {c, r, main, vsync, id, si, {0x03003FB0, 0x03000E6B, 0x03003FA0, 0x03004F70, 0}}

// From the symbols of the pokeruby, pokefirered and pokeemerald projects (pret). English versions.
static const Game g_games[] =
{
    RS("AXVE", 0), RS("AXVE", 1), RS("AXVE", 2),
    RS("AXPE", 0), RS("AXPE", 1), RS("AXPE", 2),
    FRLG("BPRE", 0, 0xB398, 0xB718, 0xA404, 0xB054), FRLG("BPRE", 1, 0xB3AC, 0xB72C, 0xA418, 0xB068),
    FRLG("BPGE", 0, 0xB398, 0xB718, 0xA404, 0xB054), FRLG("BPGE", 1, 0xB3AC, 0xB72C, 0xA418, 0xB068),
    {"BPEE", 0, 0xB638, 0xB9B8, 0xA468, 0xB2E8, {0x03003170, 0x03000D73, 0x03003160, 0x03004130, 0}}
};

static uint16_t *at(uint8_t *rom, uint32_t offset)
{
    return (uint16_t *)(rom + offset);
}

// ldr r3, [pc, #0]; bx r3; .word target. All of the functions are aligned to 4 bytes.
static void writeJump(uint8_t *rom, uint32_t offset, uint32_t target)
{
    uint16_t *code = at(rom, offset);
    code[0] = 0x4B00;
    code[1] = 0x4718;
    code[2] = target & 0xFFFF;
    code[3] = target >> 16;
}

// All of the functions start with push {..., lr}, except for GetSioMultiSI() and
// GetMultiplayerId() in Ruby and Sapphire.
static bool isPush(uint8_t *rom, uint32_t offset)
{
    return (*at(rom, offset) & 0xFF00) == 0xB500;
}

bool g3Patch(uint8_t *rom, uint32_t room)
{
    const uint32_t offset = G3_CLIENT_ADDR - 0x08000000;
    if(room < offset + sizeof(gen3_client_bin)) return false;

    const Game *game = 0;
    for(uint32_t i = 0; i < sizeof(g_games) / sizeof(g_games[0]); i++)
    {
        const Game *g = &g_games[i];
        if(rom[0xAC] == g->code[0] && rom[0xAD] == g->code[1] && rom[0xAE] == g->code[2] && rom[0xAF] == g->code[3] &&
           rom[0xBC] == g->revision) game = g;
    }
    // Changed games can have the same code. It must at least look like the functions are there.
    if(game == 0 || !isPush(rom, game->linkMain1) || !isPush(rom, game->linkVSync)) return false;
    for(uint32_t i = 0; i < sizeof(gen3_client_bin); i++) if(rom[offset + i] != 0xFF) return false;

    for(uint32_t i = 0; i < sizeof(gen3_client_bin); i++) rom[offset + i] = gen3_client_bin[i];
    G3ClientHeader *header = (G3ClientHeader *)(rom + offset);
    header->vars = game->vars;

    writeJump(rom, game->linkMain1, header->linkMain1 | 1);
    writeJump(rom, game->getMultiplayerId, header->getMultiplayerId | 1);
    // The Cable Club shows an error if this returns 1 on the master, which it does without a cable. With 2 players it's the
    // same as the player number.
    writeJump(rom, game->getSioMultiSI, header->getMultiplayerId | 1);
    *at(rom, game->linkVSync) = 0x4770; // bx lr. It starts the transfers and checks for the interrupts.
#ifdef DS_RADIO_TEST
    // Counts in KEYCNT once per frame, so the ARM11 can see that the game runs.
    static const uint16_t count[10] =
    {
        0x4903, // ldr r1, =0x4000132
        0x8808, // ldrh r0, [r1]
        0x3001, // add r0, #1
        0x0600, // lsl r0, #24
        0x0E00, // lsr r0, #24
        0x8008, // strh r0, [r1]
        0x4770, // bx lr
        0x46C0, // nop
        0x0132, 0x0400
    };
    for(uint32_t i = 0; i < 10; i++) at(rom, game->linkVSync)[i] = count[i];
#endif
    return true;
}
