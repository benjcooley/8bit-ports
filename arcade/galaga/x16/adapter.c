/* Shared sound CPU and star generator, with the verified tables installed
 * in RAM bank 8. VERA reads its own copy of the graphics from VRAM. */
#define SOUND_TABLE ((const uint8_t *)0xa000u)
#include "../sound.h"
/* Use four byte-indexed spans per plane. A constant base per span
 * lets a 6502 use absolute indexed stores throughout a screen clear. */
static void clear_playfield(void);
#define GALAGA_CLEAR_INTERIOR() clear_playfield()
#include "../galaga_arcade.c"
#include "../starfield.h"

#define STRIP(base) (&galaga_video[base])
static void clear_playfield(void)
{
    uint8_t i;
    for (i = 0u; i < 224u; ++i) {
        STRIP(0x040u)[i] = 0x24u;
        STRIP(0x120u)[i] = 0x24u;
        STRIP(0x200u)[i] = 0x24u;
        STRIP(0x2e0u)[i] = 0x24u;
        STRIP(0x440u)[i] = 0u;
        STRIP(0x520u)[i] = 0u;
        STRIP(0x600u)[i] = 0u;
        STRIP(0x6e0u)[i] = 0u;
    }
}

uint8_t star_bank;

void cabinet_reset(void)
{
    sound_reset();
    reset_stars();
    galaga_reset();
}

/* The display latches object positions and star phase before the CPU tick.
 * Characters written during the tick appear on the same refresh. */
void stars_tick(void)
{
    star_bank = star_banks();
}

void cabinet_tick(uint8_t credits, uint8_t actions)
{
    advance_stars();
    galaga_frame((const uint8_t *)0xb200u, credits, actions);
}
