/* Native single-player game, one invaders_frame call per display refresh.
 * Bind the drawing and sound operations before including this file.
 * Coordinates use the board's upward Y axis. Screen X omits the 32
 * columns between the start of work RAM and the visible bitmap.
 *
 * This is an unfinished translation. The staggered rack, weapon slots
 * and shields use the original organization. Hit effects, reload timing
 * and respawn delays are approximations pending full frame comparisons. */
#include <stdint.h>
#include <cc8b.h>

#define INV_LEFT   1u
#define INV_RIGHT  2u
#define INV_FIRE   4u
#define INV_COIN   8u
#define INV_START 16u

#define INV_ATTRACT 0u
#define INV_PLAYING 1u
#define INV_OVER    2u

#define INV_SHOT   1u
#define INV_HIT    2u
#define INV_STEP   3u
#define INV_SAUCER 4u
#define INV_BONUS  5u

/* The adapter supplies data from the verified local board image.
 * Standalone targets can install just the shape and pattern pages. */
#ifndef INV_ASSET
CC8B_BSS uint8_t invader_assets[512];
#define INV_ASSET(offset) invader_assets[(offset) - 0x1c00u]
#endif
#ifndef INV_DRAW
#define INV_DRAW(x, y, offset, width)
#endif
#ifndef INV_SOUND
#define INV_SOUND(event, value)
#endif

#define ALIEN_COUNT 55u
#define SHIELD_COUNT 4u
#define SHIELD_WIDTH 22u
#define SHIELD_BASE 48u
#define CANNON_Y 32u
#define SAUCER_Y 208u

typedef struct {
    uint16_t score;
    uint16_t saucer_timer;
    uint8_t credits, lives, wave, mode, previous, bonus;
    uint8_t player_x, death_timer, wave_timer;
    uint8_t shot_x, shot_y, shot_count;
    uint8_t rack_x, rack_y, alive, cursor;
    uint8_t left_edge, right_edge, drop;
    int8_t advance;
    uint8_t beat, beat_timer;
    uint8_t attack_slot, reload, plunger, squiggle;
    uint8_t blast_x, blast_y, blast_timer;
    uint8_t saucer_x;
    int8_t saucer_step;
} invaders_t;

CC8B_HOT invaders_t invaders;

/* Each alien keeps the position actually visible on the screen. Only
 * one live slot advances per sweep tick. A zero height marks a kill. */
CC8B_BSS uint8_t alien_x[ALIEN_COUNT], alien_y[ALIEN_COUNT];
CC8B_BSS uint8_t alien_image[ALIEN_COUNT];
CC8B_BSS uint16_t shield[88];
CC8B_BSS uint8_t bomb_x[3], bomb_y[3], bomb_pose[3];

/* $0363..0398. The two switches have a defined priority. */
static void invader_move(uint8_t buttons)
{
    if (buttons & INV_RIGHT) {
        if (invaders.player_x < 185u) ++invaders.player_x;
    } else if ((buttons & INV_LEFT) && invaders.player_x > 16u) {
        --invaders.player_x;
    }
}

/* $017a. Eleven columns per row. The low two rows use the largest
 * alien. Adding $30 selects the other pose of each 16-byte image. */
static void invader_place(uint8_t index)
{
    uint8_t row = 0u;
    uint8_t column = index;
    while (column >= 11u) {
        column -= 11u;
        ++row;
    }
    alien_x[index] = invaders.rack_x + (column << 4);
    alien_y[index] = invaders.rack_y + (row << 4);
    alien_image[index] = (row & 6u) << 3;
}

static void invader_clear_shots(void)
{
    uint8_t slot;
    invaders.shot_y = 0u;
    invaders.reload = 36u;
    for (slot = 0u; slot < 3u; ++slot) bomb_y[slot] = 0u;
}

static void invader_stop_saucer(void)
{
    if (invaders.saucer_step) { INV_SOUND(INV_SAUCER, 0u); }
    invaders.saucer_step = 0;
    invaders.saucer_timer = 1536u;
}

void invaders_reset(void)
{
    invader_stop_saucer();
    invader_clear_shots();
    invaders.mode = INV_ATTRACT;
    invaders.previous = invaders.credits = invaders.lives = 0u;
    invaders.score = invaders.wave = 0u;
    invaders.blast_timer = invaders.death_timer = invaders.wave_timer = 0u;
}

/* $01f8 and $021e. Four identical 22-column shields, two bytes
 * per column. Keep the damaged bitmap alive across player losses. */
static void invader_wave(void)
{
    uint8_t slot;
    uint8_t column;
    uint8_t next = 0u;
    invaders.rack_x = 24u;
    invaders.rack_y = 120u;
    if (invaders.wave != 1u)
        invaders.rack_y = INV_ASSET(0x1da3u + ((invaders.wave - 2u) & 7u));
    for (slot = 0u; slot < ALIEN_COUNT; ++slot) invader_place(slot);
    for (slot = 0u; slot < SHIELD_COUNT; ++slot) {
        for (column = 0u; column < SHIELD_WIDTH; ++column) {
            uint16_t data = 0x1d20u + (column << 1);
            shield[next] = INV_ASSET(data) | ((uint16_t)INV_ASSET(data + 1u) << 8);
            ++next;
        }
    }
    invaders.alive = ALIEN_COUNT;
    invaders.cursor = invaders.drop = 0u;
    invaders.advance = 2;
    invaders.left_edge = 255u;
    invaders.right_edge = 0u;
    invaders.beat = invaders.attack_slot = 0u;
    invaders.beat_timer = 1u;
    invaders.plunger = invaders.squiggle = 0u;
    invaders.blast_timer = invaders.death_timer = invaders.wave_timer = 0u;
    invader_clear_shots();
    invader_stop_saucer();
}

/* $1a11..1a30. The fleet's four notes accelerate as its size falls. */
static uint8_t invader_beat_delay(void)
{
    static const uint8_t population[16] = {
        50u,43u,36u,28u,22u,17u,13u,10u,8u,7u,6u,5u,4u,3u,2u,1u
    };
    static const uint8_t delay[16] = {
        52u,46u,39u,34u,28u,24u,21u,19u,16u,14u,13u,12u,11u,9u,7u,5u
    };
    uint8_t band = 0u;
    while (band < 15u && invaders.alive < population[band]) ++band;
    return delay[band];
}

/* A shield occupies 22 of every 45 columns, starting at screen X=32.
 * Use the exact bitmap for contact. Impacts leave a small tapered hole. */
static uint8_t invader_shield(uint8_t x, uint8_t y)
{
    uint8_t base = 0u;
    uint8_t column;
    uint16_t bit;
    uint16_t crater;
    if (y < SHIELD_BASE || y >= SHIELD_BASE + 16u || x < 32u) return 0u;
    x -= 32u;
    while (x >= 45u) {
        x -= 45u;
        base += SHIELD_WIDTH;
    }
    if (base >= 88u || x >= SHIELD_WIDTH) return 0u;
    column = base + x;
    bit = (uint16_t)(1u << (y - SHIELD_BASE));
    if (!(shield[column] & bit)) return 0u;
    crater = bit | (bit << 1) | (bit >> 1);
    if (x) shield[column - 1u] &= (uint16_t)~crater;
    if (x + 1u < SHIELD_WIDTH) shield[column + 1u] &= (uint16_t)~crater;
    shield[column] &= (uint16_t)~(crater | (bit << 2) | (bit >> 2));
    return 1u;
}

static void invader_finish(void)
{
    invader_stop_saucer();
    invaders.lives = 0u;
    invaders.mode = INV_OVER;
    invaders.death_timer = 180u;
}

/* $0141..01d8. Skip holes without spending a display tick. The next
 * pass changes pose and, at either edge, reverses and drops one notch. */
static void invader_march(void)
{
    uint8_t slot = invaders.cursor;
    uint8_t x;
    if (!--invaders.beat_timer) {
        INV_SOUND(INV_STEP, invaders.beat);
        invaders.beat = (invaders.beat + 1u) & 3u;
        invaders.beat_timer = invader_beat_delay();
    }
    while (slot < ALIEN_COUNT && !alien_y[slot]) ++slot;
    if (slot == ALIEN_COUNT) {
        if ((invaders.advance > 0 && invaders.right_edge >= 200u) ||
            (invaders.advance < 0 && invaders.left_edge <= 8u)) {
            invaders.advance = (int8_t)-invaders.advance;
            invaders.drop = 8u;
        } else invaders.drop = 0u;
        invaders.left_edge = 255u;
        invaders.right_edge = 0u;
        slot = 0u;
        while (slot < ALIEN_COUNT && !alien_y[slot]) ++slot;
        if (slot == ALIEN_COUNT) return;
    }
    invaders.cursor = slot + 1u;
    x = alien_x[slot] + invaders.advance;
    alien_x[slot] = x;
    alien_y[slot] -= invaders.drop;
    if (alien_image[slot] < 48u) alien_image[slot] += 48u;
    else alien_image[slot] -= 48u;
    if (x < invaders.left_edge) invaders.left_edge = x;
    if (x > invaders.right_edge) invaders.right_edge = x;
    if (alien_y[slot] < 40u) invader_finish();
}

static void invader_award(uint16_t points)
{
    invaders.score += points;
    if (!invaders.bonus && invaders.score >= 1500u) {
        ++invaders.lives;
        invaders.bonus = 1u;
        INV_SOUND(INV_BONUS, 1u);
    }
    if (invaders.score >= 10000u) invaders.score -= 10000u;
}

static void invader_blast(uint8_t x, uint8_t y)
{
    invaders.blast_x = x;
    invaders.blast_y = y;
    invaders.blast_timer = 12u;
    invaders.shot_y = 0u;
}

/* The saucer shares the upper part of the display with the last row.
 * Its travel direction and award depend on the player's shot count. */
static void invader_saucer(void)
{
    if (!invaders.saucer_step) {
        if (invaders.alive < 8u || --invaders.saucer_timer) return;
        if (invaders.shot_count & 1u) {
            invaders.saucer_x = 200u;
            invaders.saucer_step = -1;
        } else {
            invaders.saucer_x = 0u;
            invaders.saucer_step = 1;
        }
        INV_SOUND(INV_SAUCER, 1u);
    } else {
        invaders.saucer_x += invaders.saucer_step;
        if (invaders.saucer_x > 200u) invader_stop_saucer();
    }
}

static void invader_saucer_hit(void)
{
    uint8_t award = INV_ASSET(0x1d54u + invaders.shot_count);
    uint16_t points = 100u;
    if (award == 5u) points = 50u;
    if (award == 0x15u) points = 150u;
    if (award == 0x30u) points = 300u;
    invader_award(points);
    invader_blast(invaders.saucer_x + 4u, SAUCER_Y);
    INV_SOUND(INV_HIT, 2u);
    invader_stop_saucer();
}

/* $03fa and $040a. One upward shot at a time. Test all four pixels
 * against the shape actually displayed, including gaps between legs. */
static void invader_shot(uint8_t pressed)
{
    uint8_t i;
    uint8_t x;
    uint8_t y;
    if (!invaders.shot_y) {
        if (!(pressed & INV_FIRE) || invaders.blast_timer) return;
        invaders.shot_x = invaders.player_x + 8u;
        invaders.shot_y = CANNON_Y + 8u;
        ++invaders.shot_count;
        if (invaders.shot_count == 15u) invaders.shot_count = 0u;
        INV_SOUND(INV_SHOT, 1u);
        return;
    }
    x = invaders.shot_x;
    y = invaders.shot_y + 4u;
    invaders.shot_y = y;
    if (y >= 220u) {
        invaders.shot_y = 0u;
        return;
    }
    if (y >= SHIELD_BASE && y < SHIELD_BASE + 16u) {
        for (i = 0u; i < 4u; ++i) {
            if (invader_shield(x, y + i)) {
                invaders.shot_y = 0u;
                return;
            }
        }
    }
    if (invaders.saucer_step && y == SAUCER_Y &&
        (uint8_t)(x - invaders.saucer_x) < 24u && INV_ASSET(0x1d64u + x - invaders.saucer_x)) {
        invader_saucer_hit();
        return;
    }
    for (i = 0u; i < ALIEN_COUNT; ++i) {
        uint8_t dx;
        uint8_t dy = y - alien_y[i];
        if (dy >= 8u) continue;
        dx = x - alien_x[i];
        if (dx >= 16u) continue;
        if (INV_ASSET(0x1c00u + alien_image[i] + dx) & (15u << dy)) {
            invader_blast(alien_x[i], alien_y[i]);
            INV_SOUND(INV_HIT, 1u);
            alien_y[i] = 0u;
            if (i < 22u) invader_award(10u);
            else if (i < 44u) invader_award(20u);
            else invader_award(30u);
            if (!--invaders.alive) {
                invaders.wave_timer = 90u;
                invader_stop_saucer();
                invader_clear_shots();
            }
            return;
        }
    }
}

/* $061b finds the column over the player. The two other shot types
 * read one-based column numbers from the streams at $1d00 and $1d06.
 * $062f searches the chosen column from the lowest live row upwards. */
static void invader_launch(uint8_t slot)
{
    uint8_t index;
    if (!slot) {
        index = 0u;
        while (index < 10u && invaders.player_x > alien_x[index] + 8u) ++index;
    } else if (slot == 1u) {
        index = INV_ASSET(0x1d00u + invaders.plunger) - 1u;
        if (++invaders.plunger == 6u) invaders.plunger = 0u;
    } else {
        index = INV_ASSET(0x1d06u + invaders.squiggle) - 1u;
        if (++invaders.squiggle == 15u) invaders.squiggle = 0u;
    }
    while (index < ALIEN_COUNT && !alien_y[index]) index += 11u;
    if (index >= ALIEN_COUNT) return;
    bomb_x[slot] = alien_x[index] + 8u;
    bomb_y[slot] = alien_y[index] - 8u;
    bomb_pose[slot] = 0u;
    invaders.reload = invaders.alive < 8u ? 24u : 54u;
}

static void invader_bombs(void)
{
    uint8_t slot = invaders.attack_slot;
    uint8_t x = bomb_x[slot];
    uint8_t y = bomb_y[slot];
    uint8_t speed = invaders.alive < 9u ? 5u : 4u;
    if (++invaders.attack_slot == 3u) invaders.attack_slot = 0u;
    if (invaders.reload) --invaders.reload;
    if (!y) {
        if (!invaders.reload && (slot != 2u || !invaders.saucer_step)) invader_launch(slot);
        return;
    }
    bomb_pose[slot] = (bomb_pose[slot] + 1u) & 3u;
    while (speed) {
        --speed;
        --y;
        if (y < 24u || invader_shield(x, y)) {
            bomb_y[slot] = 0u;
            return;
        }
        if (invaders.shot_y && (uint8_t)(x + 1u - invaders.shot_x) < 3u &&
            (uint8_t)(y + 7u - invaders.shot_y) < 11u) {
            bomb_y[slot] = invaders.shot_y = 0u;
            return;
        }
        if (y >= CANNON_Y && y < CANNON_Y + 8u && (uint8_t)(x - invaders.player_x) < 16u &&
            (INV_ASSET(0x1c60u + x - invaders.player_x) & (1u << (y - CANNON_Y)))) {
            invaders.death_timer = 90u;
            invader_clear_shots();
            invader_stop_saucer();
            INV_SOUND(INV_HIT, 0u);
            return;
        }
    }
    bomb_y[slot] = y;
}

/* Pixel operations are only needed for the four mutable shield bitmaps. */
static void invader_draw(void)
{
    uint8_t i;
#ifdef INV_PIXEL
    uint8_t x = 32u;
    uint8_t edge = SHIELD_WIDTH;
    for (i = 0u; i < 88u; ++i) {
        uint16_t bits = shield[i];
        uint8_t y = SHIELD_BASE;
        while (bits) {
            if (bits & 1u) { INV_PIXEL(x, y); }
            ++y;
            bits >>= 1;
        }
        ++x;
        if (i + 1u == edge) {
            x += 45u - SHIELD_WIDTH;
            edge += SHIELD_WIDTH;
        }
    }
#endif
    for (i = 0u; i < ALIEN_COUNT; ++i) {
        if (alien_y[i]) {
            INV_DRAW(alien_x[i], alien_y[i], 0x1c00u + alien_image[i], 16u);
        }
    }
    if (invaders.saucer_step) {
        INV_DRAW(invaders.saucer_x, SAUCER_Y, 0x1d64u, 24u);
    }
    if (invaders.blast_timer) {
        INV_DRAW(invaders.blast_x, invaders.blast_y, 0x1cc0u, 16u);
    }
    for (i = 0u; i < 3u; ++i) {
        if (bomb_y[i]) {
            INV_DRAW(bomb_x[i] - 1u, bomb_y[i],
                     (i == 2u ? 0x1cd0u : 0x1ceeu - i * 12u) + 3u * bomb_pose[i], 3u);
        }
    }
    if (invaders.shot_y) {
        INV_DRAW(invaders.shot_x, invaders.shot_y, 0x1c90u, 1u);
    }
    if (invaders.death_timer) {
        INV_DRAW(invaders.player_x, CANNON_Y, (invaders.death_timer & 4u) ? 0x1c70u : 0x1c80u, 16u);
    } else {
        INV_DRAW(invaders.player_x, CANNON_Y, 0x1c60u, 16u);
    }
}

void invaders_frame(uint8_t buttons)
{
    uint8_t pressed = buttons & (uint8_t)~invaders.previous;
    invaders.previous = buttons;
    if ((pressed & INV_COIN) && invaders.credits < 99u) ++invaders.credits;
    if (invaders.mode != INV_PLAYING) {
        if (invaders.mode == INV_OVER && !--invaders.death_timer) invaders.mode = INV_ATTRACT;
        if (!invaders.credits || !(pressed & INV_START)) return;
        --invaders.credits;
        invaders.mode = INV_PLAYING;
        invaders.player_x = 16u;
        invaders.lives = 3u;
        invaders.wave = 1u;
        invaders.score = invaders.shot_count = invaders.bonus = 0u;
        invader_wave();
    }
    if (invaders.blast_timer) --invaders.blast_timer;
    if (invaders.death_timer) {
        if (!--invaders.death_timer) {
            if (!--invaders.lives) {
                invader_finish();
                return;
            }
            invaders.player_x = 16u;
        }
    } else if (invaders.wave_timer) {
        if (!--invaders.wave_timer) {
            ++invaders.wave;
            invader_wave();
        }
    } else {
        invader_move(buttons);
        if (!invaders.blast_timer) invader_march();
        if (invaders.mode != INV_PLAYING) return;
        invader_saucer();
        invader_shot(pressed);
        if (invaders.alive) invader_bombs();
    }
    invader_draw();
}
