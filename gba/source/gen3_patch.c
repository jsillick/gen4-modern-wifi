// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Jake Sillick

// Connects the link code of the Pokemon games to gen3_tunnel.c. See gba/game.

#include "gen3_patch.h"
#include "gen3_client.h"

typedef struct
{
    char code[5];
    uint8_t revision;
    uint32_t linkMain1, linkVSync, getMultiplayerId, getSioMultiSI; // Offsets in the ROM.
    G3Vars vars;
    uint32_t rfuStartCommand, rfuCheckId, rfuSetError; // 0 without support for the Wireless Adapter.
} Game;

#define RS(c, r)              {c, r, 0x8848, 0x8BEC, 0x7E5C, 0x86BC, {0x03003070, 0x03000457, 0x03003060, 0x03004030, 1, 0, 0, 0, 0, 0, 0}, 0, 0, 0}
#define FRLG(c, r, main, vsync, id, si, start, check, error) {c, r, main, vsync, id, si, \
    {0x03003FB0, 0x03000E6B, 0x03003FA0, 0x03004F70, 0, 0x03007438, 0x03007470, 0x03005450, 0x02022854, 0x03005450 + 0x69E, 0x03005450 + 0x988}, start, check, error}

// From the symbols of the pokeruby, pokefirered and pokeemerald projects (pret). English versions.
static const Game g_games[] =
{
    RS("AXVE", 0), RS("AXVE", 1), RS("AXVE", 2),
    RS("AXPE", 0), RS("AXPE", 1), RS("AXPE", 2),
    FRLG("BPRE", 0, 0xB398, 0xB718, 0xA404, 0xB054, 0x1DFB24, 0x1E349C, 0xACBC),
    FRLG("BPRE", 1, 0xB3AC, 0xB72C, 0xA418, 0xB068, 0x1DFB94, 0x1E350C, 0xACD0),
    FRLG("BPGE", 0, 0xB398, 0xB718, 0xA404, 0xB054, 0x1DFB00, 0x1E3478, 0xACBC),
    FRLG("BPGE", 1, 0xB3AC, 0xB72C, 0xA418, 0xB068, 0x1DFB70, 0x1E34E8, 0xACD0),
    {"BPEE", 0, 0xB638, 0xB9B8, 0xA468, 0xB2E8, {0x03003170, 0x03000D73, 0x03003160, 0x03004130, 0, 0x03007868, 0x030078A0, 0x03005000, 0x02022B00, 0x03005000 + 0x9E6, 0x03005000 + 0xCD0},
     0x2E3428, 0x2E6D6C, 0xAF18}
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

// The same for functions with 4 parameters. Needs 16 bytes and keeps all of them.
static void writeJump4(uint8_t *rom, uint32_t offset, uint32_t target)
{
    static const uint16_t jump[6] = {0xB410, 0x4C02, 0x46A4, 0xBC10, 0x4760, 0x46C0}; // push {r4}, ldr r4, mov r12, r4, pop {r4}, bx r12, nop
    uint16_t *code = at(rom, offset);
    for(uint32_t i = 0; i < 6; i++) code[i] = jump[i];
    code[6] = target & 0xFFFF;
    code[7] = target >> 16;
}

// All of the functions start with push {..., lr}, except for GetSioMultiSI() and
// GetMultiplayerId() in Ruby and Sapphire.
static bool isPush(uint8_t *rom, uint32_t offset)
{
    return (*at(rom, offset) & 0xFF00) == 0xB500;
}

// The interrupt handler for the timer is always at the same distance from STWI_start_Command().
#define RFU_TIMER_OFFSET  (0x214u)

// GetMultiplayerId() of the games with wireless features. It must keep asking the library for the Wireless Adapter while
// that is in use, so only the part for the cable is changed.
static bool patchPlayerNumber(uint8_t *rom, uint32_t offset, uint32_t id)
{
    uint16_t *code = at(rom, offset);
    if(!isPush(rom, offset) || code[6] != 0x6800 || code[7] != 0x0680 || code[8] != 0x0F80 || // The number from SIOCNT.
       code[12] != 0x0128 || code[13] != 0x0400) return false;
    code[6] = 0x7800; // ldrb r0, [r0]
    code[7] = 0x46C0; // nop
    code[8] = 0x46C0;
    code[12] = (uint16_t)id;
    code[13] = (uint16_t)(id>>16);
    return true;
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
    // The Cable Club shows an error if this returns 1 on the master, which it does without a cable. With 2 players it's the
    // same as the player number.
    writeJump(rom, game->getSioMultiSI, header->getMultiplayerId | 1);
    *at(rom, game->linkVSync) = 0x4770; // bx lr. It starts the transfers and checks for the interrupts.

    if(game->rfuStartCommand != 0 && isPush(rom, game->rfuStartCommand) && isPush(rom, game->rfuCheckId) &&
       isPush(rom, game->rfuStartCommand - RFU_TIMER_OFFSET) && patchPlayerNumber(rom, game->getMultiplayerId, game->vars.id))
    {
        writeJump(rom, game->rfuStartCommand, header->rfuStartCommand | 1);
        writeJump(rom, game->rfuCheckId, header->rfuCheckId | 1);
        writeJump(rom, game->rfuStartCommand - RFU_TIMER_OFFSET, header->rfuTimer | 1);

        // Only for showing the reason of errors. Its last word is the address of the buffer.
        const uint16_t *code = at(rom, game->rfuSetError);
        if(code[10] == (game->vars.rfuError & 0xFFFF) && code[11] == game->vars.rfuError>>16) writeJump4(rom, game->rfuSetError, header->rfuSetError | 1);
    }
    else
    {
        header->vars.rfuStatus = 0;
        writeJump(rom, game->getMultiplayerId, header->getMultiplayerId | 1);
    }
    return true;
}

bool g3IsCableOnly(const uint8_t *rom)
{
    return ((const G3ClientHeader *)(rom + (G3_CLIENT_ADDR - 0x08000000)))->vars.rfuStatus == 0;
}
