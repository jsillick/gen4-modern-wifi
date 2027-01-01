// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Jake Sillick

/*
    Short messages on the bottom screen.

    AgbBg gives both screens a new framebuffer every frame. We hook the call that does this and replace the one for the
    bottom screen while there is a message. So AgbBg's own picture comes back on its own.
*/

#include "message.h"
#include "svc.h"
#include "agb_bg.h"
#include "font.h"

#define MESSAGE_FRAMES  (300u) // ~5 seconds.

// The last MiB of VRAM. AgbBg clears it on start and only uses the last 0x400 bytes.
#define FRAMEBUFFER     ((u16*)0x1F500000)

// The screens are rotated: Each line in memory is a column from bottom to top.
#define SCREEN_WIDTH    (320u)
#define SCREEN_HEIGHT   (240u)
#define LINE_PIXELS     (256u) // Multiple of the biggest DMA burst size (128 bytes).
#define FB_SIZE         (SCREEN_WIDTH * LINE_PIXELS * 2)

#define FORMAT_MASK     (7u)
#define FORMAT_RGB565   (2u)
#define COLOR_WHITE     (0xFFFFu)

#define DISPLAY_BOTTOM  (1u)

// Registers saved by agbPresentHook and the arguments on the stack.
typedef struct
{
    u32 display;
    u32 buffer;
    u32 addr;
    u32 addrRight;
    u32 saved[2];
    u32 stride;
    u32 format;
    u32 select;
} PresentArgs;

static vu32 framesLeft = 0;

static void drawText(const char *text, u32 maxLength, u32 y, u32 scale)
{
    u32 length = 0;
    while(length < maxLength && text[length] != '\0' && (length + 1) * 8 * scale <= SCREEN_WIDTH) length++;

    u32 x = (SCREEN_WIDTH - length * 8 * scale) / 2;
    for(u32 i = 0; i < length; i++)
    {
        const u8 *glyph = &font[(u8)text[i] * 8];
        for(u32 col = 0; col < 8 * scale; col++, x++)
        {
            u16 *line = FRAMEBUFFER + x * LINE_PIXELS;
            for(u32 row = 0; row < 8 * scale; row++)
            {
                if(glyph[row / scale] & (0x80u >> (col / scale))) line[SCREEN_HEIGHT - 1 - (y + row)] = COLOR_WHITE;
            }
        }
    }
}

static void begin(void)
{
    framesLeft = 0;
    u32 *fb = (u32*)FRAMEBUFFER;
    for(u32 i = 0; i < FB_SIZE / 4; i++) fb[i] = 0;
}

static void end(u32 frames)
{
    // Without this the screen would show old data.
    if(svcStoreProcessDataCache(CUR_PROCESS_HANDLE, FRAMEBUFFER, FB_SIZE) == 0) framesLeft = frames;
}

void messageShow(const char *title, const char *text)
{
    begin();
    drawText(title, SCREEN_WIDTH, 96, 2);
    drawText(text, SCREEN_WIDTH, 128, 2);
    end(MESSAGE_FRAMES);
}

void messageShowLines(const char *title, const char *lines, u32 lineSize, u32 count)
{
    begin();
    drawText(title, SCREEN_WIDTH, 8, 2);
    for(u32 i = 0; i < count; i++) drawText(&lines[i * lineSize], lineSize, 40 + i * 10, 1);
    end(12 * MESSAGE_FRAMES);
}

// Called by AgbBg for each screen and frame.
void agbPresentFrame(PresentArgs *args)
{
    const u32 frames = framesLeft;
    if(args->display != DISPLAY_BOTTOM || frames == 0) return;

    // Wait until the screen is empty. The dialog is more important and it's easy to miss that the text of the
    // notice was replaced by ours.
    if(*g_agbBg.state == STATE_HOME_DIALOG || *g_agbBg.noticeState != NOTICE_CLOSED) return;
    framesLeft = frames - 1;

    args->addr      = (u32)FRAMEBUFFER;
    args->addrRight = (u32)FRAMEBUFFER;
    args->stride    = LINE_PIXELS * 2;
    args->format    = (args->format & ~FORMAT_MASK) | FORMAT_RGB565;
}
