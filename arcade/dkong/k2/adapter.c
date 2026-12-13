/* Cold-load Wildbits K2 adapter. Rotate the monitor clockwise to put
 * the 224 by 256 playfield upright. The core keeps its board coordinates. */
#include <stdint.h>

enum {
    IO_PAGE = 1, MASTER = 0xd000, LAYERS = 0xd002, COMPARE = 0xd018,
    MAP = 0xd200, MASK = 0xd20c, TILE_SET = 0xd280, OBJECTS = 0xd900,
    PS2_INPUT = 0xd642, PS2_STATUS = 0xd644, PENDING = 0xd660,
    DMA = 0xdf00,
    PALETTES = 0x9400, SCREEN = 0xa000,
    PSG = 0xd608, PSG_MODE = 0xd6a1, IRQ_MASK = 0xd66c,
    TIMER_CTRL = 0xd650, TIMER_MATCH = 0xd654, TIMER_LIMIT = 0xd655,
    SONG = 0xba00, EFFECT = 0xba01, MOVEMENT = 0xba02, STOP = 255
};

#define BYTE_AT(address) (*(volatile uint8_t *)(address))
#define WORD_AT(address) (*(volatile uint16_t *)(address))
static void dma_run(uint8_t mode, uint16_t destination, uint8_t bank, uint16_t width, uint16_t rows, uint8_t fill)
{
    BYTE_AT(DMA) = mode;
    BYTE_AT(DMA + 1u) = fill;
    WORD_AT(DMA + 8u) = destination;
    BYTE_AT(DMA + 10u) = bank;
    WORD_AT(DMA + 12u) = width;
    WORD_AT(DMA + 14u) = rows;
    BYTE_AT(DMA) = mode | 0x80u;
    while (BYTE_AT(DMA + 1u) & 0x80u) {}
    BYTE_AT(DMA) = 0u;
}

/* A short clear preserves the first four cells in each cabinet column. */
static void blank_columns(uint16_t base, uint8_t first)
{
    WORD_AT(DMA + 18u) = 32u;
    dma_run(7u, base + first, 0u, 32u - first, 32u, 0x10u);
}

#define DK_BLANK_COLUMNS(first) blank_columns((uint16_t)dk_tiles, first)
#define DK_ZERO_BYTES(addr, length) dma_run(5u, (uint16_t)(addr), 0u, length, 0u, 0u)

/* An eight-byte descriptor names a sound and its loop point. A byte
 * write hands the entire command to the timer interrupt atomically. */
static uint8_t song, step;
static void sound_command(uint8_t command, uint8_t value);
#define EB_HW_AUDIO_COMMAND(command,value) do { \
    if (!dk_game.no_credits || (command) == DK_AUDIO_COIN) sound_command(command, value); \
} while (0)
#include "../dkong_arcade.c"

enum { COIN = 16, FALL = 17, DEATH = 18, JUMP = 19, STOMP = 20, STEP = 21 };
static void stop_sound(void)
{
    song = step = 0u;
    BYTE_AT(SONG) = STOP;
    BYTE_AT(EFFECT) = STOP;
    BYTE_AT(MOVEMENT) = STOP;
}

static void sound_command(uint8_t command, uint8_t value)
{
    switch (command) {
    case DK_AUDIO_MUSIC:
        /* A held hammer repeats the same latch. Let the loop run. */
        if (song != value) {
            song = value;
            BYTE_AT(SONG) = value ? value << 3 : STOP;
        }
        break;
    case DK_AUDIO_TUNE:
        if (value == 6u || value == 13u) BYTE_AT(EFFECT) = value << 3;
        else {
            song = 0u;
            BYTE_AT(SONG) = value << 3;
        }
        break;
    case DK_AUDIO_COIN: BYTE_AT(EFFECT) = COIN << 3; break;
    case DK_AUDIO_FALL: BYTE_AT(EFFECT) = FALL << 3; break;
    case DK_AUDIO_REWARD: BYTE_AT(EFFECT) = 13u << 3; break;
    case DK_AUDIO_DEATH:
        stop_sound();
        BYTE_AT(EFFECT) = DEATH << 3;
        break;
    case DK_AUDIO_JUMP: BYTE_AT(MOVEMENT) = JUMP << 3; break;
    case DK_AUDIO_IMPACT: BYTE_AT(MOVEMENT) = STOMP << 3; break;
    case DK_AUDIO_STEP:
        BYTE_AT(MOVEMENT) = (STEP + step) << 3;
        step = (step + 1u) & 3u;
        break;
    }
}

static void setup_sound(void)
{
    BYTE_AT(PSG_MODE) &= 0xfbu;
    BYTE_AT(PSG) = 0x9fu;
    BYTE_AT(PSG) = 0xbfu;
    BYTE_AT(PSG) = 0xdfu;
    BYTE_AT(PSG) = 0xffu;
    /* Timer 0 runs on the 25.2 MHz clock. 140 samples per refresh. */
    BYTE_AT(TIMER_CTRL) = 2u;
    WORD_AT(TIMER_LIMIT) = 3000u;
    BYTE_AT(TIMER_LIMIT + 2u) = 0u;
    BYTE_AT(TIMER_MATCH) = 1u;
    BYTE_AT(PENDING) = 0x10u;
    BYTE_AT(IRQ_MASK) = 0xefu;
    BYTE_AT(TIMER_CTRL) = 9u;
}

static uint8_t last_palette;
static void palette(void)
{
    if (dk_game.palette == last_palette) return;
    last_palette = dk_game.palette;
    /* Copy the four subpalettes to their physical CLUT addresses.
     * This leaves I/O page zero mapped throughout sample playback. */
    WORD_AT(DMA + 4u) = PALETTES + ((uint16_t)last_palette << 8);
    BYTE_AT(DMA + 6u) = 0u;
    WORD_AT(DMA + 16u) = 64u;
    WORD_AT(DMA + 18u) = 1024u;
    dma_run(3u, 0x3000u, 0xf0u, 64u, 4u, 0u);
}

/* The core draws to its packed column-major plane. Scatter one byte
 * per cell with a two-byte destination pitch, leaving the PROM-derived
 * attributes intact. Rotation turns a column into a row on the K2. */
static void tiles(void)
{
    uint16_t source = (uint16_t)dk_tiles + 64u;
    uint16_t dest = SCREEN + 168u;
    uint8_t rows = 28u;
    BYTE_AT(DMA) = 3u;
    BYTE_AT(DMA + 6u) = 0u;
    BYTE_AT(DMA + 10u) = 0u;
    WORD_AT(DMA + 12u) = 1u;
    WORD_AT(DMA + 14u) = 32u;
    WORD_AT(DMA + 16u) = 1u;
    WORD_AT(DMA + 18u) = 2u;
    do {
        WORD_AT(DMA + 4u) = source;
        WORD_AT(DMA + 8u) = dest;
        BYTE_AT(DMA) = 0x83u;
        while (BYTE_AT(DMA + 1u) & 0x80u) {}
        BYTE_AT(DMA) = 3u;
        source += 32u;
        dest += 80u;
    } while (--rows);
    BYTE_AT(DMA) = 0u;
}

static void setup_display(void)
{
    uint8_t i;
    BYTE_AT(IO_PAGE) = 0u;
    for (i = 0u; i < 16u; i += 4u) {
        BYTE_AT(TILE_SET + i + 1u) = i << 4;
        BYTE_AT(TILE_SET + i + 2u) = 1u;
    }
    /* Only rows 1..30 are displayed. The front layer clips the
     * remaining hidden rows and both ends of every visible row. */
    WORD_AT(MAP + 1u) = SCREEN + 80u;
    BYTE_AT(MAP + 4u) = 40u;
    BYTE_AT(MAP + 6u) = 30u;
    BYTE_AT(MAP) = 0x11u;
    BYTE_AT(TILE_SET + 30u) = 10u;
    BYTE_AT(MASK + 2u) = 1u;
    BYTE_AT(MASK + 3u) = 10u;
    BYTE_AT(MASK + 4u) = 40u;
    BYTE_AT(MASK + 6u) = 30u;
    BYTE_AT(MASK) = 0x11u;
    WORD_AT(LAYERS) = 0x0045u;
    BYTE_AT(MASTER) = 0x34u;
    BYTE_AT(COMPARE) = 1u;
}

typedef struct {
    uint8_t mode, low, image, bank;
    uint16_t left, top;
} k2_sprite_t;

static uint8_t previous_slots;
static void sprites(void)
{
    volatile k2_sprite_t *record = (volatile k2_sprite_t *)OBJECTS;
    const uint8_t *source = dk_sprites + 384u;
    uint8_t used = 0u;
    /* Later board records cover earlier ones. VICKY gives slot zero
     * priority, so walk the cabinet's 96 slots back to front. */
    do {
        uint8_t x, y, ink;
        source -= 4u;
        x = source[0];
        if (x <= 7u || x >= 247u) continue;
        ink = source[2];
        y = source[3];
        record->left = 56u + (uint16_t)y;
        record->top = 271u - x;
        record->image = source[1];
        record->bank = 2u + ((ink & 12u) >> 1) + (ink >> 7);
        record->mode = 0x49u | ((ink & 3u) << 1);
        ++record;
        ++used;
        /* Vertical wrap in the upright picture crosses a horizontal
         * edge in native coordinates. Place a copy on the other side. */
        if ((y < 8u || y > 248u) && used < 64u) {
            record->left = y < 8u ? 312u + y : (uint16_t)y - 200u;
            record->top = 271u - x;
            record->image = source[1];
            record->bank = 2u + ((ink & 12u) >> 1) + (ink >> 7);
            record->mode = 0x49u | ((ink & 3u) << 1);
            ++record;
            ++used;
        }
    } while (source != dk_sprites && used < 64u);
    while (previous_slots > used) {
        record->mode = 0u;
        ++record;
        --previous_slots;
    }
    previous_slots = used;
}

static uint8_t extended, released, held, switches, start, start_ticks;
static uint16_t idle_clocks;

static void reset(void)
{
    stop_sound();
    idle_clocks = 0u;
    held = switches = start = start_ticks = 0u;
    dk_reset();
}

static uint8_t read_keys(void)
{
    uint8_t tap = 0u;
    while (!(BYTE_AT(PS2_STATUS) & 1u)) {
        uint8_t key = BYTE_AT(PS2_INPUT);
        uint8_t action = 0u;
        if (key == 0xe0u) { extended = 1u; continue; }
        if (key == 0xf0u) { released = 1u; continue; }
        if (extended) {
            if (key == 0x6bu) action = DK_LEFT;
            if (key == 0x74u) action = DK_RIGHT;
            if (key == 0x75u) action = DK_UP;
            if (key == 0x72u) action = DK_DOWN;
        } else if (key == 0x29u) action = DK_JUMP;
        else if (!released) {
            if (key == 0x2eu || key == 0x21u) switches |= DK_COIN;
            if (key == 0x16u || key == 0x5au) start = DK_START_ONE;
            if (key == 0x1eu) start = DK_START_TWO;
            if (key == 0x2du) reset();
        }
        if (released) held &= (uint8_t)~action;
        else {
            held |= action;
            tap |= action;
        }
        extended = released = 0u;
    }
    if (start) {
        start_ticks = 4u;
        switches |= start;
        start = 0u;
    }
    if (start_ticks) --start_ticks;
    else switches &= DK_COIN;
    return held | tap;
}

static void idle(void)
{
    /* As in preview/timing.h, estimate spare foreground passes until
     * the board's next interrupt. Further passes repeat the same tile
     * writes and only change the byte used by the random generator. */
    static const uint16_t spare[4] = {37488u, 35888u, 37588u, 39388u};
    uint16_t cost;
    dk_idle();
    if (dk_game.mode != DK_PLAYING || dk_game.phase != 12u || !dk_board_supported()) return;
    idle_clocks += spare[dk_game.screen - 1u];
    cost = dk_game.active.extra_life ? 202u : 321u;
    if (!(dk_game.frame & 15u)) cost += (dk_game.frame & 16u) ? 191u : 181u;
    dk_game.idle_counter += (uint8_t)(idle_clocks / cost);
    idle_clocks %= cost;
}

void k2_game(void)
{
    uint8_t controls, playing;
    setup_display();
    reset();
    last_palette = 255u;
    palette();
    setup_sound();
    BYTE_AT(PENDING) = 2u;
    for (;;) {
        while (!(BYTE_AT(PENDING) & 2u)) {}
        BYTE_AT(PENDING) = 2u;
        controls = read_keys();
        playing = dk_game.mode == DK_PLAYING;
        dk_frame(controls, 0u, switches, 0x80u);
        switches &= DK_START_ONE | DK_START_TWO;
        while (dk_run_task()) {}
        idle();
        if (playing && dk_game.mode != DK_PLAYING) stop_sound();
        if (song && !dk_game.music) {
            song = 0u;
            BYTE_AT(SONG) = STOP;
        }
        palette();
        tiles();
        sprites();
    }
}
