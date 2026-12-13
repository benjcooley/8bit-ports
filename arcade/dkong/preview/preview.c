/* Desktop display, audio and input adapter for the portable core. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <SDL.h>
static uint8_t invincible;
#define DK_INVINCIBLE (invincible && dk_game.mode == DK_PLAYING)
static void audio_command(uint8_t command, uint8_t value);
/* The coin switch still sounds while the cabinet is in its silent demo. */
#define EB_HW_AUDIO_COMMAND(command, value) do { \
    if (!dk_game.no_credits || (command) == DK_AUDIO_COIN) audio_command(command, value); \
} while (0)
#include "../dkong_arcade.c"
#include "timing.h"

enum { WIDTH = 224, HEIGHT = 256, LEFT = 16, HZ = 60 };
#include "audio.h"
enum { PLAY = 12, DEATH = 13, TURN_END = 14, GAME_OVER = 16,
       CHECK_SCORE = 20, NAME_ENTRY = 21, BOARD_CLEAR = 22 };
enum { CREDIT_FRAMES = 2 * 32 }; /* Two complete 1UP blink cycles. */
static unsigned start_delay;
static uint8_t start_mask, start_ticks;
static unsigned idle_clocks;
static uint8_t glyphs[2][2048], objects[2][2][2048], colors[3][256];
static uint32_t palette[256], screen[HEIGHT][WIDTH];

static int load_graphics(void)
{
    static const uint8_t level[8] = { 0, 33, 71, 104, 151, 184, 222, 255 };
    if (!fread(glyphs, sizeof glyphs, 1, stdin) ||
        !fread(objects, sizeof objects, 1, stdin) ||
        !fread(colors, sizeof colors, 1, stdin)) return 0;
    for (unsigned i = 0; i < 256; ++i) {
        /* Active-low PROM nibbles, approximate RGB resistor weights. */
        uint8_t rgb = (uint8_t)~((colors[0][i] << 4) | colors[1][i]);
        palette[i] = 0xff000000u | ((uint32_t)level[rgb >> 5] << 16)
                     | (level[(rgb >> 2) & 7] << 8) | ((rgb & 3) * 85u);
    }
    return 1;
}

/* Keep the preview's status text out of the reference tile buffer. */
static void notice_line(unsigned top, const char *text)
{
    unsigned left = (WIDTH - (unsigned)strlen(text) * 8u) / 2u;
    for (; *text; ++text, left += 8) {
        if (*text == ' ') continue;
        unsigned code = 0x11u + (unsigned)(*text - 'A');
        for (unsigned x = 0; x < 8; ++x) {
            unsigned at = code * 8 + 7 - x;
            unsigned bits = glyphs[0][at] | glyphs[1][at];
            for (unsigned y = 0; y < 8; ++y)
                if (bits & (128u >> y)) screen[top + y][left + x] = 0xffffffffu;
        }
    }
}

/* The rotated display counts tile columns from the right. Each chip
 * byte holds one vertical strip, with the top pixel in bit 7. */
static void draw(void)
{
    unsigned bank = (dk_game.palette & 3u) * 64u;
    for (unsigned x = 0; x < WIDTH; ++x) {
        unsigned column = 255u - LEFT - x;
        for (unsigned y = 0; y < HEIGHT; y += 8) {
            unsigned cell = (column >> 3) * 32 + y / 8;
            unsigned at = dk_tiles[cell] * 8 + (column & 7);
            unsigned group = colors[2][((cell >> 2) & 0xe0) | (cell & 31)];
            for (unsigned row = 0; row < 8; ++row) {
                unsigned bit = 7 - row;
                unsigned pen = ((glyphs[0][at] >> bit) & 1) | (((glyphs[1][at] >> bit) & 1) << 1);
                screen[y + row][x] = palette[bank + (group & 15) * 4 + pen];
            }
        }
    }

    /* Later slots cover earlier ones. The screen is rotated. Within a sprite
     * the graphics bytes run from the rightmost column to the leftmost.
     * Image bit 7 reverses that order. Palette bit 7 flips the rows.
     * Each chip holds eight rows of a plane. Pen zero is transparent. */
    for (int slot = 0; slot < 96; ++slot) {
        const uint8_t *s = &dk_sprites[slot * 4];
        int left = s[0] - LEFT - 7;
        if (left <= -16 || left >= WIDTH) continue;
        unsigned base = bank + (s[2] & 15) * 4;
        for (int x = 0; x < 16; ++x) {
            if (left + x < 0 || left + x >= WIDTH) continue;
            unsigned at = (s[1] & 0x7f) * 16 + ((s[1] & 0x80) ? x : 15 - x);
            for (int y = 0; y < 16; ++y) {
                int row = (s[2] & 0x80) ? 15 - y : y;
                int bit = 7 - (row & 7);
                unsigned pen = ((objects[0][row / 8][at] >> bit) & 1)
                               | (((objects[1][row / 8][at] >> bit) & 1) << 1);
                if (pen) screen[(uint8_t)(s[3] + y - 8)][left + x] = palette[base + pen];
            }
        }
    }
    if (dk_game.mode == DK_PLAYING && dk_game.phase == 10 && !dk_board_supported()) {
        notice_line(72, "UNKNOWN BOARD");
        notice_line(88, "R RESTART   ESC EXIT");
    }
}

static void tick(uint8_t controls, uint8_t switches)
{
    uint8_t previous_mode = dk_game.mode;
    dk_frame(controls, 0, switches, 0x80);
    while (dk_run_task()) {}
    dk_idle();
    if (dk_game.mode == DK_PLAYING && dk_game.phase == PLAY) {
        for (unsigned n = extra_idle_passes(&idle_clocks); n; --n) dk_idle();
    }
    /* The next attract loop is silent even after a timed-out turn. */
    if (previous_mode == DK_PLAYING && dk_game.mode != DK_PLAYING)
        audio_reset();
    /* $011C clears the music latch without emitting a new song. */
    if (mixer.song && !dk_game.music) {
        mixer.song = 0;
        sweep.count = 0;
        music_reset();
    }
}

static void power_on(void)
{
    start_delay = start_ticks = start_mask = 0;
    idle_clocks = 0;
    audio_reset();
    dk_reset();
    tick(0, 0);
}

/* Only the desktop shortcut schedules Start. Manual coin play always
 * waits for the button, and all credit graphics come from the core. */
static void insert_credit(void)
{
    power_on();
    tick(0, DK_COIN);
    start_delay = CREDIT_FRAMES + 1;
}

static void credit_step(uint8_t switches)
{
    /* A manual second credit cancels the desktop one-player shortcut.
     * Hold either Start switch over the cabinet's ignored redraw tick. */
    if (switches & (DK_COIN | DK_START_TWO)) start_delay = 0;
    if (switches & (DK_START_ONE | DK_START_TWO)) {
        start_mask = switches & (DK_START_ONE | DK_START_TWO);
        start_ticks = 4;
    }
    if (start_ticks) {
        switches |= start_mask;
        --start_ticks;
    } else if (start_delay > 1) --start_delay;
    else if (start_delay) switches |= DK_START_ONE;
    tick(0, switches);
    if (dk_game.mode == DK_PLAYING) start_delay = start_ticks = 0;
}

static int press_start(void)
{
    for (int i = 0; i < 16 && dk_game.mode != DK_PLAYING; ++i)
        credit_step(DK_START_ONE);
    return dk_game.mode == DK_PLAYING;
}

static int start(void)
{
    insert_credit();
    return press_start() && !dk_game.credits;
}

/* Only an invalid screen should stop the tick loop. Last-life, ranking
 * and player handoff phases all run on the regular cabinet clock. */
static int stopped(void)
{
    return dk_game.mode == DK_PLAYING && dk_game.phase == 10 && !dk_board_supported();
}

static int fast_forward(void)
{
    if (start_delay && !press_start()) return 0;
    for (int i = 0; i < 1400 && dk_game.phase < PLAY && !stopped(); ++i) tick(0, 0);
    if (stopped()) return 1;
    /* Drop skipped sounds. Start with the board's current music latch. */
    audio_reset();
    audio_command(DK_AUDIO_MUSIC, dk_game.music);
    return dk_game.phase == PLAY && dk_stage.player.active;
}

static int restart(int fast)
{
    insert_credit();
    return !fast || fast_forward();
}

/* Desktop practice shortcut. Keep a fresh game's score and lives.
 * Enter through the real height display, setup and spawn countdown. */
static int start_second_board(uint8_t level)
{
    if (!start()) return 0;
    for (int i = 0; i < 1100 && dk_game.phase != 8; ++i) tick(0, 0);
    if (dk_game.phase != 8) return 0;
    dk_game.active.level = level;
    dk_game.active.stage_index = level == 2 ? 3 : 6;
    dk_game.active.height = 1;
    dk_game.screen = dk_boards[dk_game.active.stage_index];
    audio_reset();
    tick(0, 0);
    return dk_game.phase == 10 && dk_game.active.height == 2;
}

static void play_step(uint8_t controls)
{
    if (!stopped()) tick(controls, 0);
}

/* Upright controls belong to the current player. The top face button
 * (SDL Y, SNES X) is the second Start switch, matching the X16 adapter.
 * A coin works during play too, including the game-over countdown. */
static void cabinet_step(const uint8_t *keys, const uint8_t *pad)
{
    uint8_t controls = 0, switches = 0;
    if (keys[SDL_SCANCODE_RIGHT] || pad[SDL_CONTROLLER_BUTTON_DPAD_RIGHT]) controls |= DK_RIGHT;
    if (keys[SDL_SCANCODE_LEFT] || pad[SDL_CONTROLLER_BUTTON_DPAD_LEFT]) controls |= DK_LEFT;
    if (keys[SDL_SCANCODE_UP] || pad[SDL_CONTROLLER_BUTTON_DPAD_UP]) controls |= DK_UP;
    if (keys[SDL_SCANCODE_DOWN] || pad[SDL_CONTROLLER_BUTTON_DPAD_DOWN]) controls |= DK_DOWN;
    if (keys[SDL_SCANCODE_SPACE] || pad[SDL_CONTROLLER_BUTTON_A] ||
        pad[SDL_CONTROLLER_BUTTON_B] || pad[SDL_CONTROLLER_BUTTON_X]) controls |= DK_JUMP;
    if (keys[SDL_SCANCODE_5] || keys[SDL_SCANCODE_C] ||
        pad[SDL_CONTROLLER_BUTTON_BACK]) switches |= DK_COIN;
    if (keys[SDL_SCANCODE_1] || keys[SDL_SCANCODE_RETURN] ||
        pad[SDL_CONTROLLER_BUTTON_START]) switches |= DK_START_ONE;
    if (keys[SDL_SCANCODE_2] || pad[SDL_CONTROLLER_BUTTON_Y]) switches |= DK_START_TWO;
    if (dk_game.mode != DK_PLAYING) credit_step(switches);
    else if (!stopped()) tick(controls, switches);
}

static void toggle_invincibility(void)
{
    invincible = !invincible;
    /* A long fall can already be marked fatal before touching down. */
    if (DK_INVINCIBLE && dk_game.phase == PLAY) dk_stage.motion.fatal = 0;
    /* Switching practice during the timeout grace period also changes
     * whether the warning is still relevant. */
    if (dk_game.mode == DK_PLAYING && dk_game.phase == PLAY &&
        dk_game.timeout && dk_game.music == 3)
        audio_command(DK_AUDIO_MUSIC, dk_game.music);
}

static void update_title(SDL_Window *window, int muted)
{
    char title[140];
    if (dk_game.mode != DK_PLAYING) {
        SDL_SetWindowTitle(window, start_delay
            ? "Donkey Kong | 1 start now | 5 add credit | F skip | A attract | Esc exit"
            : "Donkey Kong | 5 coin | 1 solo | 2 two players | R play now | Esc exit");
        return;
    }
    const char *state = "A attract | F skip";
    if (stopped()) state = "Unknown board";
    else if (dk_game.phase == NAME_ENTRY) state = "Initials | Left/Right | Space selects";
    else if (dk_game.phase >= GAME_OVER && dk_game.phase <= GAME_OVER + 1) state = "Game over";
    else if (dk_game.phase == PLAY) {
        if (dk_game.screen == 2) state = "Conveyors | A attract";
        else if (dk_game.screen == 3) state = "Elevators | A attract";
        else if (dk_game.screen == 4) state = "Rivets | A attract";
        else state = "Girders | A attract";
    }
    snprintf(title, sizeof title, "Donkey Kong | %uUP | %s | %s | M %s | R restart | Esc exit",
             dk_game.turn + 1u, state, invincible ? "INVINCIBLE (I)" : "I invincibility",
             muted ? "unmute" : "mute");
    SDL_SetWindowTitle(window, title);
}

static int capture(const char *path)
{
    draw();
    SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormatFrom(
        screen, WIDTH, HEIGHT, 32, sizeof screen[0], SDL_PIXELFORMAT_ARGB8888);
    if (!surface) return 0;
    int saved = SDL_SaveBMP(surface, path);
    SDL_FreeSurface(surface);
    printf("%s  player=(%u,%u) phase=%u lives=%u\n", path, dk_stage.player.x,
           dk_stage.player.y, dk_game.phase, dk_game.active.lives);
    return saved == 0;
}

/* At spawn and for this short walk the player's hat lies over blank tiles.
 * Check the rendered sprite as well as the core's position. */
static int player_visible(void)
{
    unsigned x = dk_stage.player.x, y = dk_stage.player.y;
    if (x < LEFT || x >= LEFT + WIDTH || y < 8) return 0;
    if (dk_sprites[19 * 4] != x || dk_sprites[19 * 4 + 3] != y) return 0;
    for (unsigned row = y - 8; row < y; ++row)
        if (screen[row][x - LEFT] == palette[dk_game.palette * 64 + 10]) return 1;
    return 0;
}

/* A correct sprite list alone cannot catch a reversed graphics decoder.
 * At spawn both of Kong's elbows and feet extend outward. Pauline and
 * the player face right, even though their image flip bits differ. */
static int check_facing(void)
{
    const uint32_t *pens = &palette[dk_game.palette * 64];
    /* The life icon is tile $FF. It shares the player's color group,
     * but the two character chips are separate from the sprite chips. */
    for (int x = 8; x <= 16; x += 8) {
        if (screen[24][x + 2] != pens[10] || screen[26][x + 2] != pens[9] ||
            screen[31][x + 2] != pens[11]) {
            fputs("Unexpected cap, face or boot color in the lives display\n", stderr);
            return 0;
        }
    }
    if (screen[65][25] != pens[33] || screen[65][61] != pens[33] ||
        screen[82][25] != pens[34] || screen[82][62] != pens[34]) {
        fputs("Kong's arms or feet are misaligned at spawn\n", stderr);
        return 0;
    }
    if (screen[40][91] != pens[38] || screen[37][101] != pens[37]) {
        fputs("Pauline should have hair on the left and face right\n", stderr);
        return 0;
    }
    if (screen[236][43] != pens[11] || screen[236][53] != pens[9]) {
        fputs("The player should face right at spawn\n", stderr);
        return 0;
    }
    return 1;
}

static int check_jump(void)
{
    for (int i = 0; i < 200 && dk_game.phase != 7; ++i) tick(0, 0);
    for (int i = 0; i < 180; ++i) tick(0, 0);
    if (dk_game.phase != 7 || !capture("opening.bmp")) return 0;
    /* On the second bounce Kong crosses in front of Pauline's shoe.
     * Reversing sprite priority leaves her shoe (pen 41) over his head. */
    for (int i = 0; i < 400 && !(dk_game.intro == 6 && dk_game.jumps == 4 &&
             dk_game.bounce == 9); ++i) tick(0, 0);
    if (!capture("overlap.bmp") || screen[54][99] != palette[2 * 64 + 30]) {
        fputs("Kong should cover Pauline's shoe during the opening\n", stderr);
        return 0;
    }
    for (int i = 0; i < 800 && dk_game.phase != 10; ++i) tick(0, 0);
    if (dk_game.phase != 10 || !capture("height.bmp")) return 0;
    if (!fast_forward() || !capture("spawn.bmp") || !player_visible()) return 0;
    if (!check_facing()) return 0;
    uint8_t origin = dk_stage.player.x, ground = dk_stage.player.y;
    for (int i = 0; i < 30; ++i) tick(DK_RIGHT, 0);
    if (dk_stage.player.x <= origin || !capture("walk.bmp") || !player_visible()) return 0;
    tick(DK_JUMP, 0);
    for (int i = 0; i < 20; ++i) tick(0, 0);
    if (dk_stage.player.y >= ground || !capture("jump.bmp") || !player_visible()) return 0;
    for (int i = 0; i < 40; ++i) tick(0, 0);
    return dk_stage.player.y == ground && !dk_stage.motion.airborne;
}

/* Replay the same one-credit opening from reset, without the jump. The
 * barrel timer runs while the player walks and climbs. Every observation
 * below uses the output of a completed frame, never a state injection. */
static int check_ladder(void)
{
    if (!restart(1)) return 0;
    for (int frame = 1; frame <= 400; ++frame) {
        tick(dk_stage.player.x < 203 ? DK_RIGHT : DK_UP, 0);
        if (dk_game.phase != PLAY) return 0;
        const dk_barrel_t *first = &dk_stage.barrel[0];
        const dk_barrel_t *second = &dk_stage.barrel[1];
        switch (frame) {
        case 27:
            if (first->active != 1 || !first->blue || !first->wild ||
                dk_sprites[32 * 4] != first->x || !capture("throw.bmp")) return 0;
            break;
        case 124:
            if (first->y <= 100 || second->active != 1 || second->wild ||
                dk_sprites[33 * 4] != second->x || !capture("barrels.bmp")) return 0;
            break;
        case 210:
            if (dk_stage.player.x != 203 || dk_stage.player.y != 235) return 0;
            break;
        case 221:
            if (dk_stage.oil_lit || !first->active || !dk_stage.motion.climbing ||
                !capture("oil-approach.bmp")) return 0;
            break;
        case 222:
            if (!dk_stage.oil_lit || dk_stage.ignite != 3 || first->active ||
                first->x || dk_sprites[32 * 4] ||
                !capture("oil-contact.bmp")) return 0;
            printf("Oil lit on tick %d, ignition request %u\n", frame, dk_stage.ignite);
            break;
        case 223:
            if (dk_stage.oil.height != 2 || dk_sprites[74 * 4 + 1] != 0x42 ||
                !capture("flame.bmp")) return 0;
            break;
        case 242:
            if (!dk_stage.motion.climbing || dk_stage.player.y >= 235 ||
                !capture("climb.bmp")) return 0;
            break;
        case 267:
            if (dk_stage.motion.climbing || dk_stage.player.x != 203 ||
                dk_stage.player.y != 211 || !capture("ladder-top.bmp")) return 0;
            break;
        case 283:
            if (!dk_stage.fire_request || dk_stage.fire_count) return 0;
            break;
        case 284:
            if (dk_stage.fire_request || !dk_stage.fireball[0].launch ||
                dk_sprites[52 * 4] != 39 || dk_sprites[52 * 4 + 3] != 232) return 0;
            break;
        case 300:
            if (dk_stage.oil.height || dk_stage.fire_count != 1 ||
                !capture("fireball-launch.bmp")) return 0;
            break;
        case 400:
            if (dk_stage.fireball[0].launch || dk_sprites[52 * 4] != 97 ||
                dk_sprites[52 * 4 + 3] != 238 || !capture("fireball-walk.bmp")) return 0;
            break;
        }
    }
    return 1;
}

/* Stay on the starting tile. The opening barrel should take one life on
 * each attempt. Observe the core's countdown and sprite orientation at
 * the original animation boundaries rather than skipping the sequence. */
static int check_lives(void)
{
    const uint8_t *sprite = &dk_sprites[19 * 4];
    if (!restart(1) || dk_game.active.lives != 3) return 0;
    for (int lives = 3; lives > 0; --lives) {
        for (int i = 0; i < 198; ++i) play_step(0);
        if (dk_game.phase != DEATH || dk_stage.player.active ||
            dk_game.active.lives != lives || dk_game.wait_high != 64) return 0;
        if (lives == 3 && !capture("hit.bmp")) return 0;
        for (int i = 0; i < 64; ++i) play_step(0);
        if ((sprite[1] & 127) != 0x78) return 0;
        for (int i = 0; i < 8; ++i) play_step(0);
        if ((sprite[1] & 127) != 0x79) return 0;
        if (lives == 3 && !capture("death-spin.bmp")) return 0;
        for (int i = 0; i < 96; ++i) play_step(0);
        if ((sprite[1] & 127) != 0x7a || dk_game.wait_high != 128) return 0;
        if (lives == 3 && !capture("death-final.bmp")) return 0;
        for (int i = 0; i < 128; ++i) play_step(0);
        if (dk_game.phase != TURN_END || dk_game.active.lives != lives) return 0;
        if (lives == 1) break;
        play_step(0);
        if (dk_game.phase != 8 || dk_game.active.lives != lives - 1) return 0;
        play_step(0);
        if (dk_game.phase != 10) return 0;
        for (int i = 0; i < 160; ++i) play_step(0);
        if (dk_game.phase != 11) return 0;
        for (int i = 0; i < 64; ++i) play_step(0);
        if (dk_game.phase != PLAY || !dk_stage.player.active) return 0;
        if (lives == 3 && (!capture("respawn.bmp") || !player_visible())) return 0;
    }
    play_step(0);
    if (dk_game.phase != GAME_OVER || dk_game.active.lives || dk_tiles[0x296] != 0x17 ||
        !capture("last-life.bmp")) return 0;
    for (int i = 0; i < 192; ++i) play_step(0);
    if (dk_game.phase != CHECK_SCORE) return 0;
    play_step(0);
    if (dk_game.mode != DK_ATTRACT || dk_game.credits || !dk_game.no_credits ||
        mixer.song || music_busy() || sampled_busy() || sweep.count) return 0;
    return restart(1) && dk_game.active.lives == 3 &&
           !dk_stage.oil_lit && !dk_stage.barrel[0].active &&
           capture("restart.bmp") && player_visible();
}

#include "check_cabinet.h"
#include "check_audio.h"

/* Start immediately after the practice ascent reaches the top of the
 * girders. Cross each beam once, alternating the outside ladders. */
static int check_rivet_route(int sound)
{
    static const uint16_t route[][2] = {
        {DK_LEFT, 54},   {DK_UP, 97}, {DK_RIGHT, 286}, {DK_UP, 96},
        {DK_LEFT, 262},  {DK_UP, 96}, {DK_RIGHT, 238}, {DK_UP, 96},
        {DK_LEFT, 192}
    };
    static const uint16_t removed[8] = {223, 379, 593, 749, 939, 1095, 1261, 1417};
    unsigned frame = 0, count = 0, calls = 0;
    int16_t pcm[AUDIO_FRAME];
    for (unsigned i = 1; i <= 505; ++i) {
        play_step(0);
        if (sound) {
            static const unsigned onsets[] = {108, 151, 194};
            int active = sampled_busy();
            audio_render(pcm);
            if (sampled_busy() && !active) {
                if (calls >= 3 || i != onsets[calls] || !pcm_peak(pcm)) return 0;
                ++calls;
            }
            if (i == 105 && (!mixer.sample_cursor || music_busy())) return 0;
            if (i == 226 && (mixer.sample_cursor || calls != 3)) return 0;
            if (pcm_peak(pcm) >= 32767) return 0;
        }
        if (i == 1 && (dk_game.tune != 7 || !capture("heart.bmp"))) return 0;
        if (i == 105 && !capture("separation.bmp")) return 0;
        if (i == 281 && !capture("second-height.bmp")) return 0;
    }
    if (!capture("rivets.bmp")) return 0;
    if (dk_game.screen != 4 || dk_game.phase != PLAY ||
        dk_stage.player.x != 63 || dk_stage.player.y != 240) return 0;
    for (unsigned i = 0; i < sizeof route / sizeof route[0]; ++i) {
        for (unsigned j = 0; j < route[i][1]; ++j) {
            if (dk_game.phase != PLAY) return 0;
            play_step((uint8_t)route[i][0]);
            ++frame;
            if (sound) {
                audio_render(pcm);
                if (sampled_busy() || pcm_peak(pcm) >= 32767) return 0;
                if (count < 8 && frame == removed[count] && chime.frames != 3) return 0;
                if (count && frame == removed[count - 1] + 1u && !chime.cursor) return 0;
            }
            if (count < 8 && frame == removed[count]) ++count;
            if (dk_stage.fixtures[DK_RIVET_COUNT] != 8 - count) return 0;
        }
    }
    if (dk_game.phase != BOARD_CLEAR || dk_game.active.lives != 3 ||
        dk_stage.player.x != 74 || dk_stage.player.y != 80 || count != 8) return 0;
    for (unsigned i = 1; i <= 993; ++i) {
        play_step(0);
        if (sound && i == 1 && (chime.cursor || chime.frames || music_state.command != 14))
            return 0;
        if (i == 241 && !capture("collapse.bmp")) return 0;
        if (i == 353 && !capture("reunion.bmp")) return 0;
    }
    return dk_game.active.level == 2 && dk_game.screen == 1 && dk_game.phase == PLAY &&
           dk_stage.player.x == 63 && dk_stage.player.y == 240 && capture("level-two.bmp");
}

/* Complete level two's second climb, ride both lifts, then take the
 * upper ladders to the heart. The next board is the 75 m rivet board. */
static int check_elevator_route(int sound)
{
    static const uint8_t route[][2] = {
        {DK_RIGHT, 8}, {DK_UP, 100}, {DK_RIGHT, 12}, {DK_UP, 145},
        {DK_RIGHT, 6}, {DK_RIGHT | DK_JUMP, 1}, {DK_RIGHT, 49},
        {DK_RIGHT | DK_JUMP, 1}, {DK_RIGHT, 80}, {0, 50},
        {DK_RIGHT | DK_JUMP, 1}, {DK_RIGHT, 43},
        {DK_RIGHT | DK_JUMP, 1}, {DK_RIGHT, 76},
        {DK_RIGHT | DK_JUMP, 1}, {DK_RIGHT, 42},
        {DK_UP, 85}, {0, 51}, {DK_LEFT, 48}, {DK_UP, 77}
    };
    int16_t pcm[AUDIO_FRAME];
    int lifts = 0, springs = 0;
    uint8_t lives = dk_game.active.lives;
    for (unsigned i = 1; i <= 505; ++i) {
        play_step(0);
        if (sound) audio_render(pcm);
        if (stopped()) return 0;
        if (i == 281 && (dk_game.screen != 3 || dk_game.active.height != 2 ||
                         !capture("elevator-height.bmp"))) return 0;
    }
    if (dk_game.phase != PLAY || dk_stage.player.x != 22 || dk_stage.player.y != 224 ||
        !capture("elevators.bmp")) return 0;
    for (unsigned i = 0; i < sizeof route / sizeof route[0]; ++i) {
        for (unsigned j = 0; j < route[i][1]; ++j) {
            if (dk_game.phase != PLAY) return 0;
            play_step(route[i][0]);
            if (sound) audio_render(pcm);
            if (dk_stage.riding_lift && !dk_stage.motion.airborne)
                lifts |= dk_stage.player.x < 80 ? 1 : 2;
            if (dk_stage.spring[0].active) springs = 1;
        }
    }
    if (lifts != 3 || !springs || dk_game.phase != BOARD_CLEAR) return 0;
    for (unsigned i = 0; i < 513; ++i) {
        play_step(0);
        if (sound) audio_render(pcm);
    }
    if (dk_game.phase != PLAY || dk_game.screen != 4 || dk_game.active.lives != lives ||
        dk_game.active.height != 3 || !capture("level-two-rivets.bmp")) return 0;
    /* A protected fall returns to the starting ledge. Jump immediately
     * to check that no motion state survived the fall. */
    if (!start_second_board(2) || !fast_forward()) return 0;
    for (int i = 0; i < 80; ++i) {
        play_step(DK_RIGHT);
        if (dk_stage.player.x == 22 && i > 1) break;
    }
    if (dk_stage.player.x != 22 || dk_stage.player.y != 224 || dk_stage.riding_lift ||
        dk_game.active.lives != 3) return 0;
    play_step(DK_JUMP);
    return dk_stage.motion.airborne;
}

/* The same first barrel kills an unprotected player on tick 198.
 * Walk to each working ladder and climb without touching game state. */
static int check_practice(int sound)
{
    static const uint8_t route[][2] = {
        {DK_RIGHT, 210}, {DK_UP, 57}, {DK_LEFT, 130}, {DK_UP, 76},
        {DK_RIGHT, 22},  {DK_UP, 76}, {DK_LEFT, 58},  {DK_UP, 66},
        {DK_RIGHT, 166}, {DK_UP, 56}, {DK_LEFT, 82},  {DK_UP, 66}
    };
    toggle_invincibility();
    if (!restart(1)) return 0;
    for (int i = 0; i < 230; ++i) play_step(0);
    if (dk_game.phase != PLAY || !dk_stage.player.active || !dk_stage.oil_lit ||
        dk_game.active.lives != 3 || dk_game.impact) return 0;
    if (!restart(1)) return 0;
    for (unsigned i = 0; i < sizeof route / sizeof route[0]; ++i) {
        for (unsigned j = 0; j < route[i][1]; ++j) {
            if (dk_game.phase != PLAY) return 0;
            play_step(route[i][0]);
        }
    }
    if (stopped() || dk_game.phase != BOARD_CLEAR || dk_game.active.lives != 3 ||
        dk_stage.player.x != 147 || dk_stage.player.y != 48 || !capture("clear.bmp")) return 0;

    if (!check_rivet_route(sound)) return 0;
    for (unsigned i = 0; i < sizeof route / sizeof route[0]; ++i)
        for (unsigned j = 0; j < route[i][1]; ++j) play_step(route[i][0]);
    if (dk_game.phase != BOARD_CLEAR || !check_elevator_route(sound)) return 0;

    /* Exercise a long drop and enable protection just before landing. */
    if (!restart(1)) return 0;
    toggle_invincibility();
    dk_stage.player.x = 0x92;
    dk_stage.player.y = 0x30;
    dk_game.input = DK_RIGHT | DK_JUMP_EDGE;
    dk_move_player();
    dk_game.input = 0;
    for (int i = 0; i < 96 && !dk_stage.motion.fatal; ++i) dk_move_player();
    if (!dk_stage.motion.fatal || !dk_stage.motion.airborne) return 0;
    toggle_invincibility();
    for (int i = 0; i < 96 && dk_stage.motion.airborne; ++i) dk_move_player();
    if (!dk_stage.player.active || dk_stage.motion.airborne || dk_stage.motion.fatal) return 0;

    if (!restart(1)) return 0;
    dk_stage.timeout_phase = 3;
    play_step(0);
    if (dk_game.phase != PLAY) return 0;
    toggle_invincibility();
    play_step(0);
    return dk_game.phase == DEATH;
}

/* Check the pixels presented by the launcher, including the first and
 * last frame of each blink. The score itself must stay visible. */
static int check_credit_prompt(void)
{
    for (int frame = 1; frame <= CREDIT_FRAMES; ++frame) {
        credit_step(0);
        if (dk_game.mode != DK_WAIT_START || dk_game.credits != 1) return 0;
        draw();
        unsigned label = 0, score = 0;
        for (int y = 0; y < 8; ++y) {
            for (int x = 24; x < 48; ++x) label += screen[y][x] != 0xff000000u;
            for (int x = 8; x < 56; ++x) score += screen[y + 8][x] != 0xff000000u;
        }
        int blank = (frame >= 14 && frame < 30) || (frame >= 46 && frame < 62);
        if (!score || (label == 0) != blank) return 0;
        if (frame == 14 && !capture("credit-off.bmp")) return 0;
        if (frame == 30 && !capture("credit-on.bmp")) return 0;
    }
    credit_step(0);
    return dk_game.mode == DK_PLAYING && !dk_game.credits && !start_delay;
}

static int check_attract(void)
{
    /* Practice mode must never keep the demo alive. */
    invincible = 1;
    power_on();
    tick(0, 0);
    if (!capture("rankings.bmp")) return 0;
    for (int i = 3; i <= 2705; ++i) {
        tick(DK_LEFT | DK_JUMP, 0);
        if (dk_game.mode != DK_ATTRACT) return 0;
        if (i == 900 && (dk_game.phase != 3 || !capture("demo.bmp"))) return 0;
        if (i == 2200 && (dk_game.phase != 7 || !capture("title.bmp"))) return 0;
    }
    if (dk_game.phase != 1 || dk_game.credits) return 0;
    credit_step(DK_COIN);
    for (int i = 0; i < CREDIT_FRAMES + 8; ++i) credit_step(0);
    if (dk_game.mode != DK_WAIT_START || dk_game.credits != 1 || !capture("start.bmp")) return 0;
    for (int i = 0; i < 2 && dk_game.mode != DK_PLAYING; ++i) tick(0, DK_START_ONE);
    invincible = 0;
    return dk_game.mode == DK_PLAYING && !dk_game.credits && fast_forward();
}

/* Level two and three display identical heights but select different
 * boards. Replay the full height delay and spawn on the conveyor board. */
static int check_conveyor_start(int sound)
{
    int16_t pcm[AUDIO_FRAME];
    if (!start_second_board(3) || dk_game.screen != 2 || stopped() ||
        !capture("conveyor-height.bmp")) return 0;
    for (int i = 1; i <= 224; ++i) {
        play_step(0);
        if (sound) audio_render(pcm);
        if (stopped() || dk_game.phase != (i < 160 ? 10 : i < 224 ? 11 : PLAY)) return 0;
    }
    if (dk_game.music != 9 || dk_game.palette != 1 || !dk_stage.player.active ||
        !capture("conveyors.bmp")) return 0;
    int moved = 0, pie = 0, flame = 0;
    for (int i = 0; i < 480; ++i) {
        play_step(0);
        if (sound) audio_render(pcm);
        if (dk_game.phase != PLAY) return 0;
        if (dk_stage.belt_top) moved = 1;
        if (dk_stage.pie[0].active) pie = 1;
        if (dk_stage.fire_count) flame = 1;
    }
    if (!moved || !pie || !flame || !capture("conveyor-play.bmp")) return 0;

    /* The left ladder may retract during the approach. Wait on Up
     * until the moving rung reaches the top, then follow the exit. */
    static const uint16_t route[][2] = {
        {DK_LEFT, 30}, {DK_UP, 100}, {DK_RIGHT, 260}, {DK_UP, 106},
        {DK_RIGHT, 24}, {DK_UP, 98}, {DK_LEFT | DK_JUMP, 1}, {DK_LEFT, 46},
        {DK_LEFT | DK_JUMP, 1}, {DK_LEFT, 46}, {DK_LEFT | DK_JUMP, 1},
        {DK_LEFT, 104}, {DK_UP, 640}
    };
    invincible = 1;
    if (!start_second_board(3) || !fast_forward()) return 0;
    for (unsigned i = 0; i < sizeof route / sizeof route[0]; ++i) {
        for (unsigned j = 0; j < route[i][1] && dk_game.phase == PLAY; ++j) {
            play_step((uint8_t)route[i][0]);
            if (sound) audio_render(pcm);
        }
    }
    if (dk_game.phase != BOARD_CLEAR || dk_stage.player.y != 80) return 0;
    for (unsigned i = 0; i < 900 && dk_game.phase != PLAY; ++i) {
        play_step(0);
        if (sound) audio_render(pcm);
    }
    if (dk_game.phase != PLAY) return 0;
    invincible = 0;
    /* The last bonus payment reaches the 7,000-point extra life. */
    return dk_game.screen == 3 && dk_game.active.level == 3 &&
           dk_game.active.height == 3 && dk_game.active.lives == 4 &&
           dk_game.score[0] == 0x007000u && capture("level-three-elevators.bmp");
}

/* Stay at spawn on the first rivet board. The first fire enters on
 * the right, then descends 40 pixels in 40 movement ticks. The bob
 * offsets the displayed sprite from the base used for ladder logic. */
static int check_fire_descent(void)
{
    const dk_fireball_t *fire = &dk_stage.fireball[0];
    for (int tick = 1; tick <= 102; ++tick) {
        play_step(0);
        if (dk_game.phase != PLAY) return 0;
        if (tick < 22 || tick > 101) continue;
        if (!fire->active || fire->direction != DK_FIRE_DESCEND ||
            fire->base_x != 227 || fire->base_y != 201 + (tick - 22) / 2 ||
            dk_sprites[52 * 4] != fire->x || dk_sprites[52 * 4 + 3] != fire->y) return 0;
        if (tick == 60 && (!capture("fireball-down.bmp") ||
            screen[218][211] != palette[dk_game.palette * 64 + 7])) return 0;
    }
    return fire->base_y == 240 && fire->base_x == 226;
}

/* Visit every height transition, including the first repeat of the
 * six-board cycle. No entry may silently park the desktop adapter. */
static int check_stage_sequence(void)
{
    if (!restart(1)) return 0;
    for (unsigned i = 1; i <= sizeof dk_boards; ++i) {
        uint8_t stage = i == sizeof dk_boards ? 14 : (uint8_t)i;
        dk_advance_board(dk_game.screen == 4);
        if (!fast_forward() || stopped() || dk_game.phase != PLAY ||
            dk_game.active.stage_index != stage || dk_game.screen != dk_boards[stage] ||
            dk_game.music != 7 + dk_game.screen) return 0;
        if (i == 1 && !check_fire_descent()) return 0;
    }
    return 1;
}

static int check(int sound)
{
    if (!check_credit_prompt()) {
        fputs("Credit prompt replay failed\n", stderr);
        return 0;
    }
    if (!check_stage_sequence()) {
        fprintf(stderr, "Stage progression failed at index %u\n", dk_game.active.stage_index);
        return 0;
    }
    if (!check_conveyor_start(sound)) {
        fputs("Conveyor start failed at the level-three 50 m card\n", stderr);
        return 0;
    }
    if (!start() || !check_jump()) {
        fputs("Opening and jump replay failed\n", stderr);
        return 0;
    }
    if (!check_ladder()) {
        fprintf(stderr, "Barrel and ladder replay failed at (%u,%u), phase %u\n",
                dk_stage.player.x, dk_stage.player.y, dk_game.phase);
        return 0;
    }
    if (!check_lives()) {
        fprintf(stderr, "Death and respawn replay failed at phase %u with %u lives\n",
                dk_game.phase, dk_game.active.lives);
        return 0;
    }
    if (!check_two_players()) {
        fprintf(stderr, "Two-player replay failed at %uUP, phase %u with %u lives, credits %u\n",
                dk_game.turn + 1u, dk_game.phase, dk_game.active.lives, dk_game.credits);
        return 0;
    }
    if (!check_practice(sound)) {
        fprintf(stderr, "Practice replay failed at (%u,%u), phase %u\n",
                dk_stage.player.x, dk_stage.player.y, dk_game.phase);
        return 0;
    }
    if (!check_attract()) {
        fprintf(stderr, "Attract replay failed in mode %u phase %u\n", dk_game.mode, dk_game.phase);
        return 0;
    }
    return !sound || check_audio();
}

static SDL_AudioDeviceID open_audio(void)
{
    SDL_AudioSpec format = {0};
    format.freq = AUDIO_RATE;
    format.format = AUDIO_S16SYS;
    format.channels = 1;
    format.samples = 512;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) < 0) return 0;
    return SDL_OpenAudioDevice(NULL, 0, &format, NULL, 0);
}

static void flush_audio(SDL_AudioDeviceID device)
{
    if (!device) return;
    SDL_PauseAudioDevice(device, 1);
    SDL_ClearQueuedAudio(device);
}

static int play_audio(SDL_AudioDeviceID device, int mute)
{
    int16_t pcm[AUDIO_FRAME];
    audio_render(pcm);
    if (mute) return 1;
    /* Prime two frames, then bound latency if the output clock drifts. */
    uint32_t queued = SDL_GetQueuedAudioSize(device);
    if (queued >= 4 * sizeof pcm) return 1;
    if (SDL_QueueAudio(device, pcm, sizeof pcm) < 0) return 0;
    if (queued && SDL_GetAudioDeviceStatus(device) == SDL_AUDIO_PAUSED)
        SDL_PauseAudioDevice(device, 0);
    return 1;
}

static int preview(int fast, uint8_t practice_level, int sound)
{
    if (fast && !fast_forward()) return 0;
    if (SDL_Init(SDL_INIT_VIDEO) < 0) return 0;
    SDL_Window *window = SDL_CreateWindow("Donkey Kong",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 3 * WIDTH, 3 * HEIGHT, SDL_WINDOW_RESIZABLE);
    SDL_Renderer *renderer = window ? SDL_CreateRenderer(window, -1, 0) : NULL;
    SDL_Texture *texture = renderer ? SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
        SDL_TEXTUREACCESS_STREAMING, WIDTH, HEIGHT) : NULL;
    int ok = texture && SDL_RenderSetLogicalSize(renderer, WIDTH, HEIGHT) == 0;
    SDL_AudioDeviceID device = sound ? open_audio() : 0;
    if (sound && !device)
        fprintf(stderr, "Audio unavailable, continuing silently: %s\n", SDL_GetError());
    if (device) {
        printf("Audio output: %s, %d Hz mono\n", SDL_GetCurrentAudioDriver(), AUDIO_RATE);
        fflush(stdout);
    }
    SDL_GameController *controller = NULL;
    /* SDL queues a device-added event for pads already connected. */
    SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER);
    int muted = 0;
    if (window) update_title(window, muted);
    int running = ok;
    Uint64 next = SDL_GetPerformanceCounter(), period = SDL_GetPerformanceFrequency() / HZ;
    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) running = 0;
            if (event.type == SDL_CONTROLLERDEVICEADDED && !controller)
                controller = SDL_GameControllerOpen(event.cdevice.which);
            if (event.type == SDL_CONTROLLERDEVICEREMOVED && controller &&
                !SDL_GameControllerGetAttached(controller)) {
                SDL_GameControllerClose(controller);
                controller = NULL;
            }
            if (event.type != SDL_KEYDOWN || event.key.repeat) continue;
            SDL_Keycode key = event.key.keysym.sym;
            if (key == SDLK_ESCAPE) running = 0;
            if (key == SDLK_i) {
                toggle_invincibility();
                update_title(window, muted);
            }
            if (key == SDLK_m && device) {
                muted = !muted;
                flush_audio(device);
                update_title(window, muted);
            }
            if (key == SDLK_a || key == SDLK_r) {
                flush_audio(device);
                if (key == SDLK_a) power_on();
                else if (!(practice_level ? start_second_board(practice_level) : restart(fast))) ok = running = 0;
                update_title(window, muted);
            }
            if (key == SDLK_f && (start_delay || (dk_game.mode == DK_PLAYING && dk_game.phase < PLAY))) {
                flush_audio(device);
                if (!fast_forward()) ok = running = 0;
                update_title(window, muted);
            }
        }
        if (!running) break;
        Uint64 now = SDL_GetPerformanceCounter();
        if (now < next) { SDL_Delay(1); continue; }
        next = (now - next > 4 * period ? now : next) + period;
        uint8_t pad[SDL_CONTROLLER_BUTTON_MAX] = {0};
        if (controller) {
            for (int i = 0; i < SDL_CONTROLLER_BUTTON_MAX; ++i)
                pad[i] = SDL_GameControllerGetButton(controller, (SDL_GameControllerButton)i);
        }
        int was_running = !stopped();
        uint8_t old_phase = dk_game.phase, old_mode = dk_game.mode;
        int automatic = start_delay != 0;
        cabinet_step(SDL_GetKeyboardState(NULL), pad);
        if (old_mode == DK_PLAYING && dk_game.mode != DK_PLAYING) flush_audio(device);
        if (device && was_running && !play_audio(device, muted)) {
            ok = 0;
            break;
        }
        if (was_running && stopped()) flush_audio(device);
        if (old_mode != dk_game.mode || old_phase != dk_game.phase || automatic != (start_delay != 0))
            update_title(window, muted);
        draw();
        if (SDL_UpdateTexture(texture, NULL, screen, sizeof screen[0]) ||
            SDL_RenderClear(renderer) || SDL_RenderCopy(renderer, texture, NULL, NULL)) {
            ok = 0;
            break;
        }
        SDL_RenderPresent(renderer);
    }
    if (controller) SDL_GameControllerClose(controller);
    if (device) SDL_CloseAudioDevice(device);
    if (texture) SDL_DestroyTexture(texture);
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    SDL_Quit();
    return ok;
}

int main(int argc, char **argv)
{
    int fast = 0, test = 0, sound = 1, attract = 0;
    uint8_t practice_level = 0;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--check")) test = 1;
        else if (!strcmp(argv[i], "--fast")) fast = 1;
        else if (!strcmp(argv[i], "--elevators")) practice_level = 2;
        else if (!strcmp(argv[i], "--conveyors")) practice_level = 3;
        else if (!strcmp(argv[i], "--attract")) attract = 1;
        else if (!strcmp(argv[i], "--invincible")) invincible = 1;
        else if (!strcmp(argv[i], "--mute")) sound = 0;
        else return 1;
    }
    if (!load_graphics()) {
        fputs("Missing graphics\n", stderr);
        return 1;
    }
    if (sound && (!fread(music_data, sizeof music_data, 1, stdin) ||
                  !fread(sample_data, sizeof sample_data, 1, stdin))) {
        fputs("Missing sound data. Use --mute for graphics-only mode.\n", stderr);
        return 1;
    }
    if (test) invincible = 0;
    if (attract) power_on();
    else if (practice_level) {
        if (!start_second_board(practice_level)) return 1;
    } else insert_credit();
    int ok = test ? check(sound) : preview(fast, practice_level, sound);
    if (!ok && *SDL_GetError()) fprintf(stderr, "Preview failed: %s\n", SDL_GetError());
    return ok ? 0 : 1;
}
