/*
 * Pac-Man arcade logic translated into ordinary, fixed-width C.
 *
 * Native gameplay with original coin/start, attract and two-player flow.
 * All three original intermissions are included; level-256 overflow remains pending.
 * See tests/REFERENCE_PROVENANCE.md for the verified program bytes.
 * Original game: Pac-Man, Namco, 1980. Corrected source banks match the
 * published original identity; the listing gives no author or license notice.
 * No license from the separate desktop recreation is asserted for this work.
 * See README.md for provenance, tested contracts, and remaining integration.
 *
 * This file contains game algorithms, not a CPU interpreter or ROM image.
 * Compile with a normal C99 compiler and -I compiler/include. One canonical
 * game object owns original state. Fixed arcade entry points access it directly;
 * only genuine variable-address/range adapters use pointers.
 *
 * cc8b proves the marked loop, guard and mask bounds at compile time. Define
 * ARCADE_DEBUG_CONTRACTS to check queue ownership invariants before accesses;
 * these assertions add no unchecked assumptions to release builds. Ordinary
 * C compilers ignore the contract comments; the contract tests instrument a
 * host-only copy when checking the same predicates with GCC and Clang.
 */
/* Optimized whole-program builds use these direct-play measurements to
 * keep hot routines free of extracted leaf calls. Use --no-profile to compare. */
/* cc8b-profile
"6502":
  - "arcade_clock_tick"
  - "arcade_move_pinky"
  - "arcade_movement_substep"
  - "arcade_pixel_color"
  - "arcade_platform_color_read"
  - "arcade_platform_video_read"
  - "arcade_platform_video_write"
  - "arcade_player_move"
  - "arcade_player_turn_address"
  - "arcade_sound_effect"
  - "arcade_sound_frequency"
  - "arcade_sound_song"
  - "arcade_sound_tick"
  - "arcade_sprite_stage"
  - "arcade_sprite_update"
  - "arcade_timed_next"
"z80":
  - "arcade_collide_tiles"
  - "arcade_move_blinky"
  - "arcade_movement_substep"
  - "arcade_pixel_color"
  - "arcade_player_label_tick"
  - "arcade_player_move"
  - "arcade_sound_effect"
  - "arcade_sound_tick"
  - "arcade_sprite_stage"
  - "arcade_sprite_update"
  - "arcade_tile_address"
  - "arcade_timed_next"
*/

#include <stdint.h>
#include <stddef.h>
#include <cc8b.h>
#include <cc8b_hw.h>
#include <cc8b_hw_audio.h>

/* -------------------------------------------------------------------------
 * Types and canonical game state.
 * ------------------------------------------------------------------------- */

/* Coordinates use the ROM's byte order: row is L, column is H. A step of
 * 0xff means subtract one with byte wrap. Neither field is a signed C value.
 * The arcade screen's column axis runs opposite the usual Cartesian x axis.
 */
typedef struct {
    uint8_t row;
    uint8_t column;
} arcade_coord_t;

enum {
    ARCADE_BLINKY = 0,
    ARCADE_PINKY = 1,
    ARCADE_INKY = 2,
    ARCADE_CLYDE = 3,
    ARCADE_RIGHT = 0,
    ARCADE_DOWN = 1,
    ARCADE_LEFT = 2,
    ARCADE_UP = 3
};

typedef struct {
    arcade_coord_t target;
    arcade_coord_t step;
    uint16_t distance_squared;
    uint8_t direction;
} arcade_steering_t;

typedef struct {
    uint8_t command;
    uint8_t parameter;
} arcade_task_t;

typedef struct {
    arcade_task_t slots[32];           /* $4CC0..$4CFF */
    uint8_t write_index;               /* ($4C80 - $4CC0) / 2 */
    uint8_t read_index;                /* ($4C82 - $4CC0) / 2 */
} arcade_task_queue_t;

typedef struct {
    uint8_t kind;
    uint8_t command;
    uint8_t parameter;
} arcade_task_event_t;

typedef struct {
    uint8_t forward;                   /* $4C84: increments every call */
    uint8_t backward;                  /* $4C85: decrements every call */
    uint8_t digits[4];                 /* $4C86..$4C89: packed counters */
    uint8_t cadence;                   /* $4C8A: number of advanced nibbles */
    uint8_t random5;                   /* $4C8B: byte recurrence 5*x+1 */
    uint8_t random13;                  /* $4C8C: byte recurrence 13*x+1 */
} arcade_clock_t;

typedef struct {
    uint8_t countdown;                 /* High 2 bits select the cadence. */
    uint8_t command;
    uint8_t parameter;
} arcade_timed_task_t;

typedef struct {
    uint8_t next_slot;
    uint8_t cadence;                   /* Captured once, as original C register. */
} arcade_timed_scan_t;

/* Preserve the original $0814 block-copy groups as typed records. Fixed
 * actor entries still access constant fields; no runtime actor dispatch or
 * byte-layout assumptions are needed on hosts with different alignment. */
typedef struct {
    uint32_t normal, frightened, tunnel;
} arcade_ghost_patterns_t;

typedef struct {
    uint32_t normal, frightened, elroy2, elroy1;
} arcade_player_patterns_t;

typedef struct {
    uint16_t values[7];
} arcade_phase_thresholds_t;

typedef struct {
    arcade_player_patterns_t player;
    arcade_ghost_patterns_t ghost;
    arcade_phase_thresholds_t phase;
} arcade_speed_profile_t;

enum { ARCADE_QUEUED_TASK = 0, ARCADE_TIMED_TASK = 1 };
enum { ARCADE_PLAYER_DONE = 0, ARCADE_PLAYER_INTERACTIONS = 1 };
enum { ARCADE_SCORE_DONE = 0, ARCADE_SCORE_NEEDS_AWARD = 1 };
enum { ARCADE_SETUP_NEED_METADATA = 0, ARCADE_SETUP_DRAW_FRUIT_ROW = 1 };

typedef struct { uint8_t image, color; } arcade_sprite_t;
typedef struct { uint8_t digits[3], extra_life; } arcade_score_record_t;

/* The inactive player's original $4E38..$4E65 block. A native table index
 * replaces the original difficulty pointer; only this saved block is swapped. */
typedef struct {
    uint8_t difficulty_index, fruit_spawned[2], dots_eaten;
    uint8_t release_dots[3], release_mode, level, lives, displayed_lives;
    uint8_t pellet_bits[30], energizer_tiles[4];
} arcade_saved_player_t;

#define ARCADE_HAS_SOUND 1
/* Original effect state at $4E9E..$4EAB, $4EAE..$4EBB, $4EBE..$4ECB.
 * Command bytes remain the existing canonical sound_* fields. */
typedef struct {
    uint8_t active, waveform, initial_frequency, frequency_step;
    uint8_t period, frequency_delta, repeats, initial_volume, volume_delta;
    uint8_t envelope, countdown, phase, frequency, volume;
} arcade_effect_t;

/* Original song state at $4ECE..$4EDB, $4EDE..$4EEB, $4EEE..$4EFB.
 * Cursor is a native offset within the verified music data, not a CPU PC. */
typedef struct {
    uint8_t active, waveform, shift;
    uint16_t cursor;
    uint8_t initial_volume, envelope, countdown, note, frequency, volume;
} arcade_song_t;

typedef struct {
    arcade_effect_t effects[3];
    arcade_song_t songs[3];
    uint8_t song_commands[3];                   /* $4ECC/$4EDC/$4EEC */
    uint8_t registers[16];                     /* $4E8C..$4E9B */
#ifndef EB_HW_VOICE_WRITE
    uint8_t presented_registers[16];            /* platform $5050..$505F */
    uint8_t presented_waveform[3];              /* platform $5045/$504A/$504F */
#endif
} arcade_audio_t;

/* One field per original state location. Coordinate and flag arrays retain
 * the original actor groups; typed pattern records preserve the original
 * player/Elroy, per-ghost and phase copy groups. Fixed actor routines use
 * compile-time indices, never an actor ID parameter or an interchangeable
 * actor pointer. This is native C state, not an address-indexed RAM image.
 * Address comments identify provenance, not C object offsets.
 */
typedef struct {
    arcade_sprite_t sprites[6];                /* $4C02..$4C0D */
    arcade_coord_t sprite_pixel[6];            /* $4C12..$4C1D, display registers */
    arcade_task_queue_t queue;                 /* $4C80/82, $4CC0..$4CFF */
    arcade_clock_t clock;                      /* $4C84..$4C8C */
    arcade_timed_task_t timers[16];             /* $4C90..$4CBF */
    arcade_coord_t ghost_pixel[4], player_pixel;/* $4D00..$4D09 */
    arcade_coord_t ghost_tile[4], player_tile;  /* $4D0A..$4D13 */
    arcade_coord_t ghost_step[4], player_step;  /* $4D14..$4D1D */
    arcade_coord_t ghost_next_step[4], player_next_step; /* $4D1E..$4D27 */
    uint8_t ghost_direction[4], ghost_next_direction[4]; /* $4D28..$4D2F */
    uint8_t player_direction;                  /* $4D30 */
    arcade_coord_t ghost_pixel_tile[4], player_pixel_tile; /* $4D31..$4D3A */
    uint8_t steering_direction, player_next_direction; /* $4D3B/$4D3C */
    arcade_coord_t steering_target;            /* $4D40 */
    uint16_t steering_distance;                /* $4D44 */
    arcade_player_patterns_t player_patterns; /* $4D46..$4D55 */
    arcade_ghost_patterns_t ghost_patterns[4]; /* $4D56..$4D85: four 12-byte records */
    arcade_phase_thresholds_t phase_thresholds; /* $4D86..$4D93 */
    uint8_t house_pattern;                     /* $4D94 */
    uint16_t starvation_limit, starvation_elapsed; /* $4D95/$4D97 */
    uint8_t ghost_tunnel[4], player_pause, dots_snapshot, global_dots;
    uint8_t ghost_state[4], selected, lethal;   /* $4DA0..$4DA5 */
    uint8_t frightened, ghost_frightened[4];    /* $4DA6..$4DAA */
    uint8_t ghost_inactive[4];                 /* $4DAC..$4DAF */
    uint8_t difficulty_parameter, reverse_pending[5], elroy1, elroy2;
    uint8_t release_limits[3], threshold1, threshold2; /* $4DB8..$4DBC */
    uint16_t frightened_duration;              /* $4DBD */
    uint8_t suppress_interactions, scatter_phase; /* $4DBF/$4DC1 */
    uint16_t scatter_elapsed;                  /* $4DC2 */
    uint8_t frightened_phase;                  /* $4DC8 */
    uint16_t frightened_remaining;             /* $4DCB */
    uint8_t combo;                             /* $4DD0 */
    arcade_coord_t fruit_pixel;                /* $4DD2 */
    uint8_t fruit_points;                      /* $4DD4 */
    uint8_t eaten_pending;                     /* $4DAB */
    uint8_t animation_frame, animation_clock;  /* $4DC0/$4DC4 */
    uint16_t death_elapsed;                    /* $4DC5..$4DC6 */
    uint16_t frightened_random;                /* $4DC9..$4DCA */
    uint8_t energizer_blink_clock, eaten_phase; /* $4DCF/$4DD1 */
    uint8_t score_blink_clock;                 /* $4DCE */
    uint8_t coin_lamp_mode;                    /* $4DD6 */
    uint8_t game_mode, game_substate, game_state; /* $4E00/$4E02/$4E04 */
    uint8_t intermission1_state, intermission2_state, intermission3_state; /* $4E06..$4E08 */
    uint8_t boot_state, start_state;           /* $4E01/$4E03 */
    uint8_t fruit_spawned[2], level;           /* $4E0C/D/$4E13 */
    uint8_t current_player, dots_eaten, release_dots[3], release_mode;
    uint8_t pellet_bits[30];                    /* $4E16..$4E33, bit7 first */
    uint8_t energizer_tiles[4];                 /* $4E34..$4E37, raw tile bytes */
    uint8_t lives, displayed_lives, bonus_threshold, cabinet;
    arcade_saved_player_t saved_player;        /* inactive player $4E38..$4E65 */
    uint8_t coin_history[3];                   /* $4E66..$4E68: service/coin2/coin1 */
    uint8_t pending_coins, coin_phase;         /* $4E69/$4E6A */
    uint8_t coins_per_credit, partial_coins, credits_per_coin, credits;
    uint8_t configured_lives, two_players, difficulty_start, alternate_names;
    arcade_score_record_t scores[2];           /* $4E80..$4E87 */
    uint8_t high_score[3];                     /* $4E88..$4E8A */
    uint8_t sound_extra_life, sound_frightened, sound_effects;
    arcade_audio_t audio;                      /* Original $4E sound state and hardware output. */
    uint8_t input0, input1;                     /* sampled ports $5000/$5040 */
    /* Continuation registers / adapter output, not duplicated original RAM. */
    arcade_timed_scan_t scan;
    arcade_task_event_t event;
    uint8_t difficulty_index;                 /* Native index for $4E0A selector pointer. */
    uint8_t dip_switches, direct_start;        /* platform DIP input / optional direct entry */
    uint8_t flip_screen, coin_lockout, coin_counter, start_lamps[2]; /* $5003..$5007 */
    uint8_t game_over, runtime_fault;          /* Direct-start frontend status. */
} arcade_game_t;

static CC8B_BSS arcade_game_t arcade_game;

/* -------------------------------------------------------------------------
 * Platform video and color I/O.
 * ------------------------------------------------------------------------- */

/* Legacy ARCADE_* hooks take board addresses. The common EB_HW_* hooks
 * take cell offsets after the original address-window checks. The default
 * implementation stores each plane once for the desktop and X16 readers. */
#if defined(EB_HW_TILE_READ) != defined(EB_HW_TILE_WRITE)
#error Supply both TILE operations for coherent readback
#endif
#ifndef EB_HW_TILE_WRITE
#if !defined(ARCADE_VIDEO_READ) || !defined(ARCADE_VIDEO_WRITE)
static CC8B_BSS uint8_t arcade_video_tiles[1024];
#define EB_HW_TILE_READ(cell) arcade_video_tiles[(cell)]
#define EB_HW_TILE_WRITE(cell, value) (arcade_video_tiles[(cell)] = (value))
#endif
#endif
#ifndef ARCADE_VIDEO_WRITE
static void arcade_platform_video_write(uint16_t address, uint8_t value)
{
    if (address >= 0x4000u && address < 0x4400u)
        EB_HW_TILE_WRITE((uint16_t)(address - 0x4000u), value);
}
#define ARCADE_VIDEO_WRITE(address, value) arcade_platform_video_write((address), (value))
#endif
#ifndef ARCADE_VIDEO_READ
static uint8_t arcade_platform_video_read(uint16_t address)
{
    if (address >= 0x4000u && address < 0x4400u)
        return EB_HW_TILE_READ((uint16_t)(address - 0x4000u));
    return 0u;
}
#define ARCADE_VIDEO_READ(address) arcade_platform_video_read((address))
#endif
/* A real platform overrides READ and WRITE together so both address the same
 * tile memory. The independent guards also allow write-only capture tests. */

/* Palette RAM is also sampled by the original movement code: tunnel and
 * no-turn tags are palette values. Preserve its distinct 1 KiB window. */
#if defined(EB_HW_COLOR_READ) != defined(EB_HW_COLOR_WRITE)
#error Supply both COLOR operations for coherent readback
#endif
#ifndef EB_HW_COLOR_WRITE
#if !defined(ARCADE_COLOR_READ) || !defined(ARCADE_COLOR_WRITE)
static CC8B_BSS uint8_t arcade_video_colors[1024];
#define EB_HW_COLOR_READ(cell) arcade_video_colors[(cell)]
#define EB_HW_COLOR_WRITE(cell, value) (arcade_video_colors[(cell)] = (value))
#endif
#endif
#ifndef ARCADE_COLOR_WRITE
static void arcade_platform_color_write(uint16_t address, uint8_t value)
{
    if (address >= 0x4400u && address < 0x4800u)
        EB_HW_COLOR_WRITE((uint16_t)(address - 0x4400u), value);
}
#define ARCADE_COLOR_WRITE(address, value) arcade_platform_color_write((address), (value))
#endif
#ifndef ARCADE_COLOR_READ
static uint8_t arcade_platform_color_read(uint16_t address)
{
    if (address >= 0x4400u && address < 0x4800u)
        return EB_HW_COLOR_READ((uint16_t)(address - 0x4400u));
    return 0u;
}
#define ARCADE_COLOR_READ(address) arcade_platform_color_read((address))
#endif

/* -------------------------------------------------------------------------
 * Presented sprite output.
 * ------------------------------------------------------------------------- */

/* Actual sprite register outputs, not another game-state view. Image bits
 * are now the hardware format: image number in bits7..2, flips in bits1..0. */
#ifndef EB_HW_SPRITE_WRITE
static CC8B_HOT arcade_sprite_t arcade_sprite_output[6];

static CC8B_HOT arcade_coord_t arcade_sprite_output_pixel[6];
#endif

/* -------------------------------------------------------------------------
 * Original constants and tables.
 * ------------------------------------------------------------------------- */

static const arcade_coord_t arcade_steps[4] = {
    { 0x00u, 0xffu }, { 0x01u, 0x00u },
    { 0x00u, 0x01u }, { 0xffu, 0x00u }
};

/* $2B17: six-digit BCD stores actual points. The local listing table is
 * corrected against the complete pacman.6h CRC32/SHA1; see test provenance. */
static const uint16_t arcade_score_awards[14] = {
    0x0010u, 0x0050u, 0x0200u, 0x0400u, 0x0800u, 0x1600u, 0x0100u,
    0x0300u, 0x0500u, 0x0700u, 0x1000u, 0x2000u, 0x3000u, 0x5000u
};

/* $330F..$3434: seven masks then seven phase words per record. Each mask
 * is decoded from the original high-word-first order into a native uint32_t. */
static const arcade_speed_profile_t arcade_speed_profiles[7] = {
    { { 0x2a552a55UL, 0x55555555UL, 0x2a552a55UL, 0x4a5294a5UL }, { 0x25252525UL, 0x22222222UL, 0x01010101UL },
      { { 0x0258u, 0x0708u, 0x0960u, 0x0e10u, 0x1068u, 0x1770u, 0x1914u } } },
    { { 0x4a5294a5UL, 0x2aaa5555UL, 0x2a552a55UL, 0x4a5294a5UL }, { 0x24924925UL, 0x24489122UL, 0x01010101UL },
      { { 0u, 0u, 0u, 0u, 0u, 0u, 0u } } },
    { { 0x2a552a55UL, 0x55555555UL, 0x2aaa5555UL, 0x2a552a55UL }, { 0x4a5294a5UL, 0x24489122UL, 0x44210844UL },
      { { 0x0258u, 0x0834u, 0x09d8u, 0x0fb4u, 0x1158u, 0x1608u, 0x1734u } } },
    { { 0x55555555UL, 0x6ad56ad5UL, 0x6aaad555UL, 0x55555555UL }, { 0x2aaa5555UL, 0x24922492UL, 0x22222222UL },
      { { 0x01a4u, 0x0654u, 0x07f8u, 0x0ca8u, 0x0dd4u, 0x1284u, 0x13b0u } } },
    { { 0x6ad56ad5UL, 0x5ad6b5adUL, 0x5ad6b5adUL, 0x6ad56ad5UL }, { 0x6aaad555UL, 0x24924925UL, 0x24489122UL },
      { { 0x01a4u, 0x0654u, 0x07f8u, 0x0ca8u, 0x0dd4u, 0xfffeu, 0xffffu } } },
    { { 0x6d6d6d6dUL, 0x6d6d6d6dUL, 0x6db6db6dUL, 0x6d6d6d6dUL }, { 0x5ad6b5adUL, 0x25252525UL, 0x24922492UL },
      { { 0x012cu, 0x05dcu, 0x0708u, 0x0bb8u, 0x0ce4u, 0xfffeu, 0xffffu } } },
    { { 0x6ad56ad5UL, 0x6ad56ad5UL, 0x6db6db6dUL, 0x6d6d6d6dUL }, { 0x5ad6b5adUL, 0x24489122UL, 0x24922492UL },
      { { 0x012cu, 0x05dcu, 0x0708u, 0x0bb8u, 0x0ce4u, 0xfffeu, 0xffffu } } }
};

/* $0796..$0813: speed, $4DB0 parameter, release, Elroy, frightened and
 * starvation selectors. No meaning is guessed for the $4DB0 parameter. */
static const uint8_t arcade_difficulty_profiles[21][6] = {
    {3,1,1,0,2,0}, {4,1,2,1,3,0}, {4,1,3,2,4,1}, {4,2,3,2,5,1},
    {5,0,3,2,6,2}, {5,1,3,3,3,2}, {5,2,3,3,6,2}, {5,2,3,3,6,2},
    {5,0,3,4,7,2}, {5,1,3,4,3,2}, {5,2,3,4,6,2}, {5,2,3,5,7,2},
    {5,0,3,5,7,2}, {5,2,3,5,5,2}, {5,1,3,6,7,2}, {5,2,3,6,7,2},
    {5,2,3,6,8,2}, {5,2,3,6,7,2}, {5,2,3,7,8,2}, {5,2,3,7,8,2},
    {6,2,3,7,8,2}
};

static const uint8_t arcade_release_profiles[4][3] = { /* $0843..$084E */
    {20,30,70}, {0,30,60}, {0,0,50}, {0,0,0}
};

static const uint8_t arcade_elroy_profiles[9][2] = { /* $084F..$0860 */
    {20,10}, {30,15}, {40,20}, {50,25}, {60,30}, {80,40},
    {100,50}, {120,60}, {140,70}
};

static const uint16_t arcade_frightened_profiles[9] = { /* $0861..$0872 */
    960,840,720,600,480,360,240,120,1
};

static const uint16_t arcade_starvation_profiles[3] = {240,240,180};

/* Original data $3435..$35B1. */
static const uint8_t arcade_maze_stream[381] = {
    0x40u,0xfcu,0xd0u,0xd2u,0xd2u,0xd2u,0xd2u,0xd2u,0xd2u,0xd2u,0xd2u,0xd4u,0xfcu,0xfcu,0xfcu,0xdau,
    0x02u,0xdcu,0xfcu,0xfcu,0xfcu,0xd0u,0xd2u,0xd2u,0xd2u,0xd2u,0xd6u,0xd8u,0xd2u,0xd2u,0xd2u,0xd2u,
    0xd4u,0xfcu,0xdau,0x09u,0xdcu,0xfcu,0xfcu,0xfcu,0xdau,0x02u,0xdcu,0xfcu,0xfcu,0xfcu,0xdau,0x05u,
    0xdeu,0xe4u,0x05u,0xdcu,0xfcu,0xdau,0x02u,0xe6u,0xe8u,0xeau,0x02u,0xe6u,0xeau,0x02u,0xdcu,0xfcu,
    0xfcu,0xfcu,0xdau,0x02u,0xdcu,0xfcu,0xfcu,0xfcu,0xdau,0x02u,0xe6u,0xeau,0x02u,0xe7u,0xebu,0x02u,
    0xe6u,0xeau,0x02u,0xdcu,0xfcu,0xdau,0x02u,0xdeu,0xfcu,0xe4u,0x02u,0xdeu,0xe4u,0x02u,0xdcu,0xfcu,
    0xfcu,0xfcu,0xdau,0x02u,0xdcu,0xfcu,0xfcu,0xfcu,0xdau,0x02u,0xdeu,0xe4u,0x05u,0xdeu,0xe4u,0x02u,
    0xdcu,0xfcu,0xdau,0x02u,0xdeu,0xfcu,0xe4u,0x02u,0xdeu,0xe4u,0x02u,0xdcu,0xfcu,0xfcu,0xfcu,0xdau,
    0x02u,0xdcu,0xfcu,0xfcu,0xfcu,0xdau,0x02u,0xdeu,0xf2u,0xe8u,0xe8u,0xeau,0x02u,0xdeu,0xe4u,0x02u,
    0xdcu,0xfcu,0xdau,0x02u,0xe7u,0xe9u,0xebu,0x02u,0xe7u,0xebu,0x02u,0xe7u,0xd2u,0xd2u,0xd2u,0xebu,
    0x02u,0xe7u,0xd2u,0xd2u,0xd2u,0xebu,0x02u,0xe7u,0xe9u,0xe9u,0xe9u,0xebu,0x02u,0xdeu,0xe4u,0x02u,
    0xdcu,0xfcu,0xdau,0x1bu,0xdeu,0xe4u,0x02u,0xdcu,0xfcu,0xdau,0x02u,0xe6u,0xe8u,0xf8u,0x02u,0xf6u,
    0xe8u,0xe8u,0xe8u,0xe8u,0xe8u,0xe8u,0xf8u,0x02u,0xf6u,0xe8u,0xe8u,0xe8u,0xeau,0x02u,0xe6u,0xf8u,
    0x02u,0xf6u,0xe8u,0xe8u,0xf4u,0xe4u,0x02u,0xdcu,0xfcu,0xdau,0x02u,0xdeu,0xfcu,0xe4u,0x02u,0xf7u,
    0xe9u,0xe9u,0xf5u,0xf3u,0xe9u,0xe9u,0xf9u,0x02u,0xf7u,0xe9u,0xe9u,0xe9u,0xebu,0x02u,0xdeu,0xe4u,
    0x02u,0xf7u,0xe9u,0xe9u,0xf5u,0xe4u,0x02u,0xdcu,0xfcu,0xdau,0x02u,0xdeu,0xfcu,0xe4u,0x05u,0xdeu,
    0xe4u,0x0bu,0xdeu,0xe4u,0x05u,0xdeu,0xe4u,0x02u,0xdcu,0xfcu,0xdau,0x02u,0xdeu,0xfcu,0xe4u,0x02u,
    0xe6u,0xeau,0x02u,0xdeu,0xe4u,0x02u,0xecu,0xd3u,0xd3u,0xd3u,0xeeu,0x02u,0xe6u,0xeau,0x02u,0xdeu,
    0xe4u,0x02u,0xe6u,0xeau,0x02u,0xdeu,0xe4u,0x02u,0xdcu,0xfcu,0xdau,0x02u,0xe7u,0xe9u,0xebu,0x02u,
    0xdeu,0xe4u,0x02u,0xe7u,0xebu,0x02u,0xdcu,0xfcu,0xfcu,0xfcu,0xdau,0x02u,0xdeu,0xe4u,0x02u,0xe7u,
    0xebu,0x02u,0xdeu,0xe4u,0x02u,0xe7u,0xebu,0x02u,0xdcu,0xfcu,0xdau,0x06u,0xdeu,0xe4u,0x05u,0xf0u,
    0xfcu,0xfcu,0xfcu,0xdau,0x02u,0xdeu,0xe4u,0x05u,0xdeu,0xe4u,0x05u,0xdcu,0xfcu,0xfau,0xe8u,0xe8u,
    0xe8u,0xeau,0x02u,0xdeu,0xf2u,0xe8u,0xe8u,0xeau,0x02u,0xceu,0xfcu,0xfcu,0xfcu,0xdau,0x02u,0xdeu,
    0xf2u,0xe8u,0xe8u,0xeau,0x02u,0xdeu,0xf2u,0xe8u,0xe8u,0xeau,0x02u,0xdcu,0x00u,
};

/* Original data $35B5..$36A4. */
static const uint8_t arcade_pellet_deltas[240] = {
    0x62u,0x01u,0x02u,0x01u,0x01u,0x01u,0x01u,0x0cu,0x01u,0x01u,0x04u,0x01u,0x01u,0x01u,0x04u,0x04u,
    0x03u,0x0cu,0x03u,0x03u,0x03u,0x04u,0x04u,0x03u,0x0cu,0x03u,0x01u,0x01u,0x01u,0x03u,0x04u,0x04u,
    0x03u,0x0cu,0x06u,0x03u,0x04u,0x04u,0x03u,0x0cu,0x06u,0x03u,0x04u,0x01u,0x01u,0x01u,0x01u,0x01u,
    0x01u,0x01u,0x01u,0x01u,0x01u,0x01u,0x01u,0x01u,0x01u,0x01u,0x01u,0x01u,0x01u,0x01u,0x01u,0x01u,
    0x01u,0x01u,0x01u,0x01u,0x03u,0x04u,0x04u,0x0fu,0x03u,0x06u,0x04u,0x04u,0x0fu,0x03u,0x06u,0x04u,
    0x04u,0x01u,0x01u,0x01u,0x0cu,0x03u,0x01u,0x01u,0x01u,0x03u,0x04u,0x04u,0x03u,0x0cu,0x03u,0x03u,
    0x03u,0x04u,0x04u,0x03u,0x0cu,0x03u,0x03u,0x03u,0x04u,0x01u,0x01u,0x01u,0x01u,0x03u,0x0cu,0x01u,
    0x01u,0x01u,0x03u,0x01u,0x01u,0x01u,0x08u,0x18u,0x08u,0x18u,0x04u,0x01u,0x01u,0x01u,0x01u,0x03u,
    0x0cu,0x01u,0x01u,0x01u,0x03u,0x01u,0x01u,0x01u,0x04u,0x04u,0x03u,0x0cu,0x03u,0x03u,0x03u,0x04u,
    0x04u,0x03u,0x0cu,0x03u,0x03u,0x03u,0x04u,0x04u,0x01u,0x01u,0x01u,0x0cu,0x03u,0x01u,0x01u,0x01u,
    0x03u,0x04u,0x04u,0x0fu,0x03u,0x06u,0x04u,0x04u,0x0fu,0x03u,0x06u,0x04u,0x01u,0x01u,0x01u,0x01u,
    0x01u,0x01u,0x01u,0x01u,0x01u,0x01u,0x01u,0x01u,0x01u,0x01u,0x01u,0x01u,0x01u,0x01u,0x01u,0x01u,
    0x01u,0x01u,0x01u,0x01u,0x01u,0x03u,0x04u,0x04u,0x03u,0x0cu,0x06u,0x03u,0x04u,0x04u,0x03u,0x0cu,
    0x06u,0x03u,0x04u,0x04u,0x03u,0x0cu,0x03u,0x01u,0x01u,0x01u,0x03u,0x04u,0x04u,0x03u,0x0cu,0x03u,
    0x03u,0x03u,0x04u,0x01u,0x02u,0x01u,0x01u,0x01u,0x01u,0x0cu,0x01u,0x01u,0x04u,0x01u,0x01u,0x01u,
};

/* A round starts with $4DC9 = 0. For the first 1,024 draws the low ten
 * bits of the address visit every slot exactly once. Store the original
 * two-bit results in those slots, four per byte. No extra cursor or RAM.
 * See ARCADE.md for the round bound. Use ARCADE_FULL_DIRECTIONS when
 * injecting arbitrary seeds or running modified rules outside this domain. */
#ifndef ARCADE_FULL_DIRECTIONS
static const uint8_t arcade_frightened_directions[256] = {
    0x89u, 0xf3u, 0x83u, 0xeau, 0xa6u, 0x8fu, 0xf0u, 0x52u, 0x1au, 0xe5u, 0x09u, 0x80u, 0x79u, 0x64u, 0xa6u, 0x2eu,
    0x6bu, 0x4du, 0x90u, 0x18u, 0x18u, 0x69u, 0x55u, 0x80u, 0x06u, 0x24u, 0x2du, 0x42u, 0xe8u, 0x42u, 0x31u, 0x49u,
    0x46u, 0x78u, 0x82u, 0x0fu, 0xa6u, 0x12u, 0x72u, 0x95u, 0x4du, 0x13u, 0x9fu, 0x68u, 0xc6u, 0x75u, 0x51u, 0x87u,
    0x7du, 0x8du, 0x6eu, 0xb8u, 0x15u, 0x57u, 0x07u, 0xacu, 0xd6u, 0x26u, 0x51u, 0xa1u, 0x34u, 0x97u, 0x95u, 0xe7u,
    0x25u, 0xc9u, 0x87u, 0xa4u, 0xd0u, 0x28u, 0x5au, 0x99u, 0xb0u, 0x10u, 0x5du, 0x59u, 0x12u, 0x22u, 0x55u, 0x80u,
    0xc4u, 0x76u, 0x4du, 0xe2u, 0x95u, 0x46u, 0x52u, 0xa4u, 0x61u, 0x90u, 0x59u, 0xd6u, 0x56u, 0x10u, 0x65u, 0x61u,
    0x62u, 0x52u, 0x90u, 0x55u, 0xbau, 0x9bu, 0x9fu, 0xa4u, 0x74u, 0x69u, 0x98u, 0xbfu, 0x11u, 0x36u, 0x54u, 0xb7u,
    0xd5u, 0x25u, 0xaeu, 0x35u, 0xcau, 0x9au, 0x1eu, 0x49u, 0x69u, 0x65u, 0x97u, 0x93u, 0x03u, 0x10u, 0x59u, 0x4fu,
    0xbbu, 0x5au, 0xc8u, 0x63u, 0xeeu, 0x83u, 0x4bu, 0xaeu, 0xf6u, 0x52u, 0x6au, 0x69u, 0x03u, 0x8au, 0x22u, 0xc6u,
    0xbau, 0x5au, 0x44u, 0xd9u, 0xa9u, 0xdeu, 0xb5u, 0x46u, 0xc6u, 0x28u, 0x59u, 0x61u, 0x20u, 0x64u, 0xbau, 0x8au,
    0xa0u, 0x05u, 0xdeu, 0xf2u, 0x4bu, 0xa7u, 0x96u, 0x2bu, 0x66u, 0x27u, 0xa4u, 0x5au, 0xafu, 0x2du, 0x54u, 0xadu,
    0x8eu, 0x90u, 0x3au, 0x5cu, 0xa3u, 0x92u, 0x64u, 0xc9u, 0x2au, 0x67u, 0x9au, 0x69u, 0xa6u, 0x90u, 0x7au, 0x6bu,
    0xa9u, 0x01u, 0x4bu, 0xcau, 0xe4u, 0x1eu, 0xd3u, 0x43u, 0xa5u, 0xe9u, 0xb7u, 0xabu, 0x5au, 0x2bu, 0x69u, 0x35u,
    0x03u, 0xd6u, 0x76u, 0x14u, 0xa4u, 0x1fu, 0xc4u, 0x21u, 0xcfu, 0xc3u, 0x34u, 0x44u, 0x95u, 0x80u, 0x16u, 0xa2u,
    0x68u, 0xcdu, 0xcbu, 0xa8u, 0x95u, 0x81u, 0x87u, 0x20u, 0xc2u, 0x40u, 0xb8u, 0x55u, 0x0du, 0x48u, 0x53u, 0x2cu,
    0x05u, 0x42u, 0xf0u, 0x9bu, 0xacu, 0x80u, 0x89u, 0xc3u, 0x8au, 0x49u, 0xb1u, 0x54u, 0xa2u, 0xbau, 0x61u, 0x2du,
};
#else
/* $2A23 source data after $2929 AND 3: four addresses per byte,
 * least-significant pair first. All 8,192 source positions are preserved.
 * This is direction data, not executable ROM. Both source banks were
 * independently verified by CRC32 and SHA1; see tests/REFERENCE_PROVENANCE.md.
 * Packed SHA256: 4cc46119e1409e617fd5015a1be08a69c8554cf95cd70a2fffe6578a2240fb96.
 */
static const uint8_t arcade_frightened_directions[2048] = {
    0x7bu, 0xffu, 0x0fu, 0xedu, 0x2du, 0x6cu, 0xfcu, 0x7bu, 0xfdu, 0x7bu, 0xb9u, 0x87u, 0x81u, 0x1cu, 0x0bu, 0xceu,
    0x20u, 0x40u, 0xa0u, 0x08u, 0x39u, 0x02u, 0x5cu, 0xaeu, 0x83u, 0x1du, 0xe4u, 0xe4u, 0xe4u, 0xe4u, 0xe4u, 0x34u,
    0x4eu, 0x4eu, 0x4eu, 0x24u, 0x2cu, 0x5cu, 0x55u, 0x85u, 0x41u, 0x10u, 0xe2u, 0x2eu, 0xbbu, 0x86u, 0xb8u, 0xcbu,
    0xaeu, 0x22u, 0xeeu, 0xb2u, 0xebu, 0x24u, 0x49u, 0x10u, 0x05u, 0xe9u, 0xb7u, 0xc9u, 0x37u, 0xe9u, 0xb7u, 0xc9u,
    0x37u, 0xe9u, 0xb7u, 0xc9u, 0x37u, 0x96u, 0x41u, 0x81u, 0xf4u, 0x52u, 0x42u, 0x43u, 0x22u, 0x64u, 0x46u, 0x22u,
    0x64u, 0x46u, 0x11u, 0x35u, 0x99u, 0xb6u, 0xd6u, 0xd2u, 0xa2u, 0x28u, 0x8au, 0xd2u, 0xd2u, 0x92u, 0xe4u, 0x41u,
    0x24u, 0x49u, 0x10u, 0x51u, 0x19u, 0x8bu, 0x63u, 0x1du, 0x34u, 0x6du, 0x59u, 0x8au, 0xa1u, 0x28u, 0x46u, 0x45u,
    0x55u, 0x25u, 0x0eu, 0x82u, 0x08u, 0x26u, 0x5cu, 0x01u, 0x77u, 0x59u, 0xa0u, 0x2fu, 0xa3u, 0x88u, 0x0bu, 0x2cu,
    0x4fu, 0x49u, 0xf8u, 0x32u, 0xeeu, 0xcbu, 0x89u, 0x88u, 0x04u, 0xcau, 0xe2u, 0x2cu, 0x1fu, 0xa4u, 0xe3u, 0x85u,
    0xd8u, 0x36u, 0xacu, 0x29u, 0xccu, 0x1eu, 0x65u, 0x01u, 0xd0u, 0x98u, 0x6au, 0x2bu, 0x23u, 0x3cu, 0xeau, 0xaeu,
    0x0au, 0x3bu, 0xeeu, 0xeeu, 0x8au, 0x5au, 0x32u, 0xe2u, 0x2eu, 0x0au, 0x25u, 0x99u, 0xb3u, 0xbau, 0x88u, 0xe6u,
    0xb4u, 0x8bu, 0xbau, 0xc3u, 0xaau, 0xa0u, 0x86u, 0x99u, 0x1bu, 0x22u, 0x9bu, 0xa9u, 0xabu, 0x76u, 0xb8u, 0x65u,
    0xe8u, 0xecu, 0xffu, 0xdau, 0xacu, 0x1au, 0x3eu, 0x65u, 0x24u, 0x14u, 0x57u, 0x8bu, 0x2eu, 0xbbu, 0x2au, 0xd7u,
    0x79u, 0xe6u, 0x9au, 0xfdu, 0x34u, 0x7fu, 0x3fu, 0x0eu, 0x8bu, 0xc3u, 0x25u, 0x64u, 0xa5u, 0x95u, 0x90u, 0x95u,
    0x5au, 0x42u, 0x46u, 0x4au, 0x09u, 0x19u, 0x29u, 0xa9u, 0x86u, 0x24u, 0x92u, 0xa6u, 0xa5u, 0x49u, 0xe0u, 0x79u,
    0x59u, 0x5eu, 0xe2u, 0xecu, 0xa5u, 0xe6u, 0x0cu, 0xc3u, 0x72u, 0x0cu, 0xc3u, 0xb0u, 0x3cu, 0x25u, 0x85u, 0x55u,
    0xabu, 0xc3u, 0xa2u, 0x1au, 0x92u, 0xfau, 0x40u, 0xc0u, 0x40u, 0xc0u, 0x40u, 0xc0u, 0x40u, 0xc0u, 0x40u, 0xc0u,
    0x40u, 0xc0u, 0x00u, 0x00u, 0x00u, 0x9du, 0x15u, 0xd1u, 0x74u, 0x0cu, 0x8bu, 0x54u, 0xc5u, 0xd6u, 0x49u, 0x95u,
    0x74u, 0x59u, 0x57u, 0xefu, 0x9du, 0x54u, 0x69u, 0x97u, 0x77u, 0xe5u, 0xd6u, 0x49u, 0x95u, 0x77u, 0x79u, 0x57u,
    0xedu, 0x9du, 0x54u, 0x59u, 0x97u, 0x4du, 0x93u, 0x5eu, 0x5eu, 0x15u, 0x1du, 0xd7u, 0x30u, 0x99u, 0xb8u, 0x68u,
    0xe6u, 0x22u, 0x81u, 0x14u, 0x74u, 0x7du, 0x61u, 0x91u, 0x69u, 0x90u, 0x6du, 0x4du, 0xd3u, 0x16u, 0x79u, 0x95u,
    0xd6u, 0x71u, 0x5fu, 0x25u, 0xdau, 0x94u, 0xa9u, 0x36u, 0x75u, 0xa2u, 0x4du, 0xd2u, 0x16u, 0xaau, 0x4du, 0x69u,
    0x66u, 0x4bu, 0xb2u, 0x92u, 0x92u, 0xd9u, 0x92u, 0x9cu, 0x64u, 0x59u, 0xb3u, 0x25u, 0xa9u, 0x74u, 0xbbu, 0x96u,
    0xe1u, 0x58u, 0x92u, 0xa0u, 0x48u, 0xd0u, 0xddu, 0xe7u, 0xddu, 0xb9u, 0xdfu, 0x22u, 0x60u, 0x3du, 0x1du, 0xf3u,
    0xbcu, 0xb4u, 0x98u, 0x66u, 0x3au, 0xe3u, 0x53u, 0xadu, 0x9au, 0xa1u, 0x24u, 0xaau, 0x09u, 0xf0u, 0x60u, 0xe2u,
    0xf9u, 0x2cu, 0xbau, 0x93u, 0xb8u, 0xcau, 0xb6u, 0xadu, 0xd6u, 0x2du, 0x6bu, 0x88u, 0x62u, 0xd3u, 0xb5u, 0x2cu,
    0xcfu, 0x3cu, 0x0eu, 0xcfu, 0xaeu, 0x2bu, 0x9au, 0xcbu, 0x47u, 0x4bu, 0x65u, 0xf9u, 0xaeu, 0x2au, 0x86u, 0x24u,
    0x1eu, 0x01u, 0x51u, 0x40u, 0x60u, 0x04u, 0x46u, 0x40u, 0x60u, 0xa0u, 0x80u, 0xa0u, 0x80u, 0xa0u, 0x80u, 0xa0u,
    0x80u, 0x80u, 0x08u, 0xcbu, 0xa0u, 0x5au, 0xfeu, 0xc3u, 0x52u, 0xc9u, 0xffu, 0x1fu, 0x4bu, 0x5fu, 0x90u, 0x49u,
    0xe9u, 0xb3u, 0x34u, 0x25u, 0xf9u, 0x4bu, 0x4du, 0x25u, 0x99u, 0x97u, 0xbcu, 0x54u, 0x54u, 0x92u, 0x59u, 0xd9u,
    0x4bu, 0x4du, 0x25u, 0x99u, 0x95u, 0x77u, 0x21u, 0x64u, 0x43u, 0x4bu, 0xb8u, 0x15u, 0xabu, 0xf5u, 0x9bu, 0xafu,
    0xf9u, 0x1au, 0xb3u, 0x35u, 0x9bu, 0xa3u, 0x79u, 0x1bu, 0xb7u, 0x79u, 0x59u, 0xbbu, 0xb9u, 0x9bu, 0x8bu, 0xb9u,
    0x9bu, 0x8fu, 0xf9u, 0xa8u, 0x8fu, 0x59u, 0x10u, 0xc1u, 0x19u, 0xc1u, 0x19u, 0xc1u, 0x19u, 0x49u, 0x14u, 0x35u,
    0x11u, 0x8au, 0x80u, 0x00u, 0x3au, 0x18u, 0x02u, 0x02u, 0x32u, 0x23u, 0x12u, 0x01u, 0x04u, 0x00u, 0x94u, 0xfbu,
    0x85u, 0xabu, 0xa6u, 0x61u, 0x12u, 0x21u, 0x89u, 0xa1u, 0x89u, 0x1du, 0xf3u, 0x70u, 0x0cu, 0xcbu, 0xc0u, 0x88u,
    0xbau, 0x89u, 0x33u, 0x08u, 0xafu, 0x84u, 0xfau, 0xa4u, 0x0au, 0x86u, 0x52u, 0xd3u, 0xd4u, 0x49u, 0x9bu, 0xb6u,
    0x79u, 0x11u, 0x96u, 0x99u, 0xdau, 0x84u, 0x88u, 0xb3u, 0x38u, 0xa9u, 0xb3u, 0xe9u, 0x4bu, 0x32u, 0x0du, 0x44u,
    0xe2u, 0xa8u, 0x4eu, 0xe2u, 0x58u, 0x4fu, 0x03u, 0x21u, 0xa5u, 0xa6u, 0x99u, 0x26u, 0xb6u, 0x2au, 0x8au, 0xa6u,
    0x63u, 0x62u, 0xd3u, 0xb5u, 0x1cu, 0xcfu, 0x33u, 0x1cu, 0xc3u, 0x32u, 0x8au, 0x8eu, 0xd3u, 0x31u, 0x20u, 0x06u,
    0x23u, 0xeau, 0x26u, 0xceu, 0xe0u, 0x62u, 0x03u, 0x21u, 0x8bu, 0x62u, 0x6au, 0xc9u, 0x42u, 0x90u, 0x86u, 0x24u,
    0x00u, 0x00u, 0x00u, 0x30u, 0x2du, 0xc7u, 0x33u, 0x5du, 0xf3u, 0x43u, 0x48u, 0x8bu, 0xa2u, 0x8au, 0xa2u, 0x2bu,
    0x28u, 0x2fu, 0xedu, 0xdau, 0xeeu, 0xeeu, 0xeeu, 0xeeu, 0xeeu, 0xeeu, 0xeeu, 0x6eu, 0x08u, 0x8bu, 0x62u, 0x8bu,
    0xa2u, 0x87u, 0x17u, 0x21u, 0x2du, 0xaau, 0xc2u, 0x6au, 0xd3u, 0xa6u, 0xa5u, 0x85u, 0x49u, 0x92u, 0x34u, 0xddu,
    0x98u, 0x34u, 0x05u, 0x45u, 0x51u, 0xa2u, 0x27u, 0x6au, 0xb3u, 0x77u, 0x72u, 0xb8u, 0x96u, 0xc3u, 0x9au, 0xe3u,
    0x4du, 0xdeu, 0xc9u, 0x96u, 0x73u, 0xdeu, 0x9fu, 0xfbu, 0x5bu, 0xceu, 0x79u, 0x7fu, 0x9eu, 0x34u, 0x79u, 0x27u,
    0x5bu, 0xc6u, 0x59u, 0x73u, 0xe6u, 0xecu, 0x19u, 0x67u, 0xcfu, 0xd9u, 0xd6u, 0xe4u, 0x9du, 0x6cu, 0x39u, 0xe7u,
    0xddu, 0xb9u, 0xb7u, 0xe5u, 0x9cu, 0x77u, 0xe7u, 0x69u, 0x93u, 0x77u, 0xb2u, 0x65u, 0x9cu, 0xb5u, 0x67u, 0xeeu,
    0x9eu, 0x71u, 0xf6u, 0x9eu, 0x5du, 0x64u, 0xaau, 0xeau, 0x52u, 0x20u, 0x2du, 0xc7u, 0xd6u, 0x7au, 0xa4u, 0x2du,
    0xc4u, 0xdeu, 0x44u, 0x75u, 0xa8u, 0x88u, 0xe8u, 0x14u, 0x88u, 0x28u, 0x0bu, 0xb2u, 0x5cu, 0x2eu, 0xa2u, 0x2cu,
    0x26u, 0x8du, 0xb4u, 0x84u, 0xb4u, 0x50u, 0x5du, 0x14u, 0x48u, 0x2eu, 0x49u, 0x92u, 0x08u, 0xa1u, 0x16u, 0x49u,
    0x9au, 0x4au, 0x92u, 0x49u, 0x96u, 0x39u, 0x62u, 0x68u, 0x82u, 0x0bu, 0x6eu, 0x59u, 0x45u, 0x65u, 0x81u, 0xf6u,
    0x54u, 0x97u, 0x05u, 0x9au, 0x5bu, 0x96u, 0x26u, 0x4eu, 0x28u, 0x45u, 0x9au, 0xa4u, 0x96u, 0x65u, 0x96u, 0x66u,
    0x9eu, 0x48u, 0x92u, 0xd0u, 0x42u, 0x6bu, 0x5au, 0x59u, 0x51u, 0x20u, 0x7du, 0x9au, 0x5bu, 0xb5u, 0x45u, 0x81u,
    0xb4u, 0xa6u, 0x59u, 0xe2u, 0xa9u, 0xf6u, 0x55u, 0x17u, 0x05u, 0x92u, 0x6bu, 0x9au, 0x24u, 0x5eu, 0xa8u, 0x45u,
    0x92u, 0xa6u, 0x9au, 0x66u, 0x9au, 0x67u, 0x88u, 0xa4u, 0x09u, 0x2cu, 0xb0u, 0xe7u, 0x15u, 0x95u, 0x05u, 0x5au,
    0x9eu, 0x6bu, 0xf5u, 0x65u, 0x81u, 0xa6u, 0x9eu, 0xe7u, 0x09u, 0xeau, 0x55u, 0x5du, 0x16u, 0x68u, 0xeeu, 0x79u,
    0x9au, 0x10u, 0x4au, 0x91u, 0x26u, 0xa9u, 0xe7u, 0x99u, 0x57u, 0x84u, 0x88u, 0x48u, 0x26u, 0xa5u, 0x8du, 0xe5u,
    0xacu, 0xadu, 0x2du, 0x65u, 0x95u, 0x64u, 0x27u, 0x8fu, 0x55u, 0x59u, 0x5eu, 0xd6u, 0xb4u, 0x58u, 0x28u, 0xaau,
    0x20u, 0xfeu, 0x09u, 0xe2u, 0x9fu, 0x20u, 0xfeu, 0x09u, 0xe2u, 0x1fu, 0xfeu, 0x59u, 0x23u, 0x8du, 0xaau, 0xa8u,
    0x98u, 0x53u, 0x42u, 0xe2u, 0x84u, 0x04u, 0x5au, 0xe9u, 0x0au, 0xcau, 0xb3u, 0xb0u, 0xc6u, 0x4au, 0x0bu, 0x81u,
    0xbdu, 0x61u, 0x40u, 0x50u, 0xdbu, 0xdau, 0xf6u, 0xb2u, 0x6cu, 0xdbu, 0xb6u, 0x6du, 0xdbu, 0xb6u, 0x6du, 0x00u,
    0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x80u,
    0x4bu, 0x81u, 0xd6u, 0x2cu, 0xc6u, 0x58u, 0x69u, 0x4du, 0x12u, 0x24u, 0x41u, 0x20u, 0x6du, 0x94u, 0xd5u, 0xb5u,
    0x34u, 0x49u, 0xdeu, 0x64u, 0x95u, 0xe8u, 0xe4u, 0x45u, 0xd0u, 0xe4u, 0x4du, 0xe0u, 0x21u, 0x15u, 0x78u, 0x58u,
    0x05u, 0x1eu, 0x5au, 0x5eu, 0x5eu, 0xd2u, 0x00u, 0x62u, 0x0du, 0x64u, 0xdau, 0x40u, 0x76u, 0xdeu, 0x50u, 0x47u,
    0xb1u, 0x14u, 0x9cu, 0x44u, 0x54u, 0x5du, 0x14u, 0x48u, 0x26u, 0x49u, 0x92u, 0xd0u, 0x6au, 0xd6u, 0x92u, 0xe4u,
    0x15u, 0x25u, 0x59u, 0x9au, 0x13u, 0x6eu, 0x8du, 0x16u, 0x9cu, 0x54u, 0x54u, 0x5du, 0x16u, 0x68u, 0x66u, 0x59u,
    0x9au, 0xd0u, 0x4au, 0xdeu, 0x96u, 0x25u, 0x5du, 0x99u, 0x14u, 0x9cu, 0x64u, 0x54u, 0x5du, 0x14u, 0x48u, 0xa6u,
    0x69u, 0x92u, 0x90u, 0x51u, 0x7du, 0x51u, 0x20u, 0xa9u, 0xa6u, 0x59u, 0x42u, 0xa3u, 0x59u, 0xa6u, 0x69u, 0x6bu,
    0x9au, 0x75u, 0x95u, 0x5au, 0x70u, 0xd2u, 0x51u, 0x75u, 0x59u, 0xa0u, 0x99u, 0xe7u, 0x69u, 0x42u, 0x47u, 0xb5u,
    0x65u, 0x81u, 0xb6u, 0xe7u, 0x79u, 0x42u, 0x23u, 0x79u, 0xe6u, 0x79u, 0x7bu, 0x9eu, 0x76u, 0x59u, 0x2fu, 0x6cu,
    0x20u, 0xbdu, 0x64u, 0xcdu, 0x92u, 0xb3u, 0xbau, 0x19u, 0xccu, 0xb0u, 0x88u, 0xb3u, 0x53u, 0x91u, 0x98u, 0x23u,
    0x79u, 0x4bu, 0x56u, 0xb8u, 0x59u, 0xc3u, 0xeeu, 0xeeu, 0xa6u, 0xbbu, 0xbbu, 0xbbu, 0xbbu, 0xbfu, 0xb5u, 0x15u,
    0x9cu, 0x98u, 0x55u, 0x90u, 0x4au, 0xb0u, 0xbau, 0x09u, 0x48u, 0xa7u, 0x58u, 0x5bu, 0x27u, 0x15u, 0x85u, 0x6bu,
    0xcdu, 0xaau, 0xc9u, 0xeau, 0xc5u, 0x2au, 0xc1u, 0x6au, 0xcdu, 0xaau, 0xd9u, 0xeau, 0xd5u, 0x2au, 0xd1u, 0x6au,
    0xddu, 0x1au, 0x8au, 0x56u, 0xabu, 0x2bu, 0xd6u, 0x56u, 0x74u, 0x12u, 0x56u, 0x56u, 0x86u, 0xa4u, 0x4du, 0x5du,
    0x92u, 0xa5u, 0xb9u, 0xecu, 0xedu, 0x11u, 0x8du, 0x49u, 0xfbu, 0x9eu, 0xb5u, 0x2du, 0x69u, 0xfbu, 0x96u, 0xb7u,
    0xadu, 0xedu, 0x49u, 0x9au, 0x24u, 0x85u, 0xbbu, 0x65u, 0xaau, 0x7au, 0xe0u, 0xe5u, 0xedu, 0x75u, 0x9du, 0x04u,
    0x9eu, 0x75u, 0x48u, 0x68u, 0x47u, 0x84u, 0x37u, 0x91u, 0xbau, 0x09u, 0x17u, 0x88u, 0xb8u, 0x74u, 0x6fu, 0x6du,
    0xabu, 0xddu, 0x79u, 0xdbu, 0x48u, 0xf7u, 0xd6u, 0xb5u, 0xdau, 0x9du, 0x77u, 0x8du, 0x74u, 0x6fu, 0x5du, 0xabu,
    0xddu, 0x79u, 0xd7u, 0x2cu, 0xeau, 0x26u, 0x6cu, 0xaeu, 0x05u, 0xd2u, 0xf7u, 0x96u, 0xadu, 0xf6u, 0x9du, 0x67u,
    0x23u, 0x7du, 0x6fu, 0xd5u, 0x6au, 0xdfu, 0x79u, 0x35u, 0xd2u, 0xf7u, 0x56u, 0xadu, 0xf6u, 0x9du, 0x57u, 0x63u,
    0xedu, 0x49u, 0x4bu, 0x51u, 0xd2u, 0x98u, 0xbau, 0xccu, 0xa2u, 0x1cu, 0xd9u, 0x24u, 0x29u, 0x2du, 0xdau, 0xe4u,
    0xb4u, 0x64u, 0x4au, 0xa4u, 0xd8u, 0x36u, 0x6du, 0x23u, 0xd2u, 0xe8u, 0x4du, 0xd2u, 0xd6u, 0x5au, 0xa3u, 0x34u,
    0x59u, 0x5bu, 0xa3u, 0x8du, 0xd6u, 0xa4u, 0x6du, 0xadu, 0x37u, 0x6au, 0x93u, 0xb7u, 0x35u, 0x59u, 0x99u, 0x32u,
    0xa2u, 0xa4u, 0x08u, 0x09u, 0x4au, 0x8au, 0x90u, 0x20u, 0x24u, 0xa4u, 0x1au, 0x96u, 0x0bu, 0x08u, 0x0au, 0x08u,
    0x0au, 0x08u, 0x4au, 0x42u, 0x4au, 0x42u, 0x92u, 0xaeu, 0x59u, 0x9eu, 0x65u, 0xb9u, 0xb3u, 0x66u, 0x90u, 0xa3u,
    0x92u, 0x9au, 0x27u, 0xa4u, 0x27u, 0xceu, 0x9au, 0x41u, 0x8eu, 0x86u, 0x24u, 0xb7u, 0x3au, 0x96u, 0xfcu, 0x7au,
    0x03u, 0x6du, 0x66u, 0x96u, 0x2bu, 0xa5u, 0x24u, 0x94u, 0x9au, 0x52u, 0x4au, 0xa9u, 0x49u, 0xaeu, 0x94u, 0x9eu,
    0x50u, 0x5au, 0x4au, 0xe9u, 0xa5u, 0x64u, 0xb9u, 0x82u, 0x7eu, 0x9bu, 0x80u, 0xa0u, 0x82u, 0xa0u, 0xe4u, 0x4au,
    0x29u, 0x09u, 0xf8u, 0xb7u, 0x29u, 0x18u, 0x3au, 0x4au, 0x97u, 0x37u, 0x79u, 0xa7u, 0x9fu, 0x36u, 0x59u, 0xa7u,
    0x9fu, 0x35u, 0x79u, 0xa7u, 0x9fu, 0x34u, 0x59u, 0xa7u, 0x1fu, 0x92u, 0x35u, 0xd9u, 0x92u, 0xb3u, 0x15u, 0x21u,
    0x69u, 0xb8u, 0x49u, 0xa3u, 0x8du, 0x48u, 0x91u, 0x37u, 0x6bu, 0x49u, 0xe8u, 0x65u, 0xf9u, 0x69u, 0xb3u, 0x94u,
    0x84u, 0x56u, 0x96u, 0x9fu, 0x35u, 0x6bu, 0x49u, 0xe8u, 0x65u, 0xf9u, 0x49u, 0xb3u, 0x94u, 0x84u, 0x56u, 0x96u,
    0xdfu, 0x5fu, 0xb9u, 0x46u, 0x69u, 0x3bu, 0x52u, 0x92u, 0x96u, 0x1au, 0x11u, 0x8fu, 0x94u, 0xa4u, 0xa5u, 0x46u,
    0x84u, 0xaau, 0xa9u, 0x9bu, 0x9du, 0x69u, 0x90u, 0x0eu, 0x3fu, 0xe6u, 0x89u, 0x66u, 0x8au, 0x62u, 0x36u, 0x0au,
    0x8bu, 0xf0u, 0x86u, 0xafu, 0x92u, 0x34u, 0xbdu, 0xe4u, 0x2eu, 0x49u, 0x93u, 0x68u, 0xa6u, 0x28u, 0x66u, 0xa3u,
    0x30u, 0x08u, 0x6fu, 0xbeu, 0xf9u, 0xe2u, 0x8bu, 0x92u, 0x66u, 0x65u, 0x55u, 0x8du, 0x08u, 0xa7u, 0x49u, 0x7bu,
    0x96u, 0x0bu, 0x93u, 0xe4u, 0xc2u, 0x54u, 0xd4u, 0x88u, 0x90u, 0xb4u, 0x65u, 0xb9u, 0x30u, 0x49u, 0x2eu, 0x4cu,
    0x9au, 0x94u, 0x24u, 0x49u, 0x45u, 0x45u, 0x81u, 0xb4u, 0x95u, 0x8bu, 0x65u, 0x75u, 0x71u, 0xe1u, 0x62u, 0x49u,
    0x5du, 0x48u, 0x81u, 0x55u, 0x97u, 0x24u, 0x8cu, 0x36u, 0x48u, 0xa3u, 0x14u, 0x9cu, 0x6cu, 0x27u, 0xd6u, 0x92u,
    0x04u, 0x13u, 0xe1u, 0xbau, 0x65u, 0x15u, 0x0au, 0x0bu, 0xa5u, 0x81u, 0xbfu, 0x60u, 0x5fu, 0x82u, 0x59u, 0x5bu,
    0x71u, 0x1au, 0xaau, 0xd3u, 0x6eu, 0xbbu, 0x45u, 0xaeu, 0x4au, 0x2eu, 0xe2u, 0x68u, 0xb9u, 0x88u, 0x16u, 0xf2u,
    0x53u, 0x56u, 0x16u, 0x68u, 0x9au, 0x24u, 0x49u, 0x45u, 0x45u, 0xc1u, 0x65u, 0x29u, 0x96u, 0x67u, 0x9au, 0x27u,
    0x59u, 0x9au, 0xa5u, 0x79u, 0x92u, 0xb5u, 0x24u, 0x15u, 0xa4u, 0x24u, 0xa4u, 0x24u, 0xe4u, 0x65u, 0xe5u, 0x65u,
    0x85u, 0xbbu, 0xf9u, 0x2au, 0x69u, 0x32u, 0xb8u, 0x4bu, 0x9au, 0x0cu, 0xb6u, 0x4bu, 0x9au, 0x0cu, 0xb6u, 0x49u,
    0x9au, 0x0cu, 0xeau, 0x72u, 0x47u, 0xdeu, 0x68u, 0xdbu, 0x25u, 0x59u, 0xdbu, 0x21u, 0xb5u, 0x24u, 0x8du, 0x34u,
    0x8du, 0x55u, 0x25u, 0xd6u, 0xbau, 0x94u, 0xa4u, 0xa5u, 0x46u, 0xc4u, 0xecu, 0x2du, 0x4bu, 0x49u, 0x5au, 0x6au,
    0x44u, 0xccu, 0xdeu, 0xbau, 0x94u, 0xa4u, 0xa5u, 0x46u, 0xc4u, 0xacu, 0x2du, 0x4bu, 0x49u, 0x5au, 0x6au, 0x44u,
    0xccu, 0x52u, 0x92u, 0x96u, 0x1au, 0x11u, 0x91u, 0xdbu, 0x92u, 0x8bu, 0xbfu, 0x58u, 0x2eu, 0x8au, 0x85u, 0xecu,
    0xedu, 0x0cu, 0x87u, 0x96u, 0xa8u, 0x3cu, 0xa4u, 0x65u, 0x65u, 0x81u, 0xa6u, 0x49u, 0x92u, 0x54u, 0x54u, 0x14u,
    0x48u, 0x81u, 0x95u, 0x65u, 0x58u, 0xe3u, 0x65u, 0x89u, 0xb6u, 0x21u, 0x25u, 0x69u, 0xa9u, 0x11u, 0xf1u, 0x48u,
    0x3bu, 0x52u, 0x92u, 0x96u, 0x1au, 0x11u, 0x8fu, 0x94u, 0xa4u, 0xa5u, 0x46u, 0x44u, 0xe6u, 0x82u, 0xe6u, 0xa2u,
    0x5cu, 0x9eu, 0x8bu, 0xa5u, 0x21u, 0x4bu, 0x2bu, 0xc7u, 0x20u, 0x25u, 0x2au, 0x1fu, 0x75u, 0x51u, 0x51u, 0x20u,
    0x49u, 0x9au, 0x65u, 0x95u, 0x95u, 0x05u, 0x5au, 0xe0u, 0xa5u, 0x19u, 0xdau, 0x58u, 0x5du, 0xe2u, 0x2du, 0x49u,
    0x49u, 0x5au, 0x6au, 0x44u, 0x6cu, 0xd6u, 0x9au, 0x94u, 0xa4u, 0xa5u, 0x46u, 0xc4u, 0x26u, 0x25u, 0x69u, 0xa9u,
    0x11u, 0x11u, 0xb9u, 0x27u, 0xb9u, 0x58u, 0x93u, 0xe5u, 0x22u, 0x79u, 0xc8u, 0xd6u, 0xd6u, 0xf2u, 0x69u, 0x89u,
    0xcau, 0x4bu, 0x5cu, 0x56u, 0x16u, 0x68u, 0x9au, 0xa4u, 0x69u, 0x45u, 0x45u, 0x81u, 0x14u, 0x58u, 0x79u, 0x86u,
    0x37u, 0x5eu, 0x94u, 0x48u, 0xbbu, 0x52u, 0x92u, 0x96u, 0x1au, 0x11u, 0xa7u, 0xb6u, 0x29u, 0x25u, 0x69u, 0xa9u,
    0x11u, 0x71u, 0x4au, 0x49u, 0x5au, 0x6au, 0x44u, 0x64u, 0xaeu, 0x6au, 0x2eu, 0xe2u, 0xebu, 0xb9u, 0xb8u, 0x12u,
    0xb2u, 0xb6u, 0xf8u, 0xacu, 0x52u, 0xa2u, 0xf2u, 0xd3u, 0x17u, 0x15u, 0x05u, 0x92u, 0xa4u, 0x79u, 0x5eu, 0x59u,
    0x59u, 0xa0u, 0x05u, 0x5eu, 0x2fu, 0x55u, 0x9au, 0x6bu, 0xa3u, 0x9au, 0x3au, 0x1au, 0xa2u, 0x8eu, 0x78u, 0x67u,
    0xcdu, 0x56u, 0x2bu, 0xa9u, 0xf4u, 0x9au, 0xaau, 0x48u, 0x48u, 0x69u, 0xb3u, 0xd6u, 0x5au, 0x6au, 0xbdu, 0xa4u,
    0x2au, 0x1au, 0x56u, 0xdeu, 0xecu, 0xb5u, 0x9au, 0x6au, 0xafu, 0xa9u, 0x8au, 0x84u, 0x96u, 0x34u, 0x4bu, 0xadu,
    0xa7u, 0xdeu, 0x4bu, 0xaau, 0xa2u, 0xe1u, 0x05u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x50u
};
#endif

/* $0EFD..$0F3B: sprite, palette, score-table index for levels0..20. */
static const uint8_t arcade_fruit_profiles[21][3] = {
    { 0x00u, 0x14u, 0x06u },
    { 0x01u, 0x0fu, 0x07u },
    { 0x02u, 0x15u, 0x08u },
    { 0x02u, 0x15u, 0x08u },
    { 0x04u, 0x14u, 0x09u },
    { 0x04u, 0x14u, 0x09u },
    { 0x05u, 0x17u, 0x0au },
    { 0x05u, 0x17u, 0x0au },
    { 0x06u, 0x09u, 0x0bu },
    { 0x06u, 0x09u, 0x0bu },
    { 0x03u, 0x16u, 0x0cu },
    { 0x03u, 0x16u, 0x0cu },
    { 0x07u, 0x16u, 0x0du },
    { 0x07u, 0x16u, 0x0du },
    { 0x07u, 0x16u, 0x0du },
    { 0x07u, 0x16u, 0x0du },
    { 0x07u, 0x16u, 0x0du },
    { 0x07u, 0x16u, 0x0du },
    { 0x07u, 0x16u, 0x0du },
    { 0x07u, 0x16u, 0x0du },
    { 0x07u, 0x16u, 0x0du },
};

/* All52 original text records in the55-entry $36A5 table.
 * Complete program-bank CRC32/SHA1 checks establish their bytes.
 * Entries$18..$1A contain nontext pointers$0001/$0002/$0003.
 * Raw palette extents include original cross-record reads. */
#define ARCADE_MESSAGE_COUNT 55u


static const uint16_t arcade_message_offsets[55] = {
    0u,16u,31u,46u,71u,87u,103u,115u,138u,158u,192u,225u,252u,278u,293u,308u,323u,338u,352u,366u,393u,409u,425u,441u,65535u,65535u,65535u,457u,465u,475u,485u,495u,505u,515u,525u,535u,551u,567u,590u,613u,636u,659u,672u,689u,701u,714u,727u,736u,751u,766u,781u,796u,812u,828u,844u
};

static const uint8_t arcade_message_data[860] = {
    0xd4u,0x83u,0x48u,0x49u,0x47u,0x48u,0x40u,0x53u,0x43u,0x4fu,0x52u,0x45u,0x2fu,0x8fu,0x2fu,0x80u,
    0x3bu,0x80u,0x43u,0x52u,0x45u,0x44u,0x49u,0x54u,0x40u,0x40u,0x40u,0x2fu,0x8fu,0x2fu,0x80u,0x3bu,
    0x80u,0x46u,0x52u,0x45u,0x45u,0x40u,0x50u,0x4cu,0x41u,0x59u,0x2fu,0x8fu,0x2fu,0x80u,0x8cu,0x02u,
    0x50u,0x4cu,0x41u,0x59u,0x45u,0x52u,0x40u,0x4fu,0x4eu,0x45u,0x2fu,0x85u,0x2fu,0x10u,0x10u,0x1au,
    0x1au,0x1au,0x1au,0x1au,0x1au,0x10u,0x10u,0x8cu,0x02u,0x50u,0x4cu,0x41u,0x59u,0x45u,0x52u,0x40u,
    0x54u,0x57u,0x4fu,0x2fu,0x85u,0x2fu,0x80u,0x92u,0x02u,0x47u,0x41u,0x4du,0x45u,0x40u,0x40u,0x4fu,
    0x56u,0x45u,0x52u,0x2fu,0x81u,0x2fu,0x80u,0x52u,0x02u,0x52u,0x45u,0x41u,0x44u,0x59u,0x5bu,0x2fu,
    0x89u,0x2fu,0x90u,0xeeu,0x02u,0x50u,0x55u,0x53u,0x48u,0x40u,0x53u,0x54u,0x41u,0x52u,0x54u,0x40u,
    0x42u,0x55u,0x54u,0x54u,0x4fu,0x4eu,0x2fu,0x87u,0x2fu,0x80u,0xb2u,0x02u,0x31u,0x40u,0x50u,0x4cu,
    0x41u,0x59u,0x45u,0x52u,0x40u,0x4fu,0x4eu,0x4cu,0x59u,0x40u,0x2fu,0x85u,0x2fu,0x80u,0xb2u,0x02u,
    0x31u,0x40u,0x4fu,0x52u,0x40u,0x32u,0x40u,0x50u,0x4cu,0x41u,0x59u,0x45u,0x52u,0x53u,0x2fu,0x85u,
    0x00u,0x2fu,0x00u,0x80u,0x00u,0x96u,0x03u,0x42u,0x4fu,0x4eu,0x55u,0x53u,0x40u,0x50u,0x55u,0x43u,
    0x96u,0x03u,0x42u,0x4fu,0x4eu,0x55u,0x53u,0x40u,0x50u,0x41u,0x43u,0x3bu,0x4du,0x41u,0x4eu,0x40u,
    0x46u,0x4fu,0x52u,0x40u,0x40u,0x40u,0x30u,0x30u,0x30u,0x40u,0x5du,0x5eu,0x5fu,0x2fu,0x8eu,0x2fu,
    0x80u,0x3au,0x03u,0x5cu,0x40u,0x31u,0x39u,0x38u,0x30u,0x40u,0x4du,0x49u,0x44u,0x57u,0x41u,0x59u,
    0x40u,0x4du,0x46u,0x47u,0x25u,0x43u,0x4fu,0x25u,0x2fu,0x83u,0x2fu,0x80u,0xc3u,0x02u,0x43u,0x48u,
    0x41u,0x52u,0x41u,0x43u,0x54u,0x45u,0x52u,0x40u,0x3au,0x40u,0x4eu,0x49u,0x43u,0x4bu,0x4eu,0x41u,
    0x4du,0x45u,0x2fu,0x8fu,0x2fu,0x80u,0x65u,0x01u,0x26u,0x42u,0x4cu,0x49u,0x4eu,0x4bu,0x59u,0x26u,
    0x40u,0x2fu,0x81u,0x2fu,0x80u,0x65u,0x01u,0x26u,0x42u,0x42u,0x42u,0x42u,0x42u,0x42u,0x42u,0x26u,
    0x2fu,0x81u,0x2fu,0x80u,0x68u,0x01u,0x26u,0x50u,0x49u,0x4eu,0x4bu,0x59u,0x26u,0x40u,0x40u,0x2fu,
    0x83u,0x2fu,0x80u,0x68u,0x01u,0x26u,0x44u,0x44u,0x44u,0x44u,0x44u,0x44u,0x44u,0x26u,0x2fu,0x83u,
    0x2fu,0x80u,0x76u,0x02u,0x10u,0x40u,0x31u,0x30u,0x40u,0x5du,0x5eu,0x5fu,0x2fu,0x9fu,0x2fu,0x80u,
    0x78u,0x02u,0x14u,0x40u,0x35u,0x30u,0x40u,0x5du,0x5eu,0x5fu,0x2fu,0x9fu,0x2fu,0x80u,0x3du,0x03u,
    0x5cu,0x40u,0x31u,0x39u,0x38u,0x30u,0x40u,0x4du,0x49u,0x44u,0x57u,0x41u,0x59u,0x40u,0x4du,0x46u,
    0x47u,0x25u,0x43u,0x4fu,0x25u,0x2fu,0x83u,0x2fu,0x80u,0xc5u,0x02u,0x3bu,0x53u,0x48u,0x41u,0x44u,
    0x4fu,0x57u,0x40u,0x40u,0x40u,0x2fu,0x81u,0x2fu,0x80u,0xc5u,0x02u,0x3bu,0x41u,0x41u,0x41u,0x41u,
    0x41u,0x41u,0x41u,0x41u,0x3bu,0x2fu,0x81u,0x2fu,0x80u,0xc8u,0x02u,0x3bu,0x53u,0x50u,0x45u,0x45u,
    0x44u,0x59u,0x40u,0x40u,0x40u,0x2fu,0x83u,0x2fu,0x80u,0xc8u,0x02u,0x3bu,0x43u,0x43u,0x43u,0x43u,
    0x43u,0x43u,0x43u,0x43u,0x3bu,0x2fu,0x83u,0x2fu,0x80u,0x12u,0x02u,0x81u,0x85u,0x2fu,0x83u,0x2fu,
    0x90u,0x32u,0x02u,0x40u,0x82u,0x85u,0x40u,0x2fu,0x83u,0x2fu,0x90u,0x32u,0x02u,0x40u,0x83u,0x85u,
    0x40u,0x2fu,0x83u,0x2fu,0x90u,0x32u,0x02u,0x40u,0x84u,0x85u,0x40u,0x2fu,0x83u,0x2fu,0x90u,0x32u,
    0x02u,0x40u,0x86u,0x8du,0x8eu,0x2fu,0x83u,0x2fu,0x90u,0x32u,0x02u,0x87u,0x88u,0x8du,0x8eu,0x2fu,
    0x83u,0x2fu,0x90u,0x32u,0x02u,0x89u,0x8au,0x8du,0x8eu,0x2fu,0x83u,0x2fu,0x90u,0x32u,0x02u,0x8bu,
    0x8cu,0x8du,0x8eu,0x2fu,0x83u,0x2fu,0x90u,0x04u,0x03u,0x4du,0x45u,0x4du,0x4fu,0x52u,0x59u,0x40u,
    0x40u,0x4fu,0x4bu,0x2fu,0x8fu,0x2fu,0x80u,0x04u,0x03u,0x42u,0x41u,0x44u,0x40u,0x40u,0x40u,0x40u,
    0x52u,0x40u,0x4du,0x2fu,0x8fu,0x2fu,0x80u,0x08u,0x03u,0x46u,0x52u,0x45u,0x45u,0x40u,0x40u,0x50u,
    0x4cu,0x41u,0x59u,0x40u,0x40u,0x40u,0x40u,0x40u,0x40u,0x40u,0x2fu,0x8fu,0x2fu,0x80u,0x08u,0x03u,
    0x31u,0x40u,0x43u,0x4fu,0x49u,0x4eu,0x40u,0x40u,0x31u,0x40u,0x43u,0x52u,0x45u,0x44u,0x49u,0x54u,
    0x40u,0x2fu,0x8fu,0x2fu,0x80u,0x08u,0x03u,0x31u,0x40u,0x43u,0x4fu,0x49u,0x4eu,0x40u,0x40u,0x32u,
    0x40u,0x43u,0x52u,0x45u,0x44u,0x49u,0x54u,0x53u,0x2fu,0x8fu,0x2fu,0x80u,0x08u,0x03u,0x32u,0x40u,
    0x43u,0x4fu,0x49u,0x4eu,0x53u,0x40u,0x31u,0x40u,0x43u,0x52u,0x45u,0x44u,0x49u,0x54u,0x40u,0x2fu,
    0x8fu,0x2fu,0x80u,0x0cu,0x03u,0x50u,0x41u,0x43u,0x3bu,0x4du,0x41u,0x4eu,0x2fu,0x8fu,0x2fu,0x80u,
    0x0au,0x03u,0x42u,0x4fu,0x4eu,0x55u,0x53u,0x40u,0x40u,0x4eu,0x4fu,0x4eu,0x45u,0x2fu,0x8fu,0x2fu,
    0x80u,0x0au,0x03u,0x42u,0x4fu,0x4eu,0x55u,0x53u,0x40u,0x2fu,0x8fu,0x2fu,0x80u,0x0eu,0x03u,0x54u,
    0x41u,0x42u,0x4cu,0x45u,0x40u,0x40u,0x2fu,0x8fu,0x2fu,0x80u,0x0eu,0x03u,0x55u,0x50u,0x52u,0x49u,
    0x47u,0x48u,0x54u,0x2fu,0x8fu,0x2fu,0x80u,0x0au,0x02u,0x30u,0x30u,0x30u,0x2fu,0x8fu,0x2fu,0x80u,
    0x6bu,0x01u,0x26u,0x49u,0x4eu,0x4bu,0x59u,0x26u,0x40u,0x40u,0x40u,0x2fu,0x85u,0x2fu,0x80u,0x6bu,
    0x01u,0x26u,0x46u,0x46u,0x46u,0x46u,0x46u,0x46u,0x46u,0x26u,0x2fu,0x85u,0x2fu,0x80u,0x6eu,0x01u,
    0x26u,0x43u,0x4cu,0x59u,0x44u,0x45u,0x26u,0x40u,0x40u,0x2fu,0x87u,0x2fu,0x80u,0x6eu,0x01u,0x26u,
    0x48u,0x48u,0x48u,0x48u,0x48u,0x48u,0x48u,0x26u,0x2fu,0x87u,0x2fu,0x80u,0xcbu,0x02u,0x3bu,0x42u,
    0x41u,0x53u,0x48u,0x46u,0x55u,0x4cu,0x40u,0x40u,0x2fu,0x85u,0x2fu,0x80u,0xcbu,0x02u,0x3bu,0x45u,
    0x45u,0x45u,0x45u,0x45u,0x45u,0x45u,0x45u,0x3bu,0x2fu,0x85u,0x2fu,0x80u,0xceu,0x02u,0x3bu,0x50u,
    0x4fu,0x4bu,0x45u,0x59u,0x40u,0x40u,0x40u,0x40u,0x2fu,0x87u,0x2fu,0x80u,0xceu,0x02u,0x3bu,0x47u,
    0x47u,0x47u,0x47u,0x47u,0x47u,0x47u,0x47u,0x3bu,0x2fu,0x87u,0x2fu,0x80u,
};

/* Original normal/hard level-select data $0068..$008C and fruit glyph/color pairs $3B08..$3B2F. */
static const uint8_t arcade_level_selectors[37] = {
    0x00u,0x01u,0x02u,0x03u,0x04u,0x05u,0x06u,0x07u,0x08u,0x09u,0x0au,0x0bu,0x0cu,0x0du,0x0eu,0x0fu,
    0x10u,0x11u,0x12u,0x13u,0x14u,
    0x01u,0x03u,0x04u,0x06u,0x07u,0x08u,0x09u,0x0au,0x0bu,0x0cu,0x0du,0x0eu,0x0fu,0x10u,0x11u,0x14u,
};

static const uint8_t arcade_fruit_icons[40] = {
    0x90u,0x14u,0x94u,0x0fu,0x98u,0x15u,0x98u,0x15u,0xa0u,0x14u,0xa0u,0x14u,0xa4u,0x17u,0xa4u,0x17u,
    0xa8u,0x09u,0xa8u,0x09u,0x9cu,0x16u,0x9cu,0x16u,0xacu,0x16u,0xacu,0x16u,0xacu,0x16u,0xacu,0x16u,
    0xacu,0x16u,0xacu,0x16u,0xacu,0x16u,0xacu,0x16u,
};

static const uint8_t arcade_bonus_thresholds[4] = { 0x10u, 0x15u, 0x20u, 0xffu };

/* Original sound parameter tables $3B30..$3BC7 and music streams $3BD4..$3CDF.
 * F0 loop words at $3C56/$3CDC are normalized to native stream offsets. */
static const uint8_t arcade_effect_data[152] = {
    0x73u,0x20u,0x00u,0x0cu,0x00u,0x0au,0x1fu,0x00u,0x72u,0x20u,0xfbu,0x87u,0x00u,0x02u,0x0fu,0x00u,
    0x36u,0x20u,0x04u,0x8cu,0x00u,0x00u,0x06u,0x00u,0x36u,0x28u,0x05u,0x8bu,0x00u,0x00u,0x06u,0x00u,
    0x36u,0x30u,0x06u,0x8au,0x00u,0x00u,0x06u,0x00u,0x36u,0x3cu,0x07u,0x89u,0x00u,0x00u,0x06u,0x00u,
    0x36u,0x48u,0x08u,0x88u,0x00u,0x00u,0x06u,0x00u,0x24u,0x00u,0x06u,0x08u,0x00u,0x00u,0x0au,0x00u,
    0x40u,0x70u,0xfau,0x10u,0x00u,0x00u,0x0au,0x00u,0x70u,0x04u,0x00u,0x00u,0x00u,0x00u,0x08u,0x00u,
    0x42u,0x18u,0xfdu,0x06u,0x00u,0x01u,0x0cu,0x00u,0x42u,0x04u,0x03u,0x06u,0x00u,0x01u,0x0cu,0x00u,
    0x56u,0x0cu,0xffu,0x8cu,0x00u,0x02u,0x0fu,0x00u,0x05u,0x00u,0x02u,0x20u,0x00u,0x01u,0x0cu,0x00u,
    0x41u,0x20u,0xffu,0x86u,0xfeu,0x1cu,0x0fu,0xffu,0x70u,0x00u,0x01u,0x0cu,0x00u,0x01u,0x08u,0x00u,
    0x01u,0x02u,0x04u,0x08u,0x10u,0x20u,0x40u,0x80u,0x00u,0x57u,0x5cu,0x61u,0x67u,0x6du,0x74u,0x7bu,
    0x82u,0x8au,0x92u,0x9au,0xa3u,0xadu,0xb8u,0xc3u,
};

static const uint8_t arcade_music_data[268] = {
    0xf1u,0x02u,0xf2u,0x03u,0xf3u,0x0fu,0xf4u,0x01u,0x82u,0x70u,0x69u,0x82u,0x70u,0x69u,0x83u,0x70u,
    0x6au,0x83u,0x70u,0x6au,0x82u,0x70u,0x69u,0x82u,0x70u,0x69u,0x89u,0x8bu,0x8du,0x8eu,0xffu,0xf1u,
    0x02u,0xf2u,0x03u,0xf3u,0x0fu,0xf4u,0x01u,0x67u,0x50u,0x30u,0x47u,0x30u,0x67u,0x50u,0x30u,0x47u,
    0x30u,0x67u,0x50u,0x30u,0x47u,0x30u,0x4bu,0x10u,0x4cu,0x10u,0x4du,0x10u,0x4eu,0x10u,0x67u,0x50u,
    0x30u,0x47u,0x30u,0x67u,0x50u,0x30u,0x47u,0x30u,0x67u,0x50u,0x30u,0x47u,0x30u,0x4bu,0x10u,0x4cu,
    0x10u,0x4du,0x10u,0x4eu,0x10u,0x67u,0x50u,0x30u,0x47u,0x30u,0x67u,0x50u,0x30u,0x47u,0x30u,0x67u,
    0x50u,0x30u,0x47u,0x30u,0x4bu,0x10u,0x4cu,0x10u,0x4du,0x10u,0x4eu,0x10u,0x77u,0x20u,0x4eu,0x10u,
    0x4du,0x10u,0x4cu,0x10u,0x4au,0x10u,0x47u,0x10u,0x46u,0x10u,0x65u,0x30u,0x66u,0x30u,0x67u,0x40u,
    0x70u,0xf0u,0x27u,0x00u,0xf1u,0x00u,0xf2u,0x02u,0xf3u,0x0fu,0xf4u,0x00u,0x42u,0x50u,0x4eu,0x50u,
    0x49u,0x50u,0x46u,0x50u,0x4eu,0x49u,0x70u,0x66u,0x70u,0x43u,0x50u,0x4fu,0x50u,0x4au,0x50u,0x47u,
    0x50u,0x4fu,0x4au,0x70u,0x67u,0x70u,0x42u,0x50u,0x4eu,0x50u,0x49u,0x50u,0x46u,0x50u,0x4eu,0x49u,
    0x70u,0x66u,0x70u,0x45u,0x46u,0x47u,0x50u,0x47u,0x48u,0x49u,0x50u,0x49u,0x4au,0x4bu,0x50u,0x6eu,
    0xffu,0xf1u,0x01u,0xf2u,0x01u,0xf3u,0x0fu,0xf4u,0x00u,0x26u,0x67u,0x26u,0x67u,0x26u,0x67u,0x23u,
    0x44u,0x42u,0x47u,0x30u,0x67u,0x2au,0x8bu,0x70u,0x26u,0x67u,0x26u,0x67u,0x26u,0x67u,0x23u,0x44u,
    0x42u,0x47u,0x30u,0x67u,0x23u,0x84u,0x70u,0x26u,0x67u,0x26u,0x67u,0x26u,0x67u,0x23u,0x44u,0x42u,
    0x47u,0x30u,0x67u,0x29u,0x6au,0x2bu,0x6cu,0x30u,0x2cu,0x6du,0x40u,0x2bu,0x6cu,0x29u,0x6au,0x67u,
    0x20u,0x29u,0x6au,0x40u,0x26u,0x87u,0x70u,0xf0u,0xc9u,0x00u,0x00u,0x00u,
};

static const uint16_t arcade_music_start[3][2] = { {0u,31u}, {132u,193u}, {266u,267u} };

/* Original 82s126.1m waveform PROM, independently hash-verified. */
const uint8_t arcade_sound_wavetable[256] = {
    0x07u,0x09u,0x0au,0x0bu,0x0cu,0x0du,0x0du,0x0eu,0x0eu,0x0eu,0x0du,0x0du,0x0cu,0x0bu,0x0au,0x09u,
    0x07u,0x05u,0x04u,0x03u,0x02u,0x01u,0x01u,0x00u,0x00u,0x00u,0x01u,0x01u,0x02u,0x03u,0x04u,0x05u,
    0x07u,0x0cu,0x0eu,0x0eu,0x0du,0x0bu,0x09u,0x0au,0x0bu,0x0bu,0x0au,0x09u,0x06u,0x04u,0x03u,0x05u,
    0x07u,0x09u,0x0bu,0x0au,0x08u,0x05u,0x04u,0x03u,0x03u,0x04u,0x05u,0x03u,0x01u,0x00u,0x00u,0x02u,
    0x07u,0x0au,0x0cu,0x0du,0x0eu,0x0du,0x0cu,0x0au,0x07u,0x04u,0x02u,0x01u,0x00u,0x01u,0x02u,0x04u,
    0x07u,0x0bu,0x0du,0x0eu,0x0du,0x0bu,0x07u,0x03u,0x01u,0x00u,0x01u,0x03u,0x07u,0x0eu,0x07u,0x00u,
    0x07u,0x0du,0x0bu,0x08u,0x0bu,0x0du,0x09u,0x06u,0x0bu,0x0eu,0x0cu,0x07u,0x09u,0x0au,0x06u,0x02u,
    0x07u,0x0cu,0x08u,0x04u,0x05u,0x07u,0x02u,0x00u,0x03u,0x08u,0x05u,0x01u,0x03u,0x06u,0x03u,0x01u,
    0x00u,0x08u,0x0fu,0x07u,0x01u,0x08u,0x0eu,0x07u,0x02u,0x08u,0x0du,0x07u,0x03u,0x08u,0x0cu,0x07u,
    0x04u,0x08u,0x0bu,0x07u,0x05u,0x08u,0x0au,0x07u,0x06u,0x08u,0x09u,0x07u,0x07u,0x08u,0x08u,0x07u,
    0x07u,0x08u,0x06u,0x09u,0x05u,0x0au,0x04u,0x0bu,0x03u,0x0cu,0x02u,0x0du,0x01u,0x0eu,0x00u,0x0fu,
    0x00u,0x0fu,0x01u,0x0eu,0x02u,0x0du,0x03u,0x0cu,0x04u,0x0bu,0x05u,0x0au,0x06u,0x09u,0x07u,0x08u,
    0x00u,0x01u,0x02u,0x03u,0x04u,0x05u,0x06u,0x07u,0x08u,0x09u,0x0au,0x0bu,0x0cu,0x0du,0x0eu,0x0fu,
    0x0fu,0x0eu,0x0du,0x0cu,0x0bu,0x0au,0x09u,0x08u,0x07u,0x06u,0x05u,0x04u,0x03u,0x02u,0x01u,0x00u,
    0x00u,0x01u,0x02u,0x03u,0x04u,0x05u,0x06u,0x07u,0x08u,0x09u,0x0au,0x0bu,0x0cu,0x0du,0x0eu,0x0fu,
    0x00u,0x01u,0x02u,0x03u,0x04u,0x05u,0x06u,0x07u,0x08u,0x09u,0x0au,0x0bu,0x0cu,0x0du,0x0eu,0x0fu,
};

/* -------------------------------------------------------------------------
 * Forward declarations for shared entry points.
 * ------------------------------------------------------------------------- */

/* Original shared movement-tail entries, also called by returning eyes. */
void arcade_step_blinky(uint8_t lookahead_color);
void arcade_step_pinky(uint8_t lookahead_color);
void arcade_step_inky(uint8_t lookahead_color);
void arcade_step_clyde(uint8_t lookahead_color);
void arcade_credits_display(void);
void arcade_coin_lamps_tick(void);
void arcade_target_player_auto(void);
uint8_t arcade_attract_tick(void);
void arcade_intermission_tick(void);
void arcade_intermission_sprite_positions(void);
void arcade_sound_stage(void);
void arcade_sound_tick(void);
static void arcade_intermission_lane_tiles(void);
static void arcade_movement_substep(void);

/* -------------------------------------------------------------------------
 * Coordinate and platform-address helpers.
 * ------------------------------------------------------------------------- */

static uint16_t arcade_pack(arcade_coord_t position)
{
    return (uint16_t)((uint16_t)position.row |
                      ((uint16_t)position.column << 8));
}

static arcade_coord_t arcade_unpack(uint16_t position)
{
    arcade_coord_t result;
    result.row = (uint8_t)position;
    result.column = (uint8_t)(position >> 8);
    return result;
}

/* $2000..$200E: independent byte additions, deliberately no carry between
 * coordinates. This differs from the packed-word targeting calculations.
 */
arcade_coord_t arcade_add_coord(arcade_coord_t a, arcade_coord_t b)
{
    arcade_coord_t result;
    result.row = (uint8_t)(a.row + b.row);
    result.column = (uint8_t)(a.column + b.column);
    return result;
}

/* $2018..$202C: row gets $20; column gets $1E. The annotated pseudocode
 * in the reference swaps these offsets, so the instructions are decisive.
 */
arcade_coord_t arcade_pixel_to_tile(arcade_coord_t pixel)
{
    arcade_coord_t result;
    result.row = (uint8_t)((pixel.row >> 3) + 0x20u);
    result.column = (uint8_t)((pixel.column >> 3) + 0x1eu);
    return result;
}

/* $202D..$2051 (also reached through JP at $0065).
 * Return an arcade video address for an adapter to interpret, not a host
 * pointer. Three discarded SLA carries mean that only five column bits
 * survive, even for coordinates outside the ordinary maze rectangle.
 */
uint16_t arcade_tile_address(arcade_coord_t tile)
{
    uint8_t row = (uint8_t)(tile.row - 0x20u);
    /* The original three byte shifts discard the column bias and leave
     * five bits. Finish the 32-byte stride with two word shifts. */
    uint8_t stride = (uint8_t)(tile.column << 3);
    return (uint16_t)(0x4040u + ((uint16_t)stride << 2) + row);
}

/* $2A12..$2A22: unsigned 8-by-8 multiplication, full 16-bit result.
 * An unsigned word operand is intentional on compilers with 16-bit int.
 */
uint16_t arcade_square(uint8_t value)
{
    return (uint16_t)((uint16_t)value * (uint16_t)value);
}

/* $29EA..$2A11: absolute UNSIGNED byte differences, not shortest wrapped
 * distance and not signed-byte subtraction. The final ADD HL,BC wraps at
 * 16 bits; the largest possible mathematical sum is 130050.
 */
uint16_t arcade_distance_squared(arcade_coord_t a, arcade_coord_t b)
{
    uint8_t row = a.row >= b.row ? (uint8_t)(a.row - b.row)
                               : (uint8_t)(b.row - a.row);
    uint8_t column = a.column >= b.column
        ? (uint8_t)(a.column - b.column) : (uint8_t)(b.column - a.column);
    return (uint16_t)(arcade_square(row) + arcade_square(column));
}

static uint8_t arcade_pixel_color(arcade_coord_t pixel)
{
    return ARCADE_COLOR_READ((uint16_t)(arcade_tile_address(arcade_pixel_to_tile(pixel)) + 0x400u));
}

static uint8_t arcade_lookahead_color(arcade_coord_t tile)
{
    return ARCADE_COLOR_READ((uint16_t)(arcade_tile_address(tile) + 0x400u));
}

/* -------------------------------------------------------------------------
 * Task queue, clock and timed-task storage.
 * ------------------------------------------------------------------------- */

/* $2379..$2386: pointer initialization and the 64-byte $FF fill. No count or
 * full flag exists in the original ring. Valid indices always remain 0..31.
 */
void arcade_queue_init(void)
{
    uint8_t i;
    for (i = 0u; i < 32u; ++i) {
        /*@ prove(i < 32u); @*/
        arcade_game.queue.slots[i].command = 0xffu;
        arcade_game.queue.slots[i].parameter = 0xffu;
    }
    arcade_game.queue.write_index = 0u;
    arcade_game.queue.read_index = 0u;
}

/* $0042..$0050 (RST $28 supplies command B and parameter C).
 * An unread entry is overwritten if the producer catches the consumer.
 */
void arcade_queue_push(uint8_t command, uint8_t parameter)
{
    uint8_t index = arcade_game.queue.write_index;
#ifdef ARCADE_DEBUG_CONTRACTS
    /* queue_init and the masked update below keep this slot in the ring. */
    /*@ assert(index < 32u); @*/
#endif
    arcade_game.queue.slots[index].command = command;
    arcade_game.queue.slots[index].parameter = parameter;
    arcade_game.queue.write_index = (uint8_t)((index + 1u) & 31u);
}

/* $238D..$23A7 up to the dispatch boundary. The original spins when the
 * command's sign bit is set; this nonblocking boundary returns zero instead.
 * It does not compare read/write indices. Both bytes are cleared BEFORE the
 * caller receives an event, matching the ordering before RST $20 dispatch.
 * Commands 0..31 have verified entries in the queued command table; the
 * ring itself accepts all nonnegative byte values without validating them.
 */
uint8_t arcade_queue_pop(void)
{
    uint8_t index = arcade_game.queue.read_index;
#ifdef ARCADE_DEBUG_CONTRACTS
    /* Check before the first read, including an empty queue. */
    /*@ assert(index < 32u); @*/
#endif
    uint8_t command = arcade_game.queue.slots[index].command;
    if ((command & 0x80u) != 0u) return 0u;
    arcade_game.queue.slots[index].command = 0xffu;
    arcade_game.event.kind = ARCADE_QUEUED_TASK;
    arcade_game.event.command = command;
    arcade_game.event.parameter = arcade_game.queue.slots[index].parameter;
    arcade_game.queue.slots[index].parameter = 0xffu;
    arcade_game.queue.read_index = (uint8_t)((index + 1u) & 31u);
    return 1u;
}

/* $01DC..$0218 and the eight threshold bytes at $0219..$0220.
 * Starting from zero, the first packed counter advances once per call and
 * rolls after 60 calls. The others roll at 60, 60 and 100 respectively.
 * The low nibble of the first counter has radix 6, unlike the remaining
 * decimal low nibbles. Compare exact threshold bytes; malformed input digits
 * must retain the original wrapping behavior rather than be normalized.
 */
void arcade_clock_tick(void)
{
    uint8_t i;
    uint8_t cadence = 1u;
    arcade_game.clock.forward = (uint8_t)(arcade_game.clock.forward + 1u);
    arcade_game.clock.backward = (uint8_t)(arcade_game.clock.backward - 1u);
    for (i = 0u; i < 4u; ++i) {
        uint8_t low_limit = i == 0u ? 6u : 10u;
        uint8_t high_limit = (i == 0u || i == 3u) ? 0xa0u : 0x60u;
        uint8_t digit = (uint8_t)(arcade_game.clock.digits[i] + 1u);
        arcade_game.clock.digits[i] = digit;
        if ((digit & 15u) != low_limit) break;
        ++cadence;
        digit = (uint8_t)((digit + 0x10u) & 0xf0u);
        arcade_game.clock.digits[i] = digit;
        if (digit != high_limit) break;
        ++cadence;
        arcade_game.clock.digits[i] = 0u;
    }
    arcade_game.clock.cadence = cadence;
    arcade_game.clock.random5 = (uint8_t)(arcade_game.clock.random5 * 5u + 1u);
    arcade_game.clock.random13 = (uint8_t)(arcade_game.clock.random13 * 13u + 1u);
}

/* $0030..$0037 and $0051..$0064: fill the FIRST slot with zero countdown.
 * The original failure returns to its inline three-byte data without skipping
 * them. Its effects depend on that caller's bytes; this API reports failure
 * and leaves the table unchanged. Each translated caller handles that result.
 * It deliberately accepts a zero countdown (which leaves the slot free).
 */
uint8_t arcade_timed_add(uint8_t countdown, uint8_t command, uint8_t parameter)
{
    uint8_t i;
    for (i = 0u; i < 16u; ++i) {
        if (arcade_game.timers[i].countdown == 0u) {
            arcade_game.timers[i].countdown = countdown;
            arcade_game.timers[i].command = command;
            arcade_game.timers[i].parameter = parameter;
            return 1u;
        }
    }
    return 0u;
}

/* Start of $0221: the cadence is loaded once and survives each callback via
 * PUSH/POP BC. Calling clock_tick during a callback must not change this pass.
 */
void arcade_timed_begin(void)
{
    arcade_game.scan.next_slot = 0u;
    arcade_game.scan.cadence = arcade_game.clock.cadence;
}

/* $022A..$0262, paused at each synchronous callback boundary. Process the
 * returned event BEFORE calling this again: a callback can insert into or
 * modify later slots, and the original will observe those changes this pass.
 * A freed earlier slot is not revisited. On return zero the scan is complete.
 *
 * Countdown arithmetic acts on the FULL byte. A nonzero value with low six
 * bits zero borrows into its cadence bits when decremented; preserving that
 * detail is necessary even though normal producers use positive low counts.
 */
uint8_t arcade_timed_next(void)
{
    uint8_t index = arcade_game.scan.next_slot;
    if (index >= 16u) return 0u;
    /*@ prove(index < 16u); @*/
    /* Walk the three-byte records as the original HL scan does. Publish the
     * next slot before returning to the dispatcher, which may change the queue. */
    arcade_timed_task_t *slot = &arcade_game.timers[index];
    do {
        if (slot->countdown != 0u && (slot->countdown >> 6) < arcade_game.scan.cadence) {
            uint8_t countdown = (uint8_t)(slot->countdown - 1u);
            if ((countdown & 63u) == 0u) {
                slot->countdown = 0u;
                arcade_game.event.kind = ARCADE_TIMED_TASK;
                arcade_game.event.command = slot->command;
                arcade_game.event.parameter = slot->parameter;
                arcade_game.scan.next_slot = (uint8_t)(index + 1u);
                return 1u;
            }
            slot->countdown = countdown;
        }
        ++slot;
        ++index;
    } while (index != 16u);
    arcade_game.scan.next_slot = 16u;
    return 0u;
}

/* -------------------------------------------------------------------------
 * Maze, pellets and screen operations.
 * ------------------------------------------------------------------------- */

/* Native video-memory operations from queued commands 0, 1 and 6.
 * Screen-clear command 0 has exactly two original entries: parameter 0/1.
 * Device access stays at the adapter boundary; these are real tile/color
 * windows, not a CPU address space. */
void arcade_screen_clear(uint8_t parameter)
{
#ifdef ARCADE_TILE_FILL
    ARCADE_TILE_FILL(parameter == 0u ? 0u : 64u, parameter == 0u ? 1024u : 896u, 0x40u);
#else
    uint16_t address = parameter == 0u ? 0x4000u : 0x4040u;
    uint16_t end = parameter == 0u ? 0x4400u : 0x43c0u;
    while (address != end) ARCADE_VIDEO_WRITE(address++, 0x40u);
#endif
}

void arcade_colors_clear(void)
{
#ifdef ARCADE_COLOR_FILL
    ARCADE_COLOR_FILL(0u, 1024u, 0u);
#else
    uint16_t address;
    for (address = 0x4400u; address != 0x4800u; ++address)
        ARCADE_COLOR_WRITE(address, 0u);
#endif
}

/* $24D7..$253C. $1A marks the no-up ghost intersections and $1B marks
 * tunnel speed regions. They are game inputs as well as palette numbers. */
void arcade_maze_colors(uint8_t parameter)
{
    uint16_t address;
    uint8_t color = parameter == 2u ? 0x1fu : 0x10u;
#ifdef ARCADE_COLOR_FILL
    ARCADE_COLOR_FILL(64u, 896u, color);
    ARCADE_COLOR_FILL(960u, 64u, 0x0fu);
#else
    for (address = 0x4440u; address != 0x47c0u; ++address)
        ARCADE_COLOR_WRITE(address, color);
    for (address = 0x47c0u; address != 0x4800u; ++address)
        ARCADE_COLOR_WRITE(address, 0x0fu);
#endif
    if (parameter != 1u) return;
    for (address = 0x45a0u; address != 0x4660u; address += 32u) {
        ARCADE_COLOR_WRITE((uint16_t)(address + 12u), 0x1au);
        ARCADE_COLOR_WRITE((uint16_t)(address + 24u), 0x1au);
    }
    for (address = 0x4440u; address != 0x44e0u; address += 32u) {
        ARCADE_COLOR_WRITE((uint16_t)(address + 14u), 0x1bu);
        ARCADE_COLOR_WRITE((uint16_t)(address + 15u), 0x1bu);
        ARCADE_COLOR_WRITE((uint16_t)(address + 16u), 0x1bu);
    }
    for (address = 0x4720u; address != 0x47c0u; address += 32u) {
        ARCADE_COLOR_WRITE((uint16_t)(address + 14u), 0x1bu);
        ARCADE_COLOR_WRITE((uint16_t)(address + 15u), 0x1bu);
        ARCADE_COLOR_WRITE((uint16_t)(address + 16u), 0x1bu);
    }
    ARCADE_COLOR_WRITE(0x45edu, 0x18u);
    ARCADE_COLOR_WRITE(0x460du, 0x18u);
}

/* Queued command 2, $2419..$2447. Positive stream bytes skip cells before
 * the next tile; negative bytes advance one cell. The second write reflects
 * that cell across the original video-memory axis and toggles tile bit zero.
 * The zero terminator is part of the verified 381-byte data stream. */
void arcade_maze_draw(void)
{
    uint16_t address = 0x4000u;
    uint16_t index = 0u;
    for (;;) {
        uint8_t tile = arcade_maze_stream[index++];
        uint16_t reflected;
        if (tile == 0u) return;
        if (tile < 0x80u) {
            address = (uint16_t)(address + tile);
            tile = arcade_maze_stream[index++];
        } else address = (uint16_t)(address + 1u);
        ARCADE_VIDEO_WRITE(address, tile);
        reflected = (uint16_t)(0x83e0u + ((address & 31u) << 1) - address);
        ARCADE_VIDEO_WRITE(reflected, (uint8_t)(tile ^ 1u));
    }
}

/* Queued command 3, $2448..$2486. Only set bits write dots: zero bits leave
 * existing tile memory unchanged. Each saved byte is consumed bit7 first.
 * The four energizers are raw display bytes and are always copied. */
void arcade_pellets_draw(void)
{
    uint16_t address = 0x4000u;
    uint8_t group, bit, offset = 0u;
    for (group = 0u; group < 30u; ++group) {
        uint8_t bits = arcade_game.pellet_bits[group];
        for (bit = 0u; bit < 8u; ++bit) {
            address = (uint16_t)(address + arcade_pellet_deltas[offset++]);
            if ((bits & 0x80u) != 0u) ARCADE_VIDEO_WRITE(address, 0x10u);
            bits = (uint8_t)(bits << 1);
        }
    }
    ARCADE_VIDEO_WRITE(0x4064u, arcade_game.energizer_tiles[0]);
    ARCADE_VIDEO_WRITE(0x4078u, arcade_game.energizer_tiles[1]);
    ARCADE_VIDEO_WRITE(0x4384u, arcade_game.energizer_tiles[2]);
    ARCADE_VIDEO_WRITE(0x4398u, arcade_game.energizer_tiles[3]);
}

/* Queued command $15, $2487..$24C8. Exact tile $10 means present. Eight
 * shifts overwrite each old packed byte, preserving the original read order
 * and intermediate canonical state. Energizer tiles retain all eight bits. */
void arcade_pellets_save(void)
{
    uint16_t address = 0x4000u;
    uint8_t group, bit, offset = 0u;
    for (group = 0u; group < 30u; ++group) {
        for (bit = 0u; bit < 8u; ++bit) {
            uint8_t present;
            address = (uint16_t)(address + arcade_pellet_deltas[offset++]);
            present = (uint8_t)(ARCADE_VIDEO_READ(address) == 0x10u);
            arcade_game.pellet_bits[group] =
                (uint8_t)((arcade_game.pellet_bits[group] << 1) | present);
        }
    }
    arcade_game.energizer_tiles[0] = ARCADE_VIDEO_READ(0x4064u);
    arcade_game.energizer_tiles[1] = ARCADE_VIDEO_READ(0x4078u);
    arcade_game.energizer_tiles[2] = ARCADE_VIDEO_READ(0x4384u);
    arcade_game.energizer_tiles[3] = ARCADE_VIDEO_READ(0x4398u);
}

/* Queued command $12, $24C9..$24D6. This initializes saved state only. */
void arcade_pellets_init(void)
{
    uint8_t i;
    for (i = 0u; i < 30u; ++i) arcade_game.pellet_bits[i] = 0xffu;
    for (i = 0u; i < 4u; ++i) arcade_game.energizer_tiles[i] = 0x14u;
}

/* Queued $13, $2A35..$2A59: remove drawn pellet and energizer glyphs before
 * restoring the active player's packed pellet state. $12 is also erased by
 * the original, even though ordinary pellet producers use $10/$14. */
void arcade_pellets_erase(void)
{
    uint16_t address;
    for (address = 0x4040u; address != 0x43c0u; ++address) {
        uint8_t tile = ARCADE_VIDEO_READ(address);
        if (tile == 0x10u || tile == 0x12u || tile == 0x14u)
            ARCADE_VIDEO_WRITE(address, 0x40u);
    }
}

/* -------------------------------------------------------------------------
 * Scores, lives and text.
 * ------------------------------------------------------------------------- */

/* $2ABE..$2ADF. Suppress at most four leading zero nibbles; the last two
 * digits are always written. Nondecimal nibbles are emitted unchanged.
 */
static void arcade_append_score(const uint8_t score[3], uint16_t address)
{
    uint8_t remaining = 3u;
    uint8_t blanks = 4u;
    while (remaining != 0u) {
        uint8_t half;
        uint8_t packed;
        --remaining;
        packed = score[remaining];
        for (half = 0u; half < 2u; ++half) {
            uint8_t digit = half == 0u ? (uint8_t)(packed >> 4)
                                      : (uint8_t)(packed & 15u);
            if (digit != 0u) blanks = 0u;
            else if (blanks != 0u) {
                digit = 0x40u;
                --blanks;
            }
            ARCADE_VIDEO_WRITE(address, digit);
            address = (uint16_t)(address - 1u);
        }
    }
}

/* $2B4A..$2B69 and $2B7E..$2BA0. Counts zero or greater than five blank all
 * five slots. Emit each 2x2 tile group in its original memory-write order.
 */
static void arcade_append_lives(uint8_t count)
{
    uint8_t slot;
    uint16_t address = 0x401au;
    if (count >= 6u) count = 0u;
    for (slot = 0u; slot < 5u; ++slot) {
        uint8_t occupied = (uint8_t)(slot < count);
        ARCADE_VIDEO_WRITE(address, occupied != 0u ? 0x20u : 0x40u);
        ARCADE_VIDEO_WRITE((uint16_t)(address + 1u), occupied != 0u ? 0x21u : 0x40u);
        ARCADE_VIDEO_WRITE((uint16_t)(address + 32u), occupied != 0u ? 0x22u : 0x40u);
        ARCADE_VIDEO_WRITE((uint16_t)(address + 33u), occupied != 0u ? 0x23u : 0x40u);
        address = (uint16_t)(address - 2u);
    }
}

/* Draw one canonical score range: player zero, player one, or high score.
 * Output addresses remain platform tile addresses; there is no write buffer. */
void arcade_draw_score(uint8_t source, uint16_t address)
{
    /* The shared original helper consumes a variable three-byte range. */
    if (source == 0u) arcade_append_score(arcade_game.scores[0].digits, address);
    else if (source == 1u) arcade_append_score(arcade_game.scores[1].digits, address);
    else arcade_append_score(arcade_game.high_score, address);
}

void arcade_draw_lives(uint8_t count)
{
    arcade_append_lives(count);
}

/* $0018..$001F: doubling B first wraps to a byte. Therefore index128 aliases
 * index0. Addresses outside the fourteen-word table require real adapter data.
 */
uint16_t arcade_score_lookup_address(uint8_t index)
{
    uint8_t offset = (uint8_t)(index << 1);
    return (uint16_t)(0x2b17u + offset);
}

/* Continuation at $2A64 after the original word lookup. The caller supplies
 * the exact sampled word. Do not repeat the earlier game-mode test here:
 * it was already performed before the synchronous lookup dependency.
 */
void arcade_score_award(uint16_t award)
{
    uint8_t player = (uint8_t)(arcade_game.current_player != 0u);
    uint8_t *score = arcade_game.scores[player].digits;
    uint32_t packed_score;
    uint8_t i;
    uint8_t threshold_digit;
    packed_score = (uint32_t)score[0] | ((uint32_t)score[1] << 8) |
                   ((uint32_t)score[2] << 16);
    packed_score = eb_bcd_add24(packed_score, (uint32_t)award);
    score[0] = (uint8_t)packed_score;
    score[1] = (uint8_t)(packed_score >> 8);
    score[2] = (uint8_t)(packed_score >> 16);

    /* High byte of the WRAPPED word (high:middle)<<4, not a decimal test. */
    threshold_digit = (uint8_t)((score[2] << 4) | (score[1] >> 4));
    if ((uint8_t)(arcade_game.bonus_threshold - 1u) < threshold_digit &&
        (arcade_game.scores[player].extra_life & 1u) == 0u) {
        arcade_game.scores[player].extra_life |= 1u;
        arcade_game.sound_extra_life |= 1u;
        arcade_game.lives = (uint8_t)(arcade_game.lives + 1u);
        arcade_game.displayed_lives = (uint8_t)(arcade_game.displayed_lives + 1u);
        arcade_append_lives(arcade_game.displayed_lives);
    }
    arcade_append_score(score, player == 0u ? 0x43fcu : 0x43e9u);

    /* $2A8C..$2AAA compares raw high/middle/low bytes lexicographically. */
    i = 3u;
    while (i != 0u) {
        --i;
        if (score[i] < arcade_game.high_score[i]) return;
        if (score[i] > arcade_game.high_score[i]) {
            uint8_t byte;
            for (byte = 0u; byte < 3u; ++byte) arcade_game.high_score[byte] = score[byte];
            arcade_append_score(arcade_game.high_score, 0x43f2u);
            return;
        }
    }
}

/* $2A5A entry, with an explicit dependency boundary for out-of-table data.
 * On NEEDS_AWARD, state is unchanged and no tile is written. Obtain the two bytes
 * at arcade_score_lookup_address(index), then call arcade_score_award before
 * proceeding. Unknown data is neither guessed nor executed as CPU code.
 */
uint8_t arcade_score(uint8_t index)
{
    uint8_t entry;
    if (arcade_game.game_mode == 1u) return ARCADE_SCORE_DONE;
    entry = (uint8_t)(index & 0x7fu);
    if (entry >= 14u) return ARCADE_SCORE_NEEDS_AWARD;
    arcade_score_award(arcade_score_awards[entry]);
    return ARCADE_SCORE_DONE;
}

/* $2B6A..$2B7D and its two-row color fill. */
void arcade_lives_display(void)
{
    uint16_t address;
    if (arcade_game.game_mode == 1u) return;
    for (address = 0x4412u; address != 0x441cu; ++address)
        ARCADE_COLOR_WRITE(address, 9u);
    for (address = 0x4432u; address != 0x443cu; ++address)
        ARCADE_COLOR_WRITE(address, 9u);
    arcade_draw_lives(arcade_game.displayed_lives);
}

/* The original $2C5E text records are stored as text/palette data below.
 * Bit7 in the command erases the glyphs and selects the record's second
 * palette segment. High bit in a palette byte means repeat that color. */
void arcade_message(uint8_t command)
{
    uint8_t index = (uint8_t)(command & 0x7fu);
    uint16_t cursor, tile, color, step;
    uint8_t count = 0u, value, repeated;
    if (index >= ARCADE_MESSAGE_COUNT) return;
    /*@ prove(index < ARCADE_MESSAGE_COUNT); @*/
    cursor = arcade_message_offsets[index];
    if (cursor == 0xffffu) return;
    tile = (uint16_t)(arcade_message_data[cursor] |
             ((uint16_t)arcade_message_data[cursor + 1u] << 8));
    cursor += 2u;
    step = (tile & 0x8000u) != 0u ? 0xffffu : 0xffe0u;
    tile = (uint16_t)(0x4000u + (tile & 0x7fffu));
    color = (uint16_t)(tile + 0x400u);
    while ((value = arcade_message_data[cursor++]) != 0x2fu) {
        ARCADE_VIDEO_WRITE(tile, (command & 0x80u) != 0u ? 0x40u : value);
        tile = (uint16_t)(tile + step);
        ++count;
    }
    if ((command & 0x80u) != 0u)
        while (arcade_message_data[cursor++] != 0x2fu) { }
    value = arcade_message_data[cursor];
    repeated = (uint8_t)(value & 0x80u);
    while (count != 0u) {
        ARCADE_COLOR_WRITE(color, value);
        color = (uint16_t)(color + step);
        --count;
        if (repeated == 0u && count != 0u) value = arcade_message_data[++cursor];
    }
}

/* $2BEA..$2C43, ordinary levels 0..254. The original level-255 overflow
 * draws 256 fruit entries using unrelated bytes: the split-screen level
 * needs a separately verified data dependency, not an out-of-bounds C read. */
void arcade_fruit_row(void)
{
    uint8_t count, first, slot;
    uint16_t address = 0x4004u;
    if (arcade_game.game_mode == 1u) return;
    if (arcade_game.level == 255u) {
        arcade_game.runtime_fault = 1u;
        return;
    }
    count = (uint8_t)(arcade_game.level + 1u);
    first = 0u;
    if (count >= 8u) {
        if (count >= 19u) count = 19u;
        /*@ prove(count <= 19u); @*/
        first = (uint8_t)(count - 7u);
        count = 7u;
    }
    for (slot = 0u; slot < 7u; ++slot) {
        /*@ prove(slot < 7u); @*/
        uint8_t image = slot < count ? arcade_fruit_icons[(uint8_t)((first + slot) * 2u)] : 0x40u;
        uint8_t color = slot < count ? arcade_fruit_icons[(uint8_t)((first + slot) * 2u + 1u)] : 0u;
        ARCADE_VIDEO_WRITE(address, image);
        ARCADE_VIDEO_WRITE((uint16_t)(address + 1u), slot < count ? (uint8_t)(image + 1u) : image);
        ARCADE_VIDEO_WRITE((uint16_t)(address + 32u), slot < count ? (uint8_t)(image + 2u) : image);
        ARCADE_VIDEO_WRITE((uint16_t)(address + 33u), slot < count ? (uint8_t)(image + 3u) : image);
        ARCADE_COLOR_WRITE((uint16_t)(address + 0x400u), color);
        ARCADE_COLOR_WRITE((uint16_t)(address + 0x401u), color);
        ARCADE_COLOR_WRITE((uint16_t)(address + 0x420u), color);
        ARCADE_COLOR_WRITE((uint16_t)(address + 0x421u), color);
        address += 2u;
    }
}

/* $2BA1: the CREDIT record supplies a blank tens column when below ten. */
void arcade_credits_display(void)
{
    if (arcade_game.credits == 0xffu) { arcade_message(2u); return; }
    arcade_message(1u);
    if ((arcade_game.credits & 0xf0u) != 0u)
        ARCADE_VIDEO_WRITE(0x4034u, (uint8_t)(0x30u + (arcade_game.credits >> 4)));
    ARCADE_VIDEO_WRITE(0x4033u, (uint8_t)(0x30u + (arcade_game.credits & 15u)));
}

/* $2AE0 and $26B2, fixed scoreboard/bonus entries. High score survives the
 * player-score reset, exactly as it does between paid games. */
void arcade_scores_init(void)
{
    uint8_t i;
    arcade_message(0u);
    for (i = 0u; i < 3u; ++i) {
        arcade_game.scores[0].digits[i] = 0u;
        arcade_game.scores[1].digits[i] = 0u;
    }
    arcade_game.scores[0].extra_life = arcade_game.scores[1].extra_life = 0u;
    arcade_draw_score(0u, 0x43fcu);
    if (arcade_game.two_players != 0u) arcade_draw_score(1u, 0x43e9u);
    else for (i = 0u; i < 6u; ++i) ARCADE_VIDEO_WRITE((uint16_t)(0x43e9u - i), 0x40u);
}

void arcade_bonus_display(void)
{
    ARCADE_VIDEO_WRITE(0x4136u, (uint8_t)(0x30u + (arcade_game.bonus_threshold & 15u)));
    if ((arcade_game.bonus_threshold & 0xf0u) != 0u)
        ARCADE_VIDEO_WRITE(0x4156u, (uint8_t)(0x30u + (arcade_game.bonus_threshold >> 4)));
}

/* -------------------------------------------------------------------------
 * Steering and frightened direction selection.
 * ------------------------------------------------------------------------- */

/* $2966..$29E9. The shared chooser reads each nonreverse neighbor through
 * the platform tile-memory boundary, in right/down/left/up order. The original
 * $2998 performs these reads here, after each fixed ghost entry selects its
 * target; callers do not stage a second copy of the surrounding tile bytes.
 * A tile is blocked exactly when both of its high bits are set.
 *
 * The caller supplies current_direction in 0..3. If all nonreverse choices
 * are blocked, the original returns that initial direction and distance
 * $FFFF; this function deliberately preserves that otherwise unusual case.
 */
arcade_steering_t arcade_choose_direction(arcade_coord_t position,
                                        arcade_coord_t target,
                                        uint8_t current_direction)
{
    arcade_steering_t result;
    uint8_t direction;
    uint8_t reverse = (uint8_t)(current_direction ^ 2u);
    result.target = target;
    result.direction = current_direction;
    result.distance_squared = 0xffffu;

    for (direction = 0u; direction < 4u; ++direction) {
        arcade_coord_t candidate;
        uint16_t distance;
        if (direction == reverse) continue;
        candidate = arcade_add_coord(position, arcade_steps[direction]);
        if ((ARCADE_VIDEO_READ(arcade_tile_address(candidate)) & 0xc0u) == 0xc0u)
            continue;
        distance = arcade_distance_squared(candidate, target);
        /* JP C at $29B9 skips only when old_distance < new_distance.
         * Equality updates the result; using '<' here changes tie behavior.
         */
        if (distance <= result.distance_squared) {
            result.distance_squared = distance;
            result.direction = direction;
        }
    }
    result.step = arcade_steps[result.direction];
    return result;
}

/* $2730: the original Blinky target entry, including pending-state
 * writes. The shared chooser retains packed-word projection and byte ties. */
void arcade_target_blinky(void)
{
    arcade_coord_t target;
    arcade_steering_t choice;
    if ((arcade_game.scatter_phase & 1u) != 0u || arcade_game.game_state != 3u || arcade_game.elroy1 != 0u)
        target = arcade_game.player_pixel_tile;
    else { target.row = 0x1du; target.column = 0x22u; }
    choice = arcade_choose_direction(arcade_game.ghost_tile[ARCADE_BLINKY], target,
                                      arcade_game.ghost_next_direction[ARCADE_BLINKY]);
    arcade_game.steering_target = choice.target;
    arcade_game.steering_distance = choice.distance_squared;
    arcade_game.steering_direction = choice.direction;
    arcade_game.ghost_next_step[ARCADE_BLINKY] = choice.step;
    arcade_game.ghost_next_direction[ARCADE_BLINKY] = choice.direction;
}

/* $276C: the original Pinky target entry, including pending-state
 * writes. The shared chooser retains packed-word projection and byte ties. */
void arcade_target_pinky(void)
{
    arcade_coord_t target;
    arcade_steering_t choice;
    if ((arcade_game.scatter_phase & 1u) == 0u && arcade_game.game_state == 3u) {
        target.row = 0x1du;
        target.column = 0x39u;
    } else {
        uint16_t ahead = (uint16_t)(arcade_pack(arcade_game.player_step) << 2);
        target = arcade_unpack((uint16_t)(ahead + arcade_pack(arcade_game.player_pixel_tile)));
    }
    choice = arcade_choose_direction(arcade_game.ghost_tile[ARCADE_PINKY], target,
                                      arcade_game.ghost_next_direction[ARCADE_PINKY]);
    arcade_game.steering_target = choice.target;
    arcade_game.steering_distance = choice.distance_squared;
    arcade_game.steering_direction = choice.direction;
    arcade_game.ghost_next_step[ARCADE_PINKY] = choice.step;
    arcade_game.ghost_next_direction[ARCADE_PINKY] = choice.direction;
}

/* $27A9: the original Inky target entry, including pending-state
 * writes. The shared chooser retains packed-word projection and byte ties. */
void arcade_target_inky(void)
{
    arcade_coord_t target;
    arcade_steering_t choice;
    if ((arcade_game.scatter_phase & 1u) == 0u && arcade_game.game_state == 3u) {
        target.row = 0x40u;
        target.column = 0x20u;
    } else {
        uint16_t ahead = (uint16_t)(arcade_pack(arcade_game.player_step) << 1);
        target = arcade_unpack((uint16_t)(ahead + arcade_pack(arcade_game.player_pixel_tile)));
        target.row = (uint8_t)(target.row + target.row - arcade_game.ghost_tile[ARCADE_BLINKY].row);
        target.column = (uint8_t)(target.column + target.column - arcade_game.ghost_tile[ARCADE_BLINKY].column);
    }
    choice = arcade_choose_direction(arcade_game.ghost_tile[ARCADE_INKY], target,
                                      arcade_game.ghost_next_direction[ARCADE_INKY]);
    arcade_game.steering_target = choice.target;
    arcade_game.steering_distance = choice.distance_squared;
    arcade_game.steering_direction = choice.direction;
    arcade_game.ghost_next_step[ARCADE_INKY] = choice.step;
    arcade_game.ghost_next_direction[ARCADE_INKY] = choice.direction;
}

/* $27F1: the original Clyde target entry, including pending-state
 * writes. The shared chooser retains packed-word projection and byte ties. */
void arcade_target_clyde(void)
{
    arcade_coord_t target;
    arcade_steering_t choice;
    if (((arcade_game.scatter_phase & 1u) != 0u || arcade_game.game_state != 3u) &&
        arcade_distance_squared(arcade_game.player_pixel_tile, arcade_game.ghost_tile[ARCADE_CLYDE]) >= 64u)
        target = arcade_game.player_pixel_tile;
    else { target.row = 0x40u; target.column = 0x3bu; }
    choice = arcade_choose_direction(arcade_game.ghost_tile[ARCADE_CLYDE], target,
                                      arcade_game.ghost_next_direction[ARCADE_CLYDE]);
    arcade_game.steering_target = choice.target;
    arcade_game.steering_distance = choice.distance_squared;
    arcade_game.steering_direction = choice.direction;
    arcade_game.ghost_next_step[ARCADE_CLYDE] = choice.step;
    arcade_game.ghost_next_direction[ARCADE_CLYDE] = choice.direction;
}

/* $2A23..$2A34 followed by $2929 AND 3. The word recurrence wraps before
 * the 13-bit mask; computing in a wider host int gives the same low bits. */
static uint8_t arcade_frightened_random_direction(void)
{
    uint16_t index = (uint16_t)((arcade_game.frightened_random * 5u + 1u) & 0x1fffu);
    uint8_t shift = (uint8_t)((index & 3u) << 1);
    /* Four packed directions per table byte; preserve the word recurrence. */
    /*@ prove(index < 8192u && shift <= 6u); @*/
    arcade_game.frightened_random = index;
#ifndef ARCADE_FULL_DIRECTIONS
    return (uint8_t)((arcade_frightened_directions[(uint8_t)(index >> 2)] >> shift) & 3u);
#else
    return (uint8_t)((arcade_frightened_directions[index >> 2] >> shift) & 3u);
#endif
}

/* $291E..$2965. The original repeats the four steps at $3307 so advancing
 * IX can cross the end of the first copy. With at least one open nonreverse
 * neighbor the result and all video reads are precisely this cyclic scan.
 * The caller supplies an original playable maze position and direction0..3;
 * an all-blocked/dead-end synthetic state is outside that original contract.
 * Only nonreverse candidates are read; a wall has both high tile bits set. */
static arcade_coord_t arcade_choose_frightened(arcade_coord_t position,
                                               uint8_t current_direction)
{
    uint8_t reverse = (uint8_t)(current_direction ^ 2u);
    uint8_t direction = arcade_frightened_random_direction();
    arcade_game.steering_direction = direction;
    for (;;) {
        if (direction != reverse) {
            arcade_coord_t tile = arcade_add_coord(position, arcade_steps[direction]);
            uint8_t value = ARCADE_VIDEO_READ(arcade_tile_address(tile));
            if ((value & 0xc0u) != 0xc0u)
                return arcade_steps[direction];
        }
        direction = (uint8_t)((direction + 1u) & 3u);
        arcade_game.steering_direction = direction;
    }
}

/* Nonzero $4DAC..$4DAF takes the original $2966 home-target path even when
 * reached through a frightened queue command. The shared chooser performs
 * the same ordered tile reads as ordinary target selection. */
static arcade_coord_t arcade_frightened_home(arcade_coord_t position,
                                            uint8_t current_direction)
{
    arcade_coord_t target = { 0x2cu, 0x2eu };
    arcade_steering_t choice = arcade_choose_direction(position, target, current_direction);
    arcade_game.steering_target = choice.target;
    arcade_game.steering_distance = choice.distance_squared;
    arcade_game.steering_direction = choice.direction;
    return choice.step;
}

/* $283B..$2864: fixed Blinky state, never a runtime actor ID or pointer. */
void arcade_frightened_blinky(void)
{
    if (arcade_game.ghost_inactive[ARCADE_BLINKY] != 0u)
        arcade_game.ghost_next_step[ARCADE_BLINKY] = arcade_frightened_home(
            arcade_game.ghost_tile[ARCADE_BLINKY], arcade_game.ghost_next_direction[ARCADE_BLINKY]);
    else
        arcade_game.ghost_next_step[ARCADE_BLINKY] = arcade_choose_frightened(
            arcade_game.ghost_tile[ARCADE_BLINKY], arcade_game.ghost_next_direction[ARCADE_BLINKY]);
    arcade_game.ghost_next_direction[ARCADE_BLINKY] = arcade_game.steering_direction;
}

/* $2865..$288E: fixed Pinky state. */
void arcade_frightened_pinky(void)
{
    if (arcade_game.ghost_inactive[ARCADE_PINKY] != 0u)
        arcade_game.ghost_next_step[ARCADE_PINKY] = arcade_frightened_home(
            arcade_game.ghost_tile[ARCADE_PINKY], arcade_game.ghost_next_direction[ARCADE_PINKY]);
    else
        arcade_game.ghost_next_step[ARCADE_PINKY] = arcade_choose_frightened(
            arcade_game.ghost_tile[ARCADE_PINKY], arcade_game.ghost_next_direction[ARCADE_PINKY]);
    arcade_game.ghost_next_direction[ARCADE_PINKY] = arcade_game.steering_direction;
}

/* $288F..$28B8: fixed Inky state. */
void arcade_frightened_inky(void)
{
    if (arcade_game.ghost_inactive[ARCADE_INKY] != 0u)
        arcade_game.ghost_next_step[ARCADE_INKY] = arcade_frightened_home(
            arcade_game.ghost_tile[ARCADE_INKY], arcade_game.ghost_next_direction[ARCADE_INKY]);
    else
        arcade_game.ghost_next_step[ARCADE_INKY] = arcade_choose_frightened(
            arcade_game.ghost_tile[ARCADE_INKY], arcade_game.ghost_next_direction[ARCADE_INKY]);
    arcade_game.ghost_next_direction[ARCADE_INKY] = arcade_game.steering_direction;
}

/* $28B9..$28E2: fixed Clyde state. */
void arcade_frightened_clyde(void)
{
    if (arcade_game.ghost_inactive[ARCADE_CLYDE] != 0u)
        arcade_game.ghost_next_step[ARCADE_CLYDE] = arcade_frightened_home(
            arcade_game.ghost_tile[ARCADE_CLYDE], arcade_game.ghost_next_direction[ARCADE_CLYDE]);
    else
        arcade_game.ghost_next_step[ARCADE_CLYDE] = arcade_choose_frightened(
            arcade_game.ghost_tile[ARCADE_CLYDE], arcade_game.ghost_next_direction[ARCADE_CLYDE]);
    arcade_game.ghost_next_direction[ARCADE_CLYDE] = arcade_game.steering_direction;
}

/* $28E3..$291D, queued task $17: the automatic player chases Pinky while
 * Blinky is frightened, otherwise heads away from Pinky. Sample precisely
 * the three nonreverse candidate tiles, in the original direction order. */
void arcade_target_player_auto(void)
{
    arcade_coord_t target;
    arcade_steering_t choice;
    if (arcade_game.ghost_frightened[ARCADE_BLINKY] != 0u) {
        target = arcade_game.ghost_tile[ARCADE_PINKY];
    } else {
        target.row = (uint8_t)(arcade_game.player_pixel_tile.row * 2u -
                               arcade_game.ghost_tile[ARCADE_PINKY].row);
        target.column = (uint8_t)(arcade_game.player_pixel_tile.column * 2u -
                                  arcade_game.ghost_tile[ARCADE_PINKY].column);
    }
    choice = arcade_choose_direction(arcade_game.player_tile, target,
                                     arcade_game.player_next_direction);
    arcade_game.steering_target = choice.target;
    arcade_game.steering_distance = choice.distance_squared;
    arcade_game.steering_direction = choice.direction;
    arcade_game.player_next_step = choice.step;
    arcade_game.player_next_direction = choice.direction;
}

/* Original queued dispatch selects four fixed entries. No ghost-ID parameter
 * is introduced into those entries. Timed commands remain a separate namespace. */
uint8_t arcade_dispatch_ghost(void)
{
    if (arcade_game.event.kind != ARCADE_QUEUED_TASK) return 0u;
    switch (arcade_game.event.command) {
    case 8u:
        arcade_target_blinky();
        return 1u;
    case 9u:
        arcade_target_pinky();
        return 1u;
    case 10u:
        arcade_target_inky();
        return 1u;
    case 11u:
        arcade_target_clyde();
        return 1u;
    default:
        return 0u;
    }
}

/* -------------------------------------------------------------------------
 * Player movement, collisions and pellet interactions.
 * ------------------------------------------------------------------------- */

/* $1ED0..$1EFD: wrap the lookahead column at the two tunnel sentinels.
 * The return value is the original carry flag: one means skip the ordinary
 * direction-request path. It is also one outside columns $21 through $3A.
 */
uint8_t arcade_tunnel_wrap(arcade_coord_t *tile)
{
    if (tile->column == 0x1du) {
        tile->column = 0x3du;
        return 1u;
    }
    if (tile->column == 0x3eu) {
        tile->column = 0x1eu;
        return 1u;
    }
    return (uint8_t)(tile->column < 0x21u || tile->column >= 0x3bu);
}

static uint8_t arcade_player_input(void)
{
    return (arcade_game.cabinet & arcade_game.current_player) != 0u
        ? arcade_game.input1 : arcade_game.input0;
}

/* Active-low priority is left, right, up, down. Four means no request. */
static uint8_t arcade_player_request(void)
{
    uint8_t input = arcade_player_input();
    if ((input & 2u) == 0u) return ARCADE_LEFT;
    if ((input & 4u) == 0u) return ARCADE_RIGHT;
    if ((input & 1u) == 0u) return ARCADE_UP;
    if ((input & 8u) == 0u) return ARCADE_DOWN;
    return 4u;
}

/* Adapter address for the first $200F tile read. Only needed for manual
 * movement inside columns $21..$3A, after pause/speed gates permit movement.
 * The fallback read uses current step, only after a blocked requested turn.
 * Equal addresses must supply the same byte. Neither is a color-RAM read.
 */
uint16_t arcade_player_turn_address(void)
{
    uint8_t request = arcade_player_request();
    arcade_coord_t step = request == 4u ? arcade_game.player_step : arcade_steps[request];
    return arcade_tile_address(arcade_add_coord(arcade_game.player_pixel_tile, step));
}

uint16_t arcade_player_forward_address(void)
{
    return arcade_tile_address(arcade_add_coord(arcade_game.player_pixel_tile, arcade_game.player_step));
}

/* $1806..$199A, $1A19..$1A69, $1AC9..$1B07. The returned continuation is
 * synchronous: service interactions before the next game routine/tick.
 * Pending and current vectors/directions remain independent stored values.
 */
uint8_t arcade_player_move(uint8_t turn_tile, uint8_t forward_tile)
{
    uint8_t tunnel, request, centered, commit, counter;
    uint8_t input;
    uint8_t old_suppression;
    uint32_t pattern;
    if (arcade_game.player_pause != 0xffu) {
        arcade_game.player_pause = (uint8_t)(arcade_game.player_pause - 1u);
        return ARCADE_PLAYER_DONE;
    }
    if (arcade_game.frightened != 0u) {
        pattern = arcade_game.player_patterns.frightened;
        arcade_game.player_patterns.frightened = (pattern << 1) | (pattern >> 31);
    } else {
        pattern = arcade_game.player_patterns.normal;
        arcade_game.player_patterns.normal = (pattern << 1) | (pattern >> 31);
    }
    if ((pattern >> 31) == 0u) return ARCADE_PLAYER_DONE;
    arcade_game.dots_snapshot = arcade_game.dots_eaten;
    tunnel = (uint8_t)(arcade_game.player_pixel_tile.column < 0x21u ||
                        arcade_game.player_pixel_tile.column >= 0x3bu);
    if (tunnel != 0u) arcade_game.suppress_interactions = 1u;

    if (arcade_game.game_mode == 1u || arcade_game.game_state >= 0x10u) {
        /* Automatic/demo movement uses lookahead tile $4D12, unlike the
         * human-input tunnel test on the stored pixel tile $4D39. */
        centered = arcade_game.player_step.row != 0u
            ? (uint8_t)((arcade_game.player_pixel.row & 7u) == 4u)
            : (uint8_t)((arcade_game.player_pixel.column & 7u) == 4u);
        if (centered != 0u) {
            if (arcade_tunnel_wrap(&arcade_game.player_tile) == 0u)
                arcade_queue_push(0x17u, 0u);
            arcade_game.player_tile = arcade_add_coord(arcade_game.player_tile, arcade_game.player_next_step);
            arcade_game.player_step = arcade_game.player_next_step;
            arcade_game.player_direction = arcade_game.player_next_direction;
        }
        arcade_game.player_pixel = arcade_add_coord(arcade_game.player_pixel, arcade_game.player_step);
    } else {
        if (tunnel != 0u) {
            input = arcade_player_input();
            if ((input & 2u) == 0u) {
                arcade_game.player_direction = ARCADE_LEFT;
                arcade_game.player_step = arcade_steps[ARCADE_LEFT];
            } else if ((input & 4u) == 0u) {
                arcade_game.player_direction = ARCADE_RIGHT;
                arcade_game.player_step = arcade_steps[ARCADE_RIGHT];
            }
        } else {
            request = arcade_player_request();
            counter = (uint8_t)(request == 4u);
            if (request == 4u) arcade_game.player_next_step = arcade_game.player_step;
            else {
                arcade_game.player_next_step = arcade_steps[request];
                arcade_game.player_next_direction = request;
            }
            commit = 1u;
            if ((turn_tile & 0xc0u) == 0xc0u) {
                counter = (uint8_t)(counter - 1u);
                if (counter != 0u) commit = 0u;
                if (counter == 0u || (forward_tile & 0xc0u) == 0xc0u) {
                    centered = (arcade_game.player_direction & 1u) != 0u
                        ? (uint8_t)((arcade_game.player_pixel.row & 7u) == 4u)
                        : (uint8_t)((arcade_game.player_pixel.column & 7u) == 4u);
                    if (centered != 0u) return ARCADE_PLAYER_DONE;
                }
            }
            if (commit != 0u) {
                arcade_game.player_step = arcade_game.player_next_step;
                counter = (uint8_t)(counter - 1u);
                /* In the blocked/no-input/off-center case this wraps to
                 * $FF, so even the old pending direction is copied. */
                if (counter != 0u) arcade_game.player_direction = arcade_game.player_next_direction;
            }
        }
        arcade_game.player_pixel = arcade_add_coord(arcade_game.player_pixel, arcade_game.player_step);
        if ((arcade_game.player_direction & 1u) == 0u) {
            if ((arcade_game.player_pixel.row & 7u) < 4u) ++arcade_game.player_pixel.row;
            else if ((arcade_game.player_pixel.row & 7u) > 4u) --arcade_game.player_pixel.row;
        } else {
            if ((arcade_game.player_pixel.column & 7u) < 4u) ++arcade_game.player_pixel.column;
            else if ((arcade_game.player_pixel.column & 7u) > 4u) --arcade_game.player_pixel.column;
        }
    }
    arcade_game.player_pixel_tile = arcade_pixel_to_tile(arcade_game.player_pixel);
    old_suppression = arcade_game.suppress_interactions;
    arcade_game.suppress_interactions = 0u;
    return old_suppression != 0u ? ARCADE_PLAYER_DONE : ARCADE_PLAYER_INTERACTIONS;
}

/* $05A5..$05BE. The current direction is a valid direction index. */
void arcade_reverse_player(void)
{
    if (arcade_game.reverse_pending[4] == 0u) return;
    arcade_game.reverse_pending[4] = 0u;
    arcade_game.player_next_direction = (uint8_t)(arcade_game.player_direction ^ 2u);
    arcade_game.player_next_step = arcade_steps[arcade_game.player_next_direction];
}

/* $1763..$1782: ID zero means no collision; IDs one..four map Blinky..Clyde.
 * A return of one requests the synchronous $2A5A scoring call with the byte
 * (arcade_game.combo + 1), then arcade_collision_finish. Capture that argument
 * immediately at the request boundary. A zero return requests no score.
 * This boundary preserves the original sound update AFTER score handling.
 */
static uint8_t arcade_collision_select(uint8_t id)
{
    arcade_game.selected = id;
    arcade_game.lethal = id;
    if (id == 0u || arcade_game.ghost_frightened[id - 1u] == 0u) return 0u;
    arcade_game.lethal = 0u;
    arcade_game.combo = (uint8_t)(arcade_game.combo + 1u);
    return 1u;
}

/* Practice filters only dangerous contacts in a live round. Apply the
 * filter before choosing a winner so a harmless overlap cannot hide an
 * edible ghost. Keep scripted scenes and the attract demo unmodified. */
#ifdef ARCADE_INVINCIBLE
#define ARCADE_CAN_TOUCH(ghost) (!(ARCADE_INVINCIBLE) || arcade_game.game_mode != 3u || \
    arcade_game.game_state != 3u || arcade_game.ghost_frightened[(ghost)] != 0u)
#else
#define ARCADE_CAN_TOUCH(ghost) 1u
#endif

/* $171D..$1782: equality of stored tiles, Clyde first and Blinky last. */
uint8_t arcade_collide_tiles(void)
{
    if (arcade_game.ghost_inactive[ARCADE_CLYDE] == 0u &&
        arcade_game.ghost_pixel_tile[ARCADE_CLYDE].row == arcade_game.player_pixel_tile.row &&
        arcade_game.ghost_pixel_tile[ARCADE_CLYDE].column == arcade_game.player_pixel_tile.column &&
        ARCADE_CAN_TOUCH(ARCADE_CLYDE)) return arcade_collision_select(4u);
    if (arcade_game.ghost_inactive[ARCADE_INKY] == 0u &&
        arcade_game.ghost_pixel_tile[ARCADE_INKY].row == arcade_game.player_pixel_tile.row &&
        arcade_game.ghost_pixel_tile[ARCADE_INKY].column == arcade_game.player_pixel_tile.column &&
        ARCADE_CAN_TOUCH(ARCADE_INKY)) return arcade_collision_select(3u);
    if (arcade_game.ghost_inactive[ARCADE_PINKY] == 0u &&
        arcade_game.ghost_pixel_tile[ARCADE_PINKY].row == arcade_game.player_pixel_tile.row &&
        arcade_game.ghost_pixel_tile[ARCADE_PINKY].column == arcade_game.player_pixel_tile.column &&
        ARCADE_CAN_TOUCH(ARCADE_PINKY)) return arcade_collision_select(2u);
    if (arcade_game.ghost_inactive[ARCADE_BLINKY] == 0u &&
        arcade_game.ghost_pixel_tile[ARCADE_BLINKY].row == arcade_game.player_pixel_tile.row &&
        arcade_game.ghost_pixel_tile[ARCADE_BLINKY].column == arcade_game.player_pixel_tile.column &&
        ARCADE_CAN_TOUCH(ARCADE_BLINKY)) return arcade_collision_select(1u);
    return arcade_collision_select(0u);
}

/* $1789..$1805 followed by the shared selection. These are directional,
 * wrapped unsigned differences, NOT absolute or symmetric distances. */
uint8_t arcade_collide_pixels(void)
{
    if (arcade_game.selected != 0u || arcade_game.frightened == 0u) return 0u;
    if (arcade_game.ghost_inactive[ARCADE_CLYDE] == 0u &&
        (uint8_t)(arcade_game.ghost_pixel[ARCADE_CLYDE].row - arcade_game.player_pixel.row) < 4u &&
        (uint8_t)(arcade_game.ghost_pixel[ARCADE_CLYDE].column - arcade_game.player_pixel.column) < 4u &&
        ARCADE_CAN_TOUCH(ARCADE_CLYDE)) return arcade_collision_select(4u);
    if (arcade_game.ghost_inactive[ARCADE_INKY] == 0u &&
        (uint8_t)(arcade_game.ghost_pixel[ARCADE_INKY].row - arcade_game.player_pixel.row) < 4u &&
        (uint8_t)(arcade_game.ghost_pixel[ARCADE_INKY].column - arcade_game.player_pixel.column) < 4u &&
        ARCADE_CAN_TOUCH(ARCADE_INKY)) return arcade_collision_select(3u);
    if (arcade_game.ghost_inactive[ARCADE_PINKY] == 0u &&
        (uint8_t)(arcade_game.ghost_pixel[ARCADE_PINKY].row - arcade_game.player_pixel.row) < 4u &&
        (uint8_t)(arcade_game.ghost_pixel[ARCADE_PINKY].column - arcade_game.player_pixel.column) < 4u &&
        ARCADE_CAN_TOUCH(ARCADE_PINKY)) return arcade_collision_select(2u);
    if (arcade_game.ghost_inactive[ARCADE_BLINKY] == 0u &&
        (uint8_t)(arcade_game.ghost_pixel[ARCADE_BLINKY].row - arcade_game.player_pixel.row) < 4u &&
        (uint8_t)(arcade_game.ghost_pixel[ARCADE_BLINKY].column - arcade_game.player_pixel.column) < 4u &&
        ARCADE_CAN_TOUCH(ARCADE_BLINKY)) return arcade_collision_select(1u);
    return arcade_collision_select(0u);
}

#undef ARCADE_CAN_TOUCH

/* $1783..$1788: call only after the requested score handler has returned. */
void arcade_collision_finish(void)
{
    arcade_game.sound_effects |= 8u;
}

/* $1004..$100A: clear both fruit position bytes, retaining its score index. */
void arcade_fruit_clear(void)
{
    arcade_game.fruit_pixel.row = 0u;
    arcade_game.fruit_pixel.column = 0u;
}

/* $1B08..$1B35: one eaten-dot credit, selected by exact zero/nonzero gates.
 * This updates release counters; it does not itself release a ghost.
 */
void arcade_release_dot(void)
{
    uint8_t ghost;
    if (arcade_game.release_mode != 0u) {
        arcade_game.global_dots = (uint8_t)(arcade_game.global_dots + 1u);
        return;
    }
    if (arcade_game.ghost_state[ARCADE_CLYDE] != 0u) return;
    if (arcade_game.ghost_state[ARCADE_INKY] != 0u) ghost = 2u;
    else if (arcade_game.ghost_state[ARCADE_PINKY] != 0u) ghost = 1u;
    else ghost = 0u;
    arcade_game.release_dots[ghost] = (uint8_t)(arcade_game.release_dots[ghost] + 1u);
}

/* $1A70..$1AC8 is also called directly by the first intermission. Sprite
 * and color registers remain native adapter data, never rasterization. */
void arcade_energize_begin(void)
{
    arcade_game.frightened_remaining = arcade_game.frightened_duration;
    arcade_game.frightened = 1u;
    arcade_game.ghost_frightened[ARCADE_BLINKY] = 1u;
    arcade_game.ghost_frightened[ARCADE_PINKY] = 1u;
    arcade_game.ghost_frightened[ARCADE_INKY] = 1u;
    arcade_game.ghost_frightened[ARCADE_CLYDE] = 1u;
    arcade_game.reverse_pending[0] = 1u;
    arcade_game.reverse_pending[1] = 1u;
    arcade_game.reverse_pending[2] = 1u;
    arcade_game.reverse_pending[3] = 1u;
    arcade_game.reverse_pending[4] = 1u;
    arcade_game.frightened_phase = 0u;
    arcade_game.combo = 0u;
    arcade_game.sprites[ARCADE_BLINKY].image = 0x1cu;
    arcade_game.sprites[ARCADE_BLINKY].color = 0x11u;
    arcade_game.sprites[ARCADE_PINKY].image = 0x1cu;
    arcade_game.sprites[ARCADE_PINKY].color = 0x11u;
    arcade_game.sprites[ARCADE_INKY].image = 0x1cu;
    arcade_game.sprites[ARCADE_INKY].color = 0x11u;
    arcade_game.sprites[ARCADE_CLYDE].image = 0x1cu;
    arcade_game.sprites[ARCADE_CLYDE].color = 0x11u;
    arcade_game.sound_frightened = (uint8_t)((arcade_game.sound_frightened | 0x20u) & 0x7fu);
}

/* $1A6A: pellet-triggered entry, including zero-duration rounds. */
void arcade_energize(void)
{
    if (arcade_game.player_pause == 6u) arcade_energize_begin();
}

/* $199B..$1A18, including its three translated direct helpers above.
 * Call after ARCADE_PLAYER_INTERACTIONS. tile is the byte at
 * arcade_tile_address(arcade_game.player_pixel_tile), sampled after the fruit operations.
 * Score/display commands remain QUEUED, not immediate callbacks. A consumed
 * pellet changes the adapter's tile byte to $40 before queuing its score.
 */
void arcade_player_interact(uint8_t *tile)
{
    uint8_t pellet;
    if (arcade_game.fruit_pixel.row != 0u && arcade_game.fruit_points != 0u &&
        arcade_game.player_pixel.row == 0x94u && arcade_game.player_pixel.column == 0x80u) {
        arcade_queue_push(0x19u, arcade_game.fruit_points);
        arcade_queue_push(0x1cu, (uint8_t)(arcade_game.fruit_points + 0x15u));
        arcade_fruit_clear();
        /* This particular full-table RST-$30 return executes inline bytes
         * $54,$05,$00 (LD D,H; DEC B; NOP), then continues at $19C8. Those
         * register/flag changes have no observable effect in this suffix.
         * Thus failure leaves timers unchanged but does not stop pickup.
         */
        arcade_timed_add(0x54u, 5u, 0u);
        arcade_game.sound_effects |= 4u;
    }
    arcade_game.player_pause = 0xffu;
    pellet = *tile;
    if (pellet != 0x10u && pellet != 0x14u) return;
    arcade_game.dots_eaten = (uint8_t)(arcade_game.dots_eaten + 1u);
    *tile = 0x40u;
    arcade_queue_push(0x19u, (uint8_t)(pellet == 0x14u));
    arcade_game.player_pause = pellet == 0x14u ? 6u : 1u;
    arcade_release_dot();
    arcade_energize();
    if ((arcade_game.dots_eaten & 1u) == 0u)
        arcade_game.sound_effects = (uint8_t)((arcade_game.sound_effects | 1u) & 0xfdu);
    else arcade_game.sound_effects = (uint8_t)((arcade_game.sound_effects | 2u) & 0xfeu);
}

/* -------------------------------------------------------------------------
 * Fixed ghost movement and reversals.
 * ------------------------------------------------------------------------- */

/* Direct reversal entry: preserve pending request; return original A. */
static uint8_t arcade_reverse_direct_blinky(void)
{
    arcade_game.ghost_next_direction[ARCADE_BLINKY] = (uint8_t)(arcade_game.ghost_direction[ARCADE_BLINKY] ^ 2u);
    arcade_game.ghost_next_step[ARCADE_BLINKY] = arcade_steps[arcade_game.ghost_next_direction[ARCADE_BLINKY]];
    if (arcade_game.game_substate == 0x22u) {
        arcade_game.ghost_step[ARCADE_BLINKY] = arcade_game.ghost_next_step[ARCADE_BLINKY];
        arcade_game.ghost_direction[ARCADE_BLINKY] = arcade_game.ghost_next_direction[ARCADE_BLINKY];
        return arcade_game.ghost_next_direction[ARCADE_BLINKY];
    }
    return arcade_game.game_substate;
}

/* Fixed pending-reversal entry; shared phase byte is read directly. */
void arcade_reverse_blinky(void)
{
    if (arcade_game.reverse_pending[ARCADE_BLINKY] == 0u) return;
    arcade_game.reverse_pending[ARCADE_BLINKY] = 0u;
    (void)arcade_reverse_direct_blinky();
}

/* Direct reversal entry: preserve pending request; return original A. */
static uint8_t arcade_reverse_direct_pinky(void)
{
    arcade_game.ghost_next_direction[ARCADE_PINKY] = (uint8_t)(arcade_game.ghost_direction[ARCADE_PINKY] ^ 2u);
    arcade_game.ghost_next_step[ARCADE_PINKY] = arcade_steps[arcade_game.ghost_next_direction[ARCADE_PINKY]];
    if (arcade_game.game_substate == 0x22u) {
        arcade_game.ghost_step[ARCADE_PINKY] = arcade_game.ghost_next_step[ARCADE_PINKY];
        arcade_game.ghost_direction[ARCADE_PINKY] = arcade_game.ghost_next_direction[ARCADE_PINKY];
        return arcade_game.ghost_next_direction[ARCADE_PINKY];
    }
    return arcade_game.game_substate;
}

/* Fixed pending-reversal entry; shared phase byte is read directly. */
void arcade_reverse_pinky(void)
{
    if (arcade_game.reverse_pending[ARCADE_PINKY] == 0u) return;
    arcade_game.reverse_pending[ARCADE_PINKY] = 0u;
    (void)arcade_reverse_direct_pinky();
}

/* Direct reversal entry: preserve pending request; return original A. */
static uint8_t arcade_reverse_direct_inky(void)
{
    arcade_game.ghost_next_direction[ARCADE_INKY] = (uint8_t)(arcade_game.ghost_direction[ARCADE_INKY] ^ 2u);
    arcade_game.ghost_next_step[ARCADE_INKY] = arcade_steps[arcade_game.ghost_next_direction[ARCADE_INKY]];
    if (arcade_game.game_substate == 0x22u) {
        arcade_game.ghost_step[ARCADE_INKY] = arcade_game.ghost_next_step[ARCADE_INKY];
        arcade_game.ghost_direction[ARCADE_INKY] = arcade_game.ghost_next_direction[ARCADE_INKY];
        return arcade_game.ghost_next_direction[ARCADE_INKY];
    }
    return arcade_game.game_substate;
}

/* Fixed pending-reversal entry; shared phase byte is read directly. */
void arcade_reverse_inky(void)
{
    if (arcade_game.reverse_pending[ARCADE_INKY] == 0u) return;
    arcade_game.reverse_pending[ARCADE_INKY] = 0u;
    (void)arcade_reverse_direct_inky();
}

/* Direct reversal entry: preserve pending request; return original A. */
static uint8_t arcade_reverse_direct_clyde(void)
{
    arcade_game.ghost_next_direction[ARCADE_CLYDE] = (uint8_t)(arcade_game.ghost_direction[ARCADE_CLYDE] ^ 2u);
    arcade_game.ghost_next_step[ARCADE_CLYDE] = arcade_steps[arcade_game.ghost_next_direction[ARCADE_CLYDE]];
    if (arcade_game.game_substate == 0x22u) {
        arcade_game.ghost_step[ARCADE_CLYDE] = arcade_game.ghost_next_step[ARCADE_CLYDE];
        arcade_game.ghost_direction[ARCADE_CLYDE] = arcade_game.ghost_next_direction[ARCADE_CLYDE];
        return arcade_game.ghost_next_direction[ARCADE_CLYDE];
    }
    return arcade_game.game_substate;
}

/* Fixed pending-reversal entry; shared phase byte is read directly. */
void arcade_reverse_clyde(void)
{
    if (arcade_game.reverse_pending[ARCADE_CLYDE] == 0u) return;
    arcade_game.reverse_pending[ARCADE_CLYDE] = 0u;
    (void)arcade_reverse_direct_clyde();
}

/* $20D7..$2107. A failed first threshold returns before testing the second.
 * Existing nonzero flag values are retained. SUB at $20E8/$20FB is byte-wide,
 * so dots_eaten above 244 must not become a negative or saturated count.
 */
void arcade_elroy_update(void)
{
    uint8_t remaining;
    if (arcade_game.ghost_state[ARCADE_CLYDE] == 0u) return;
    remaining = (uint8_t)(244u - arcade_game.dots_eaten);
    if (arcade_game.elroy1 == 0u) {
        if (arcade_game.threshold1 < remaining) return;
        arcade_game.elroy1 = 1u;
    }
    if (arcade_game.elroy2 == 0u && arcade_game.threshold2 >= remaining) arcade_game.elroy2 = 1u;
}

/* Active-play lifecycle translated from the verified original ranges below.
 * Its state is part of arcade_game; no runtime ROM interpreter is involved. */

/* $1BD8: actual shared movement tail, also entered by returning eyes. */
void arcade_step_blinky(uint8_t lookahead_color)
{
    uint8_t centered;
    centered = arcade_game.ghost_step[ARCADE_BLINKY].row != 0u
        ? (uint8_t)((arcade_game.ghost_pixel[ARCADE_BLINKY].row & 7u) == 4u)
        : (uint8_t)((arcade_game.ghost_pixel[ARCADE_BLINKY].column & 7u) == 4u);
    if (centered != 0u) {
        if (arcade_tunnel_wrap(&arcade_game.ghost_tile[ARCADE_BLINKY]) == 0u) {
            if (arcade_game.ghost_frightened[ARCADE_BLINKY] != 0u)
                arcade_queue_push(12u, 0u);
            else if (lookahead_color != 0x1au)
                arcade_queue_push(8u, 0u);
        }
        arcade_reverse_blinky();
        arcade_game.ghost_tile[ARCADE_BLINKY] = arcade_add_coord(arcade_game.ghost_tile[ARCADE_BLINKY], arcade_game.ghost_next_step[ARCADE_BLINKY]);
        arcade_game.ghost_step[ARCADE_BLINKY] = arcade_game.ghost_next_step[ARCADE_BLINKY];
        arcade_game.ghost_direction[ARCADE_BLINKY] = arcade_game.ghost_next_direction[ARCADE_BLINKY];
    }
    arcade_game.ghost_pixel[ARCADE_BLINKY] = arcade_add_coord(arcade_game.ghost_pixel[ARCADE_BLINKY], arcade_game.ghost_step[ARCADE_BLINKY]);
    arcade_game.ghost_pixel_tile[ARCADE_BLINKY] = arcade_pixel_to_tile(arcade_game.ghost_pixel[ARCADE_BLINKY]);
}

/* $1CAF: actual shared movement tail, also entered by returning eyes. */
void arcade_step_pinky(uint8_t lookahead_color)
{
    uint8_t centered;
    centered = arcade_game.ghost_step[ARCADE_PINKY].row != 0u
        ? (uint8_t)((arcade_game.ghost_pixel[ARCADE_PINKY].row & 7u) == 4u)
        : (uint8_t)((arcade_game.ghost_pixel[ARCADE_PINKY].column & 7u) == 4u);
    if (centered != 0u) {
        if (arcade_tunnel_wrap(&arcade_game.ghost_tile[ARCADE_PINKY]) == 0u) {
            if (arcade_game.ghost_frightened[ARCADE_PINKY] != 0u)
                arcade_queue_push(13u, 0u);
            else if (lookahead_color != 0x1au)
                arcade_queue_push(9u, 0u);
        }
        arcade_reverse_pinky();
        arcade_game.ghost_tile[ARCADE_PINKY] = arcade_add_coord(arcade_game.ghost_tile[ARCADE_PINKY], arcade_game.ghost_next_step[ARCADE_PINKY]);
        arcade_game.ghost_step[ARCADE_PINKY] = arcade_game.ghost_next_step[ARCADE_PINKY];
        arcade_game.ghost_direction[ARCADE_PINKY] = arcade_game.ghost_next_direction[ARCADE_PINKY];
    }
    arcade_game.ghost_pixel[ARCADE_PINKY] = arcade_add_coord(arcade_game.ghost_pixel[ARCADE_PINKY], arcade_game.ghost_step[ARCADE_PINKY]);
    arcade_game.ghost_pixel_tile[ARCADE_PINKY] = arcade_pixel_to_tile(arcade_game.ghost_pixel[ARCADE_PINKY]);
}

/* $1D86: actual shared movement tail, also entered by returning eyes. */
void arcade_step_inky(uint8_t lookahead_color)
{
    uint8_t centered;
    centered = arcade_game.ghost_step[ARCADE_INKY].row != 0u
        ? (uint8_t)((arcade_game.ghost_pixel[ARCADE_INKY].row & 7u) == 4u)
        : (uint8_t)((arcade_game.ghost_pixel[ARCADE_INKY].column & 7u) == 4u);
    if (centered != 0u) {
        if (arcade_tunnel_wrap(&arcade_game.ghost_tile[ARCADE_INKY]) == 0u) {
            if (arcade_game.ghost_frightened[ARCADE_INKY] != 0u)
                arcade_queue_push(14u, 0u);
            else if (lookahead_color != 0x1au)
                arcade_queue_push(10u, 0u);
        }
        arcade_reverse_inky();
        arcade_game.ghost_tile[ARCADE_INKY] = arcade_add_coord(arcade_game.ghost_tile[ARCADE_INKY], arcade_game.ghost_next_step[ARCADE_INKY]);
        arcade_game.ghost_step[ARCADE_INKY] = arcade_game.ghost_next_step[ARCADE_INKY];
        arcade_game.ghost_direction[ARCADE_INKY] = arcade_game.ghost_next_direction[ARCADE_INKY];
    }
    arcade_game.ghost_pixel[ARCADE_INKY] = arcade_add_coord(arcade_game.ghost_pixel[ARCADE_INKY], arcade_game.ghost_step[ARCADE_INKY]);
    arcade_game.ghost_pixel_tile[ARCADE_INKY] = arcade_pixel_to_tile(arcade_game.ghost_pixel[ARCADE_INKY]);
}

/* $1E5D: actual shared movement tail, also entered by returning eyes. */
void arcade_step_clyde(uint8_t lookahead_color)
{
    uint8_t centered;
    centered = arcade_game.ghost_step[ARCADE_CLYDE].row != 0u
        ? (uint8_t)((arcade_game.ghost_pixel[ARCADE_CLYDE].row & 7u) == 4u)
        : (uint8_t)((arcade_game.ghost_pixel[ARCADE_CLYDE].column & 7u) == 4u);
    if (centered != 0u) {
        if (arcade_tunnel_wrap(&arcade_game.ghost_tile[ARCADE_CLYDE]) == 0u) {
            if (arcade_game.ghost_frightened[ARCADE_CLYDE] != 0u)
                arcade_queue_push(15u, 0u);
            else if (lookahead_color != 0x1au)
                arcade_queue_push(11u, 0u);
        }
        arcade_reverse_clyde();
        arcade_game.ghost_tile[ARCADE_CLYDE] = arcade_add_coord(arcade_game.ghost_tile[ARCADE_CLYDE], arcade_game.ghost_next_step[ARCADE_CLYDE]);
        arcade_game.ghost_step[ARCADE_CLYDE] = arcade_game.ghost_next_step[ARCADE_CLYDE];
        arcade_game.ghost_direction[ARCADE_CLYDE] = arcade_game.ghost_next_direction[ARCADE_CLYDE];
    }
    arcade_game.ghost_pixel[ARCADE_CLYDE] = arcade_add_coord(arcade_game.ghost_pixel[ARCADE_CLYDE], arcade_game.ghost_step[ARCADE_CLYDE]);
    arcade_game.ghost_pixel_tile[ARCADE_CLYDE] = arcade_pixel_to_tile(arcade_game.ghost_pixel[ARCADE_CLYDE]);
}

/* $1B36: fixed Blinky movement entry. Color sampling and queued
 * requests retain their original boundaries; no queued handler runs here. */
void arcade_move_blinky(uint8_t pixel_color, uint8_t lookahead_color)
{
    uint32_t pattern;
    if (arcade_game.ghost_state[ARCADE_BLINKY] == 0u) return;
    if (arcade_game.ghost_inactive[ARCADE_BLINKY] != 0u) return;
    arcade_elroy_update();
    arcade_game.ghost_tunnel[ARCADE_BLINKY] = (uint8_t)(pixel_color == 0x1bu);
    if (arcade_game.ghost_tunnel[ARCADE_BLINKY] != 0u) {
        pattern = arcade_game.ghost_patterns[ARCADE_BLINKY].tunnel;
        arcade_game.ghost_patterns[ARCADE_BLINKY].tunnel = (pattern << 1) | (pattern >> 31);
    }
    else if (arcade_game.ghost_frightened[ARCADE_BLINKY] != 0u) {
        pattern = arcade_game.ghost_patterns[ARCADE_BLINKY].frightened;
        arcade_game.ghost_patterns[ARCADE_BLINKY].frightened = (pattern << 1) | (pattern >> 31);
    }
    else if (arcade_game.elroy2 != 0u) {
        pattern = arcade_game.player_patterns.elroy2;
        arcade_game.player_patterns.elroy2 = (pattern << 1) | (pattern >> 31);
    }
    else if (arcade_game.elroy1 != 0u) {
        pattern = arcade_game.player_patterns.elroy1;
        arcade_game.player_patterns.elroy1 = (pattern << 1) | (pattern >> 31);
    }
    else {
        pattern = arcade_game.ghost_patterns[ARCADE_BLINKY].normal;
        arcade_game.ghost_patterns[ARCADE_BLINKY].normal = (pattern << 1) | (pattern >> 31);
    }
    if ((pattern >> 31) == 0u) return;

    arcade_step_blinky(lookahead_color);
}

/* $1C4B: fixed Pinky movement entry. Color sampling and queued
 * requests retain their original boundaries; no queued handler runs here. */
void arcade_move_pinky(uint8_t pixel_color, uint8_t lookahead_color)
{
    uint32_t pattern;
    if (arcade_game.ghost_state[ARCADE_PINKY] != 1u) return;
    if (arcade_game.ghost_inactive[ARCADE_PINKY] != 0u) return;
    arcade_game.ghost_tunnel[ARCADE_PINKY] = (uint8_t)(pixel_color == 0x1bu);
    if (arcade_game.ghost_tunnel[ARCADE_PINKY] != 0u) {
        pattern = arcade_game.ghost_patterns[ARCADE_PINKY].tunnel;
        arcade_game.ghost_patterns[ARCADE_PINKY].tunnel = (pattern << 1) | (pattern >> 31);
    }
    else if (arcade_game.ghost_frightened[ARCADE_PINKY] != 0u) {
        pattern = arcade_game.ghost_patterns[ARCADE_PINKY].frightened;
        arcade_game.ghost_patterns[ARCADE_PINKY].frightened = (pattern << 1) | (pattern >> 31);
    }
    else {
        pattern = arcade_game.ghost_patterns[ARCADE_PINKY].normal;
        arcade_game.ghost_patterns[ARCADE_PINKY].normal = (pattern << 1) | (pattern >> 31);
    }
    if ((pattern >> 31) == 0u) return;

    arcade_step_pinky(lookahead_color);
}

/* $1D22: fixed Inky movement entry. Color sampling and queued
 * requests retain their original boundaries; no queued handler runs here. */
void arcade_move_inky(uint8_t pixel_color, uint8_t lookahead_color)
{
    uint32_t pattern;
    if (arcade_game.ghost_state[ARCADE_INKY] != 1u) return;
    if (arcade_game.ghost_inactive[ARCADE_INKY] != 0u) return;
    arcade_game.ghost_tunnel[ARCADE_INKY] = (uint8_t)(pixel_color == 0x1bu);
    if (arcade_game.ghost_tunnel[ARCADE_INKY] != 0u) {
        pattern = arcade_game.ghost_patterns[ARCADE_INKY].tunnel;
        arcade_game.ghost_patterns[ARCADE_INKY].tunnel = (pattern << 1) | (pattern >> 31);
    }
    else if (arcade_game.ghost_frightened[ARCADE_INKY] != 0u) {
        pattern = arcade_game.ghost_patterns[ARCADE_INKY].frightened;
        arcade_game.ghost_patterns[ARCADE_INKY].frightened = (pattern << 1) | (pattern >> 31);
    }
    else {
        pattern = arcade_game.ghost_patterns[ARCADE_INKY].normal;
        arcade_game.ghost_patterns[ARCADE_INKY].normal = (pattern << 1) | (pattern >> 31);
    }
    if ((pattern >> 31) == 0u) return;

    arcade_step_inky(lookahead_color);
}

/* $1DF9: fixed Clyde movement entry. Color sampling and queued
 * requests retain their original boundaries; no queued handler runs here. */
void arcade_move_clyde(uint8_t pixel_color, uint8_t lookahead_color)
{
    uint32_t pattern;
    if (arcade_game.ghost_state[ARCADE_CLYDE] != 1u) return;
    if (arcade_game.ghost_inactive[ARCADE_CLYDE] != 0u) return;
    arcade_game.ghost_tunnel[ARCADE_CLYDE] = (uint8_t)(pixel_color == 0x1bu);
    if (arcade_game.ghost_tunnel[ARCADE_CLYDE] != 0u) {
        pattern = arcade_game.ghost_patterns[ARCADE_CLYDE].tunnel;
        arcade_game.ghost_patterns[ARCADE_CLYDE].tunnel = (pattern << 1) | (pattern >> 31);
    }
    else if (arcade_game.ghost_frightened[ARCADE_CLYDE] != 0u) {
        pattern = arcade_game.ghost_patterns[ARCADE_CLYDE].frightened;
        arcade_game.ghost_patterns[ARCADE_CLYDE].frightened = (pattern << 1) | (pattern >> 31);
    }
    else {
        pattern = arcade_game.ghost_patterns[ARCADE_CLYDE].normal;
        arcade_game.ghost_patterns[ARCADE_CLYDE].normal = (pattern << 1) | (pattern >> 31);
    }
    if ((pattern >> 31) == 0u) return;

    arcade_step_clyde(lookahead_color);
}

/* -------------------------------------------------------------------------
 * House release, frightened duration and chase phases.
 * ------------------------------------------------------------------------- */

/* Fixed Pinky release entry. Local counters use >=; global uses exact equality. */
void arcade_release_pinky(void)
{
    if (arcade_game.ghost_state[ARCADE_PINKY] != 0u) return;
    if (arcade_game.release_mode != 0u) {
        if (arcade_game.global_dots != 7u) return;
    } else if (arcade_game.release_dots[0] < arcade_game.release_limits[0]) return;
    arcade_game.ghost_state[ARCADE_PINKY] = 2u;
}

/* Fixed Inky release entry. Local counters use >=; global uses exact equality. */
void arcade_release_inky(void)
{
    if (arcade_game.ghost_state[ARCADE_INKY] != 0u) return;
    if (arcade_game.release_mode != 0u) {
        if (arcade_game.global_dots != 17u) return;
    } else if (arcade_game.release_dots[1] < arcade_game.release_limits[1]) return;
    arcade_game.ghost_state[ARCADE_INKY] = 3u;
}

/* Fixed Clyde release entry. Local counters use >=; global uses exact equality. */
void arcade_release_clyde(void)
{
    if (arcade_game.ghost_state[ARCADE_CLYDE] != 0u) return;
    if (arcade_game.release_mode != 0u) {
        if (arcade_game.global_dots == 32u) {
            arcade_game.release_mode = 0u;
            arcade_game.global_dots = 0u;
        }
        return;
    } else if (arcade_game.release_dots[2] < arcade_game.release_limits[2]) return;
    arcade_game.ghost_state[ARCADE_CLYDE] = 3u;
}

/* $13DD..$141E: a changed dot count resets the timer but does not update the
 * snapshot; original player movement owns that write. On exact timer expiry,
 * release only the first waiting ghost. The word increment wraps naturally.
 */
void arcade_starvation_tick(void)
{
    if (arcade_game.dots_eaten != arcade_game.dots_snapshot) {
        arcade_game.starvation_elapsed = 0u;
        return;
    }
    arcade_game.starvation_elapsed = (uint16_t)(arcade_game.starvation_elapsed + 1u);
    if (arcade_game.starvation_elapsed != arcade_game.starvation_limit) return;
    arcade_game.starvation_elapsed = 0u;
    if (arcade_game.ghost_state[ARCADE_PINKY] == 0u)
        arcade_game.ghost_state[ARCADE_PINKY] = 2u;
    else if (arcade_game.ghost_state[ARCADE_INKY] == 0u)
        arcade_game.ghost_state[ARCADE_INKY] = 3u;
    else if (arcade_game.ghost_state[ARCADE_CLYDE] == 0u)
        arcade_game.ghost_state[ARCADE_CLYDE] = 3u;
}

/* Original Blinky upward house-exit path; stored pixel tile is retained. */
static void arcade_house_exit_blinky(void)
{
    arcade_game.ghost_pixel[ARCADE_BLINKY] = arcade_add_coord(arcade_game.ghost_pixel[ARCADE_BLINKY], arcade_steps[ARCADE_UP]);
    arcade_game.ghost_direction[ARCADE_BLINKY] = ARCADE_UP;
    arcade_game.ghost_next_direction[ARCADE_BLINKY] = ARCADE_UP;
    if (arcade_game.ghost_pixel[ARCADE_BLINKY].row != 0x64u) return;
    arcade_game.ghost_tile[ARCADE_BLINKY].row = 0x2cu;
    arcade_game.ghost_tile[ARCADE_BLINKY].column = 0x2eu;
    arcade_game.ghost_step[ARCADE_BLINKY] = arcade_steps[ARCADE_LEFT];
    arcade_game.ghost_next_step[ARCADE_BLINKY] = arcade_game.ghost_step[ARCADE_BLINKY];
    arcade_game.ghost_direction[ARCADE_BLINKY] = ARCADE_LEFT;
    arcade_game.ghost_next_direction[ARCADE_BLINKY] = ARCADE_LEFT;
    arcade_game.ghost_state[ARCADE_BLINKY] = 1u;
}

/* Original Pinky upward house-exit path; stored pixel tile is retained. */
static void arcade_house_exit_pinky(void)
{
    arcade_game.ghost_pixel[ARCADE_PINKY] = arcade_add_coord(arcade_game.ghost_pixel[ARCADE_PINKY], arcade_steps[ARCADE_UP]);
    arcade_game.ghost_direction[ARCADE_PINKY] = ARCADE_UP;
    arcade_game.ghost_next_direction[ARCADE_PINKY] = ARCADE_UP;
    if (arcade_game.ghost_pixel[ARCADE_PINKY].row != 0x64u) return;
    arcade_game.ghost_tile[ARCADE_PINKY].row = 0x2cu;
    arcade_game.ghost_tile[ARCADE_PINKY].column = 0x2eu;
    arcade_game.ghost_step[ARCADE_PINKY] = arcade_steps[ARCADE_LEFT];
    arcade_game.ghost_next_step[ARCADE_PINKY] = arcade_game.ghost_step[ARCADE_PINKY];
    arcade_game.ghost_direction[ARCADE_PINKY] = ARCADE_LEFT;
    arcade_game.ghost_next_direction[ARCADE_PINKY] = ARCADE_LEFT;
    arcade_game.ghost_state[ARCADE_PINKY] = 1u;
}

/* Original Inky upward house-exit path; stored pixel tile is retained. */
static void arcade_house_exit_inky(void)
{
    arcade_game.ghost_pixel[ARCADE_INKY] = arcade_add_coord(arcade_game.ghost_pixel[ARCADE_INKY], arcade_steps[ARCADE_UP]);
    arcade_game.ghost_direction[ARCADE_INKY] = ARCADE_UP;
    arcade_game.ghost_next_direction[ARCADE_INKY] = ARCADE_UP;
    if (arcade_game.ghost_pixel[ARCADE_INKY].row != 0x64u) return;
    arcade_game.ghost_tile[ARCADE_INKY].row = 0x2cu;
    arcade_game.ghost_tile[ARCADE_INKY].column = 0x2eu;
    arcade_game.ghost_step[ARCADE_INKY] = arcade_steps[ARCADE_LEFT];
    arcade_game.ghost_next_step[ARCADE_INKY] = arcade_game.ghost_step[ARCADE_INKY];
    arcade_game.ghost_direction[ARCADE_INKY] = ARCADE_LEFT;
    arcade_game.ghost_next_direction[ARCADE_INKY] = ARCADE_LEFT;
    arcade_game.ghost_state[ARCADE_INKY] = 1u;
}

/* Original Clyde upward house-exit path; stored pixel tile is retained. */
static void arcade_house_exit_clyde(void)
{
    arcade_game.ghost_pixel[ARCADE_CLYDE] = arcade_add_coord(arcade_game.ghost_pixel[ARCADE_CLYDE], arcade_steps[ARCADE_UP]);
    arcade_game.ghost_direction[ARCADE_CLYDE] = ARCADE_UP;
    arcade_game.ghost_next_direction[ARCADE_CLYDE] = ARCADE_UP;
    if (arcade_game.ghost_pixel[ARCADE_CLYDE].row != 0x64u) return;
    arcade_game.ghost_tile[ARCADE_CLYDE].row = 0x2cu;
    arcade_game.ghost_tile[ARCADE_CLYDE].column = 0x2eu;
    arcade_game.ghost_step[ARCADE_CLYDE] = arcade_steps[ARCADE_LEFT];
    arcade_game.ghost_next_step[ARCADE_CLYDE] = arcade_game.ghost_step[ARCADE_CLYDE];
    arcade_game.ghost_direction[ARCADE_CLYDE] = ARCADE_LEFT;
    arcade_game.ghost_next_direction[ARCADE_CLYDE] = ARCADE_LEFT;
    arcade_game.ghost_state[ARCADE_CLYDE] = 1u;
}

/* $0C42..$0E22: one shared speed bit gates all four ghosts. State zero
 * bounces Pinky/Inky/Clyde; state one leaves them untouched. Inky/Clyde state
 * three moves horizontally to the center; all other nonzero states move up.
 * Blinky instead moves up only in state zero. No pending reversal is cleared.
 */
void arcade_house_step(void)
{
    uint8_t move;
    if (arcade_game.selected != 0u) return;
    move = (uint8_t)(arcade_game.house_pattern >> 7);
    arcade_game.house_pattern = (uint8_t)((arcade_game.house_pattern << 1) | move);
    if (move == 0u) return;
    if (arcade_game.ghost_state[ARCADE_BLINKY] == 0u) arcade_house_exit_blinky();
    if (arcade_game.ghost_state[ARCADE_PINKY] == 0u) {
        uint8_t compare = arcade_game.ghost_pixel[ARCADE_PINKY].row;
        if (compare == 0x78u) compare = arcade_reverse_direct_pinky();
        /* The first reversal changes A, which is the second comparison input. */
        if (compare == 0x80u) (void)arcade_reverse_direct_pinky();
        arcade_game.ghost_direction[ARCADE_PINKY] = arcade_game.ghost_next_direction[ARCADE_PINKY];
        arcade_game.ghost_pixel[ARCADE_PINKY] = arcade_add_coord(arcade_game.ghost_pixel[ARCADE_PINKY], arcade_game.ghost_next_step[ARCADE_PINKY]);
    } else if (arcade_game.ghost_state[ARCADE_PINKY] != 1u) arcade_house_exit_pinky();
    if (arcade_game.ghost_state[ARCADE_INKY] == 0u) {
        uint8_t compare = arcade_game.ghost_pixel[ARCADE_INKY].row;
        if (compare == 0x78u) compare = arcade_reverse_direct_inky();
        /* The first reversal changes A, which is the second comparison input. */
        if (compare == 0x80u) (void)arcade_reverse_direct_inky();
        arcade_game.ghost_direction[ARCADE_INKY] = arcade_game.ghost_next_direction[ARCADE_INKY];
        arcade_game.ghost_pixel[ARCADE_INKY] = arcade_add_coord(arcade_game.ghost_pixel[ARCADE_INKY], arcade_game.ghost_next_step[ARCADE_INKY]);
    } else if (arcade_game.ghost_state[ARCADE_INKY] == 3u) {
        arcade_game.ghost_pixel[ARCADE_INKY] = arcade_add_coord(arcade_game.ghost_pixel[ARCADE_INKY], arcade_steps[ARCADE_RIGHT]);
        arcade_game.ghost_direction[ARCADE_INKY] = ARCADE_RIGHT;
        arcade_game.ghost_next_direction[ARCADE_INKY] = ARCADE_RIGHT;
        if (arcade_game.ghost_pixel[ARCADE_INKY].column == 0x80u) arcade_game.ghost_state[ARCADE_INKY] = 2u;
    } else if (arcade_game.ghost_state[ARCADE_INKY] != 1u) arcade_house_exit_inky();
    if (arcade_game.ghost_state[ARCADE_CLYDE] == 0u) {
        uint8_t compare = arcade_game.ghost_pixel[ARCADE_CLYDE].row;
        if (compare == 0x78u) compare = arcade_reverse_direct_clyde();
        /* The first reversal changes A, which is the second comparison input. */
        if (compare == 0x80u) (void)arcade_reverse_direct_clyde();
        arcade_game.ghost_direction[ARCADE_CLYDE] = arcade_game.ghost_next_direction[ARCADE_CLYDE];
        arcade_game.ghost_pixel[ARCADE_CLYDE] = arcade_add_coord(arcade_game.ghost_pixel[ARCADE_CLYDE], arcade_game.ghost_next_step[ARCADE_CLYDE]);
    } else if (arcade_game.ghost_state[ARCADE_CLYDE] == 3u) {
        arcade_game.ghost_pixel[ARCADE_CLYDE] = arcade_add_coord(arcade_game.ghost_pixel[ARCADE_CLYDE], arcade_steps[ARCADE_LEFT]);
        arcade_game.ghost_direction[ARCADE_CLYDE] = ARCADE_LEFT;
        arcade_game.ghost_next_direction[ARCADE_CLYDE] = ARCADE_LEFT;
        if (arcade_game.ghost_pixel[ARCADE_CLYDE].column == 0x80u) arcade_game.ghost_state[ARCADE_CLYDE] = 2u;
    } else if (arcade_game.ghost_state[ARCADE_CLYDE] != 1u) arcade_house_exit_clyde();
}

/* $1376..$13DC: active frightened ghosts decrement the word even when it is
 * initially zero (which wraps to $FFFF). No frightened ghosts ends the mode
 * immediately. Inactive ghosts retain their individual frightened flags.
 */
void arcade_frightened_tick(void)
{
    uint8_t any;
    if (arcade_game.frightened == 0u) return;
    any = (uint8_t)(arcade_game.ghost_frightened[ARCADE_BLINKY] |
                    arcade_game.ghost_frightened[ARCADE_PINKY] |
                    arcade_game.ghost_frightened[ARCADE_INKY] |
                    arcade_game.ghost_frightened[ARCADE_CLYDE]);
    if (any != 0u) {
        arcade_game.frightened_remaining = (uint16_t)(arcade_game.frightened_remaining - 1u);
        if (arcade_game.frightened_remaining != 0u) return;
    }
    arcade_game.sprites[4].color = 9u;
    if (arcade_game.ghost_inactive[ARCADE_BLINKY] == 0u) arcade_game.ghost_frightened[ARCADE_BLINKY] = 0u;
    if (arcade_game.ghost_inactive[ARCADE_PINKY] == 0u) arcade_game.ghost_frightened[ARCADE_PINKY] = 0u;
    if (arcade_game.ghost_inactive[ARCADE_INKY] == 0u) arcade_game.ghost_frightened[ARCADE_INKY] = 0u;
    if (arcade_game.ghost_inactive[ARCADE_CLYDE] == 0u) arcade_game.ghost_frightened[ARCADE_CLYDE] = 0u;
    arcade_game.frightened_remaining = 0u;
    arcade_game.frightened = 0u;
    arcade_game.frightened_phase = 0u;
    arcade_game.combo = 0u;
    arcade_game.sound_frightened &= 0x5fu;
}

/* $0E36..$0E50: zero means no threshold read is needed. Otherwise sample the
 * returned original RAM word address AFTER this increment, then immediately
 * call arcade_phase_finish. The address uses a wrapped doubled phase byte;
 * unusual phases can alias live state, so it is not a seven-word array index.
 * Keep this state's phase/elapsed fields unchanged between begin and finish.
 */
uint16_t arcade_phase_begin(void)
{
    uint8_t offset;
    if (arcade_game.frightened != 0u || arcade_game.scatter_phase == 7u) return 0u;
    offset = (uint8_t)(arcade_game.scatter_phase << 1);
    arcade_game.scatter_elapsed = (uint16_t)(arcade_game.scatter_elapsed + 1u);
    return (uint16_t)(0x4d86u + offset);
}

/* $0E58..$0E6B after the two-byte threshold sample at $0E52/$0E55. Phase
 * thresholds are cumulative: the elapsed word is NOT reset on a transition.
 * SRL of the wrapped doubled phase makes phases 128..255 alias 0..127.
 */
void arcade_phase_finish(uint16_t threshold)
{
    uint8_t doubled = (uint8_t)(arcade_game.scatter_phase << 1);
    if (arcade_game.scatter_elapsed != threshold) return;
    arcade_game.scatter_phase = (uint8_t)((doubled >> 1) + 1u);
    arcade_game.reverse_pending[0] = 1u;
    arcade_game.reverse_pending[1] = 1u;
    arcade_game.reverse_pending[2] = 1u;
    arcade_game.reverse_pending[3] = 1u;
}

/* -------------------------------------------------------------------------
 * Eaten ghosts, death and fruit lifecycle.
 * ------------------------------------------------------------------------- */

/* $1066..$1093. Preserve the original subtract-and-fallthrough behavior even
 * for unusual bytes; only ordinary IDs one through four produce phase one. */
void arcade_eaten_handoff(void)
{
    uint8_t pending = arcade_game.eaten_pending;
    if (pending == 0u) return;
    if (pending == 1u) {
        arcade_game.eaten_pending = 0u;
        arcade_game.ghost_inactive[ARCADE_BLINKY] = 1u;
    } else if (pending == 2u) {
        arcade_game.eaten_pending = 0u;
        arcade_game.ghost_inactive[ARCADE_PINKY] = 1u;
    } else if (pending == 3u) {
        arcade_game.eaten_pending = 0u;
        arcade_game.ghost_inactive[ARCADE_INKY] = 1u;
    } else {
        arcade_game.ghost_inactive[ARCADE_CLYDE] = (uint8_t)(pending - 3u);
        arcade_game.eaten_pending = (uint8_t)(pending - 4u);
    }
}

/* $1101..$1117: this is an original shared continuation, not actor dispatch. */
static void arcade_eyes_sound_finish(void)
{
    if ((arcade_game.ghost_inactive[ARCADE_BLINKY] |
         arcade_game.ghost_inactive[ARCADE_PINKY] |
         arcade_game.ghost_inactive[ARCADE_INKY] |
         arcade_game.ghost_inactive[ARCADE_CLYDE]) == 0u)
        arcade_game.sound_frightened &= 0xbfu;
}

/* $1094/$10C0/$10D2. Zero is returned only for an unprovided dispatch-table
 * entry. The real state domain is 0..2; no guessed handler is substituted. */
uint8_t arcade_eyes_blinky(uint8_t lookahead_color)
{
    switch (arcade_game.ghost_inactive[ARCADE_BLINKY]) {
    case 0u:
        return 1u;
    case 1u:
        arcade_step_blinky(lookahead_color);
        if (arcade_game.ghost_pixel[ARCADE_BLINKY].row == 0x64u &&
            arcade_game.ghost_pixel[ARCADE_BLINKY].column == 0x80u)
            ++arcade_game.ghost_inactive[ARCADE_BLINKY];
        return 1u;
    case 2u:
        ++arcade_game.ghost_pixel[ARCADE_BLINKY].row;
        arcade_game.ghost_direction[ARCADE_BLINKY] = ARCADE_DOWN;
        arcade_game.ghost_next_direction[ARCADE_BLINKY] = ARCADE_DOWN;
        if (arcade_game.ghost_pixel[ARCADE_BLINKY].row != 0x80u) return 1u;
        arcade_game.ghost_tile[ARCADE_BLINKY] = arcade_unpack(0x2e2fu);
        arcade_game.ghost_pixel_tile[ARCADE_BLINKY] = arcade_unpack(0x2e2fu);
        arcade_game.ghost_state[ARCADE_BLINKY] = 0u;
        arcade_game.ghost_inactive[ARCADE_BLINKY] = 0u;
        arcade_game.ghost_frightened[ARCADE_BLINKY] = 0u;
        arcade_eyes_sound_finish();
        return 1u;
    default:
        return 0u;
    }
}

/* $109E/$1118/$112A. Pinky shares the center home coordinate with Blinky. */
uint8_t arcade_eyes_pinky(uint8_t lookahead_color)
{
    switch (arcade_game.ghost_inactive[ARCADE_PINKY]) {
    case 0u:
        return 1u;
    case 1u:
        arcade_step_pinky(lookahead_color);
        if (arcade_game.ghost_pixel[ARCADE_PINKY].row == 0x64u &&
            arcade_game.ghost_pixel[ARCADE_PINKY].column == 0x80u)
            ++arcade_game.ghost_inactive[ARCADE_PINKY];
        return 1u;
    case 2u:
        ++arcade_game.ghost_pixel[ARCADE_PINKY].row;
        arcade_game.ghost_direction[ARCADE_PINKY] = ARCADE_DOWN;
        arcade_game.ghost_next_direction[ARCADE_PINKY] = ARCADE_DOWN;
        if (arcade_game.ghost_pixel[ARCADE_PINKY].row != 0x80u) return 1u;
        arcade_game.ghost_tile[ARCADE_PINKY] = arcade_unpack(0x2e2fu);
        arcade_game.ghost_pixel_tile[ARCADE_PINKY] = arcade_unpack(0x2e2fu);
        arcade_game.ghost_state[ARCADE_PINKY] = 0u;
        arcade_game.ghost_inactive[ARCADE_PINKY] = 0u;
        arcade_game.ghost_frightened[ARCADE_PINKY] = 0u;
        arcade_eyes_sound_finish();
        return 1u;
    default:
        return 0u;
    }
}

/* $10A8/$115C/$116E/$118F. Inky descends, then moves to its side of the house. */
uint8_t arcade_eyes_inky(uint8_t lookahead_color)
{
    switch (arcade_game.ghost_inactive[ARCADE_INKY]) {
    case 0u:
        return 1u;
    case 1u:
        arcade_step_inky(lookahead_color);
        if (arcade_game.ghost_pixel[ARCADE_INKY].row == 0x64u &&
            arcade_game.ghost_pixel[ARCADE_INKY].column == 0x80u)
            ++arcade_game.ghost_inactive[ARCADE_INKY];
        return 1u;
    case 2u:
        ++arcade_game.ghost_pixel[ARCADE_INKY].row;
        arcade_game.ghost_direction[ARCADE_INKY] = ARCADE_DOWN;
        arcade_game.ghost_next_direction[ARCADE_INKY] = ARCADE_DOWN;
        if (arcade_game.ghost_pixel[ARCADE_INKY].row == 0x80u)
            ++arcade_game.ghost_inactive[ARCADE_INKY];
        return 1u;
    case 3u:
        ++arcade_game.ghost_pixel[ARCADE_INKY].column;
        arcade_game.ghost_direction[ARCADE_INKY] = ARCADE_LEFT;
        arcade_game.ghost_next_direction[ARCADE_INKY] = ARCADE_LEFT;
        if (arcade_game.ghost_pixel[ARCADE_INKY].column != 0x90u) return 1u;
        arcade_game.ghost_tile[ARCADE_INKY] = arcade_unpack(0x302fu);
        arcade_game.ghost_pixel_tile[ARCADE_INKY] = arcade_unpack(0x302fu);
        arcade_game.ghost_direction[ARCADE_INKY] = ARCADE_DOWN;
        arcade_game.ghost_next_direction[ARCADE_INKY] = ARCADE_DOWN;
        arcade_game.ghost_state[ARCADE_INKY] = 0u;
        arcade_game.ghost_inactive[ARCADE_INKY] = 0u;
        arcade_game.ghost_frightened[ARCADE_INKY] = 0u;
        arcade_eyes_sound_finish();
        return 1u;
    default:
        return 0u;
    }
}

/* $10B4/$11C9/$11DB/$11FC. Clyde's horizontal return goes the other way. */
uint8_t arcade_eyes_clyde(uint8_t lookahead_color)
{
    switch (arcade_game.ghost_inactive[ARCADE_CLYDE]) {
    case 0u:
        return 1u;
    case 1u:
        arcade_step_clyde(lookahead_color);
        if (arcade_game.ghost_pixel[ARCADE_CLYDE].row == 0x64u &&
            arcade_game.ghost_pixel[ARCADE_CLYDE].column == 0x80u)
            ++arcade_game.ghost_inactive[ARCADE_CLYDE];
        return 1u;
    case 2u:
        ++arcade_game.ghost_pixel[ARCADE_CLYDE].row;
        arcade_game.ghost_direction[ARCADE_CLYDE] = ARCADE_DOWN;
        arcade_game.ghost_next_direction[ARCADE_CLYDE] = ARCADE_DOWN;
        if (arcade_game.ghost_pixel[ARCADE_CLYDE].row == 0x80u)
            ++arcade_game.ghost_inactive[ARCADE_CLYDE];
        return 1u;
    case 3u:
        --arcade_game.ghost_pixel[ARCADE_CLYDE].column;
        arcade_game.ghost_direction[ARCADE_CLYDE] = ARCADE_RIGHT;
        arcade_game.ghost_next_direction[ARCADE_CLYDE] = ARCADE_RIGHT;
        if (arcade_game.ghost_pixel[ARCADE_CLYDE].column != 0x70u) return 1u;
        arcade_game.ghost_tile[ARCADE_CLYDE] = arcade_unpack(0x2c2fu);
        arcade_game.ghost_pixel_tile[ARCADE_CLYDE] = arcade_unpack(0x2c2fu);
        arcade_game.ghost_direction[ARCADE_CLYDE] = ARCADE_DOWN;
        arcade_game.ghost_next_direction[ARCADE_CLYDE] = ARCADE_DOWN;
        arcade_game.ghost_state[ARCADE_CLYDE] = 0u;
        arcade_game.ghost_inactive[ARCADE_CLYDE] = 0u;
        arcade_game.ghost_frightened[ARCADE_CLYDE] = 0u;
        arcade_eyes_sound_finish();
        return 1u;
    default:
        return 0u;
    }
}

/* Timed callback3, $1272..$1276; also the points-display setup tail. */
void arcade_eaten_timeout(void)
{
    ++arcade_game.eaten_phase;
}

/* $1235..$1290. Phase one waits for timed callback three ($1272) to increment
 * eaten_phase. Score has already been awarded by the collision continuation. */
uint8_t arcade_eaten_tick(void)
{
    uint8_t sprite, image;
    if (arcade_game.eaten_phase == 1u) return 1u;
    if (arcade_game.eaten_phase > 2u || arcade_game.selected == 0u ||
        arcade_game.selected > 4u) return 0u;
    sprite = (uint8_t)(arcade_game.selected - 1u);
    if (arcade_game.eaten_phase == 0u) {
        image = (uint8_t)(arcade_game.combo + 0x27u);
        if ((arcade_game.cabinet & arcade_game.current_player) != 0u) image |= 0xc0u;
        arcade_game.sprites[sprite].image = image;
        arcade_game.sprites[sprite].color = 0x18u;
        arcade_game.sprites[4].color = 0u;
        /* Full-table fallthrough executes LD C,D; INC BC; NOP, then exactly
         * the same phase increment. No game-memory result depends on BC. */
        (void)arcade_timed_add(0x4au, 3u, 0u);
        arcade_eaten_timeout();
    } else {
        arcade_game.sprites[sprite].image = 0x20u;
        arcade_game.sprites[4].color = 9u;
        arcade_game.eaten_pending = arcade_game.selected;
        arcade_game.selected = 0u;
        arcade_game.eaten_phase = 0u;
        arcade_game.sound_frightened |= 0x40u;
    }
    return 1u;
}

/* $267E: HL supplies a coordinate value to four fixed stores. */
void arcade_ghost_pixels_set(arcade_coord_t pixel)
{
    arcade_game.ghost_pixel[ARCADE_BLINKY] = pixel;
    arcade_game.ghost_pixel[ARCADE_PINKY] = pixel;
    arcade_game.ghost_pixel[ARCADE_INKY] = pixel;
    arcade_game.ghost_pixel[ARCADE_CLYDE] = pixel;
}

/* $2675..$268A: zero sprite positions, retaining all motion/control state. */
void arcade_positions_hide(void)
{
    arcade_game.fruit_pixel = arcade_unpack(0u);
    arcade_game.player_pixel = arcade_unpack(0u);
    arcade_ghost_pixels_set(arcade_unpack(0u));
}

/* $12D6..$12F8, genuinely shared by the original death-animation entries. */
static void arcade_death_image(uint8_t image, uint16_t until)
{
    if ((arcade_game.cabinet & arcade_game.current_player) != 0u) image |= 0xc0u;
    arcade_game.sprites[4].image = image;
    ++arcade_game.death_elapsed;
    if (arcade_game.death_elapsed == until) ++arcade_game.lethal;
}

/* $1291..$1375. The table has verified entries zero through sixteen.
 * Completion advances the original game_state; round restart is its caller. */
uint8_t arcade_death_tick(void)
{
    switch (arcade_game.lethal) {
    case 0u:
        return 1u;
    case 1u: case 2u: case 3u: case 4u:
        ++arcade_game.death_elapsed;
        if (arcade_game.death_elapsed == 120u) arcade_game.lethal = 5u;
        return 1u;
    case 5u:
        arcade_ghost_pixels_set(arcade_unpack(0u));
        arcade_death_image(0x34u, 180u);
        return 1u;
    case 6u:
        arcade_game.sound_effects |= 0x10u;
        arcade_death_image(0x35u, 195u);
        return 1u;
    case 7u:
        arcade_death_image(0x36u, 210u);
        return 1u;
    case 8u:
        arcade_death_image(0x37u, 225u);
        return 1u;
    case 9u:
        arcade_death_image(0x38u, 240u);
        return 1u;
    case 10u:
        arcade_death_image(0x39u, 255u);
        return 1u;
    case 11u:
        arcade_death_image(0x3au, 270u);
        return 1u;
    case 12u:
        arcade_death_image(0x3bu, 285u);
        return 1u;
    case 13u:
        arcade_death_image(0x3cu, 300u);
        return 1u;
    case 14u:
        arcade_death_image(0x3du, 315u);
        return 1u;
    case 15u:
        arcade_game.sound_effects = 0x20u;
        arcade_death_image(0x3eu, 345u);
        return 1u;
    case 16u:
        arcade_game.sprites[4].image = 0x3fu;
        ++arcade_game.death_elapsed;
        if (arcade_game.death_elapsed != 440u) return 1u;
        --arcade_game.lives;
        --arcade_game.displayed_lives;
        arcade_positions_hide();
        ++arcade_game.game_state;
        return 1u;
    default:
        return 0u;
    }
}

/* $0EAD..$0EFC. Each threshold is tested for exact equality, and each fruit
 * is produced only once. This is deterministic; no RNG call occurs here. */
void arcade_fruit_spawn(void)
{
    uint8_t level;
    if (arcade_game.lethal != 0u || arcade_game.fruit_points != 0u) return;
    if (arcade_game.dots_eaten == 70u) {
        if (arcade_game.fruit_spawned[0] != 0u) return;
        ++arcade_game.fruit_spawned[0];
    } else if (arcade_game.dots_eaten == 170u) {
        if (arcade_game.fruit_spawned[1] != 0u) return;
        ++arcade_game.fruit_spawned[1];
    } else return;
    arcade_game.fruit_pixel = arcade_unpack(0x8094u);
    level = arcade_game.level < 20u ? arcade_game.level : 20u;
    arcade_game.sprites[5].image = arcade_fruit_profiles[level][0];
    arcade_game.sprites[5].color = arcade_fruit_profiles[level][1];
    arcade_game.fruit_points = arcade_fruit_profiles[level][2];
    /* Full-table fallthrough runs ADC A,D; INC B; NOP before RET. Its scratch
     * registers/flags have no further game-memory effect at this call site. */
    (void)arcade_timed_add(0x8au, 4u, 0u);
}

/* Timed callback4 enters at $1000, the AF byte that the listing also decodes
 * inside LD(HL),AF at $0FFF. These bytes agree: it is a real XOR A entry. */
void arcade_fruit_expire(void)
{
    arcade_game.fruit_points = 0u;
    arcade_fruit_clear();
}

/* Timed callback5, $100B..$1016. Queued caption requests retain their order. */
void arcade_fruit_caption_expire(void)
{
    arcade_queue_push(28u, 0x9bu);
    if (arcade_game.game_mode != 1u) arcade_queue_push(28u, 0xa2u);
}

/* -------------------------------------------------------------------------
 * Round initialization and saved-player state.
 * ------------------------------------------------------------------------- */

/* Queued command 4, $253D..$2674. Zero selects normal round placement;
 * every nonzero parameter selects the alternate/demo placement. Neither
 * branch clears the rest of actor state. In particular the alternate branch
 * retains the fruit position, and both retain speed-mask positions.
 */
void arcade_actor_init(uint8_t parameter)
{
    arcade_game.sprites[0].image = 0x20u;
    arcade_game.sprites[0].color = 1u;
    arcade_game.sprites[1].image = 0x20u;
    arcade_game.sprites[1].color = 3u;
    arcade_game.sprites[2].image = 0x20u;
    arcade_game.sprites[2].color = 5u;
    arcade_game.sprites[3].image = 0x20u;
    arcade_game.sprites[3].color = 7u;
    arcade_game.sprites[4].image = 0x2cu;
    arcade_game.sprites[4].color = 9u;
    arcade_game.sprites[5].image = 0x3fu;
    arcade_game.sprites[5].color = 0u;
    if (parameter == 0u) {
        arcade_game.ghost_pixel[ARCADE_BLINKY].row = 0x64u;
        arcade_game.ghost_pixel[ARCADE_BLINKY].column = 0x80u;
        arcade_game.ghost_tile[ARCADE_BLINKY].row = 0x2cu;
        arcade_game.ghost_tile[ARCADE_BLINKY].column = 0x2eu;
        arcade_game.ghost_direction[ARCADE_BLINKY] = ARCADE_LEFT;
        arcade_game.ghost_pixel[ARCADE_PINKY].row = 0x7cu;
        arcade_game.ghost_pixel[ARCADE_PINKY].column = 0x80u;
        arcade_game.ghost_tile[ARCADE_PINKY].row = 0x2fu;
        arcade_game.ghost_tile[ARCADE_PINKY].column = 0x2eu;
        arcade_game.ghost_direction[ARCADE_PINKY] = ARCADE_DOWN;
        arcade_game.ghost_pixel[ARCADE_INKY].row = 0x7cu;
        arcade_game.ghost_pixel[ARCADE_INKY].column = 0x90u;
        arcade_game.ghost_tile[ARCADE_INKY].row = 0x2fu;
        arcade_game.ghost_tile[ARCADE_INKY].column = 0x30u;
        arcade_game.ghost_direction[ARCADE_INKY] = ARCADE_UP;
        arcade_game.ghost_pixel[ARCADE_CLYDE].row = 0x7cu;
        arcade_game.ghost_pixel[ARCADE_CLYDE].column = 0x70u;
        arcade_game.ghost_tile[ARCADE_CLYDE].row = 0x2fu;
        arcade_game.ghost_tile[ARCADE_CLYDE].column = 0x2cu;
        arcade_game.ghost_direction[ARCADE_CLYDE] = ARCADE_UP;
        arcade_game.player_pixel.row = 0xc4u;
        arcade_game.player_pixel.column = 0x80u;
        arcade_game.player_tile.row = 0x38u;
        arcade_game.player_tile.column = 0x2eu;
        arcade_game.fruit_pixel.row = 0u;
        arcade_game.fruit_pixel.column = 0u;
    } else {
        arcade_game.ghost_pixel[ARCADE_BLINKY].row = 0x94u;
        arcade_game.ghost_pixel[ARCADE_BLINKY].column = 0u;
        arcade_game.ghost_tile[ARCADE_BLINKY].row = 0x32u;
        arcade_game.ghost_tile[ARCADE_BLINKY].column = 0x1eu;
        arcade_game.ghost_direction[ARCADE_BLINKY] = ARCADE_LEFT;
        arcade_game.ghost_pixel[ARCADE_PINKY].row = 0x94u;
        arcade_game.ghost_pixel[ARCADE_PINKY].column = 0u;
        arcade_game.ghost_tile[ARCADE_PINKY].row = 0x32u;
        arcade_game.ghost_tile[ARCADE_PINKY].column = 0x1eu;
        arcade_game.ghost_direction[ARCADE_PINKY] = ARCADE_LEFT;
        arcade_game.ghost_pixel[ARCADE_INKY].row = 0x94u;
        arcade_game.ghost_pixel[ARCADE_INKY].column = 0u;
        arcade_game.ghost_tile[ARCADE_INKY].row = 0x32u;
        arcade_game.ghost_tile[ARCADE_INKY].column = 0x1eu;
        arcade_game.ghost_direction[ARCADE_INKY] = ARCADE_LEFT;
        arcade_game.ghost_pixel[ARCADE_CLYDE].row = 0x94u;
        arcade_game.ghost_pixel[ARCADE_CLYDE].column = 0u;
        arcade_game.ghost_tile[ARCADE_CLYDE].row = 0x32u;
        arcade_game.ghost_tile[ARCADE_CLYDE].column = 0x1eu;
        arcade_game.ghost_direction[ARCADE_CLYDE] = ARCADE_LEFT;
        arcade_game.player_pixel.row = 0x94u;
        arcade_game.player_pixel.column = 8u;
        arcade_game.player_tile.row = 0x32u;
        arcade_game.player_tile.column = 0x1fu;
    }
    arcade_game.ghost_pixel_tile[ARCADE_BLINKY] = arcade_game.ghost_tile[ARCADE_BLINKY];
    arcade_game.ghost_next_direction[ARCADE_BLINKY] = arcade_game.ghost_direction[ARCADE_BLINKY];
    arcade_game.ghost_step[ARCADE_BLINKY] = arcade_steps[arcade_game.ghost_direction[ARCADE_BLINKY]];
    arcade_game.ghost_next_step[ARCADE_BLINKY] = arcade_game.ghost_step[ARCADE_BLINKY];
    arcade_game.ghost_pixel_tile[ARCADE_PINKY] = arcade_game.ghost_tile[ARCADE_PINKY];
    arcade_game.ghost_next_direction[ARCADE_PINKY] = arcade_game.ghost_direction[ARCADE_PINKY];
    arcade_game.ghost_step[ARCADE_PINKY] = arcade_steps[arcade_game.ghost_direction[ARCADE_PINKY]];
    arcade_game.ghost_next_step[ARCADE_PINKY] = arcade_game.ghost_step[ARCADE_PINKY];
    arcade_game.ghost_pixel_tile[ARCADE_INKY] = arcade_game.ghost_tile[ARCADE_INKY];
    arcade_game.ghost_next_direction[ARCADE_INKY] = arcade_game.ghost_direction[ARCADE_INKY];
    arcade_game.ghost_step[ARCADE_INKY] = arcade_steps[arcade_game.ghost_direction[ARCADE_INKY]];
    arcade_game.ghost_next_step[ARCADE_INKY] = arcade_game.ghost_step[ARCADE_INKY];
    arcade_game.ghost_pixel_tile[ARCADE_CLYDE] = arcade_game.ghost_tile[ARCADE_CLYDE];
    arcade_game.ghost_next_direction[ARCADE_CLYDE] = arcade_game.ghost_direction[ARCADE_CLYDE];
    arcade_game.ghost_step[ARCADE_CLYDE] = arcade_steps[arcade_game.ghost_direction[ARCADE_CLYDE]];
    arcade_game.ghost_next_step[ARCADE_CLYDE] = arcade_game.ghost_step[ARCADE_CLYDE];
    arcade_game.player_direction = ARCADE_LEFT;
    arcade_game.player_next_direction = ARCADE_LEFT;
    arcade_game.player_step = arcade_steps[ARCADE_LEFT];
    arcade_game.player_next_step = arcade_game.player_step;
    arcade_game.player_pixel_tile = arcade_game.player_tile;
}

/* Queued command 5, $268B..$2697. DEC B / RET Z means parameter 1 alone
 * leaves Blinky's state untouched; zero wraps and takes the state=1 path.
 */
void arcade_house_seed(uint8_t parameter)
{
    arcade_game.house_pattern = 0x55u;
    if (parameter != 1u) arcade_game.ghost_state[ARCADE_BLINKY] = 1u;
}

/* $070E..$0723: parameter zero samples *(uint16_t at $4E0A); the caller
 * supplies that one byte. A nonzero parameter does not read this dependency.
 * The original six-times calculation wraps BEFORE adding the table base.
 */
uint16_t arcade_difficulty_address(uint8_t parameter, uint8_t sampled_selector)
{
    uint8_t selected = parameter != 0u ? parameter : sampled_selector;
    return (uint16_t)(0x0796u + (uint8_t)(selected * 6u));
}

/* Queued command $10, $070E..$0795, with the $0814/$083A copies expressed
 * as typed state writes. Supported selectors are 0..20 and their 128..148
 * aliases. Others stop BEFORE the first metadata read at $0724, leave state
 * unchanged, and require external data at arcade_difficulty_address(...).
 *
 * Success stops at $0792: synchronously perform the original $2BEA fruit-row
 * display before continuing the caller. This routine neither invents that
 * display nor resets elapsed phase clocks/counters that the original retains.
 */
uint8_t arcade_difficulty_setup(uint8_t parameter, uint8_t sampled_selector)
{
    uint8_t selected = parameter != 0u ? parameter : sampled_selector;
    uint8_t profile = (uint8_t)(selected & 0x7fu);
    uint8_t ghost;
    const uint8_t *metadata;
    const arcade_speed_profile_t *speed;
    if (profile >= 21u) return ARCADE_SETUP_NEED_METADATA;
    metadata = arcade_difficulty_profiles[profile];
    speed = &arcade_speed_profiles[metadata[0]];
    /* $0814 copies the player/Elroy prefix, repeats the same three ghost
     * masks for each fixed actor, then copies the seven phase thresholds. */
    arcade_game.player_patterns = speed->player;
    arcade_game.ghost_patterns[ARCADE_BLINKY] = speed->ghost;
    arcade_game.ghost_patterns[ARCADE_PINKY] = speed->ghost;
    arcade_game.ghost_patterns[ARCADE_INKY] = speed->ghost;
    arcade_game.ghost_patterns[ARCADE_CLYDE] = speed->ghost;
    arcade_game.phase_thresholds = speed->phase;
    arcade_game.difficulty_parameter = metadata[1];
    for (ghost = 0u; ghost < 3u; ++ghost)
        arcade_game.release_limits[ghost] = arcade_release_profiles[metadata[2]][ghost];
    arcade_game.threshold1 = arcade_elroy_profiles[metadata[3]][0];
    arcade_game.threshold2 = arcade_elroy_profiles[metadata[3]][1];
    arcade_game.frightened_duration = arcade_frightened_profiles[metadata[4]];
    arcade_game.starvation_limit = arcade_starvation_profiles[metadata[5]];
    return ARCADE_SETUP_DRAW_FRUIT_ROW;
}

/* Queued $11 clears the original $4D00..$4DFF gameplay domain. Its fields
 * form a contiguous native subrange, although their C layout is deliberately
 * independent of the Z80 addresses. Sprite output, task slots, clock and
 * saved player data are outside this domain and survive the reset. */
void arcade_round_clear(void)
{
    uint8_t *base = (uint8_t *)&arcade_game;
    uint8_t *cursor = base + offsetof(arcade_game_t, ghost_pixel);
    uint8_t *end = base + offsetof(arcade_game_t, game_mode);
    while (cursor != end) *cursor++ = 0u;
}

/* Original two-player saved state and round transitions. The active player's
 * fields remain direct canonical fields. There is exactly one inactive block,
 * as in the original, rather than two mirrored active objects. */


/* $0879..$0898. Reset only the original new-game fields; initial life counts
 * were already supplied by $0674. Both players start from this same state. */
void arcade_players_init(void)
{
    uint8_t i;
    arcade_game.current_player = 0u;
    arcade_game.difficulty_index = arcade_game.difficulty_start;
    arcade_game.fruit_spawned[0] = 0u;
    arcade_game.fruit_spawned[1] = 0u;
    arcade_game.dots_eaten = 0u;
    arcade_game.release_dots[0] = 0u;
    arcade_game.release_dots[1] = 0u;
    arcade_game.release_dots[2] = 0u;
    arcade_game.release_mode = 0u;
    arcade_game.level = 0u;
    arcade_pellets_init();
    arcade_game.saved_player.difficulty_index = arcade_game.difficulty_index;
    arcade_game.saved_player.fruit_spawned[0] = arcade_game.fruit_spawned[0];
    arcade_game.saved_player.fruit_spawned[1] = arcade_game.fruit_spawned[1];
    arcade_game.saved_player.dots_eaten = arcade_game.dots_eaten;
    arcade_game.saved_player.release_dots[0] = arcade_game.release_dots[0];
    arcade_game.saved_player.release_dots[1] = arcade_game.release_dots[1];
    arcade_game.saved_player.release_dots[2] = arcade_game.release_dots[2];
    arcade_game.saved_player.release_mode = arcade_game.release_mode;
    arcade_game.saved_player.level = arcade_game.level;
    arcade_game.saved_player.lives = arcade_game.lives;
    arcade_game.saved_player.displayed_lives = arcade_game.displayed_lives;
    for (i = 0u; i < 30u; ++i)
        arcade_game.saved_player.pellet_bits[i] = arcade_game.pellet_bits[i];
    for (i = 0u; i < 4u; ++i)
        arcade_game.saved_player.energizer_tiles[i] = arcade_game.energizer_tiles[i];
    ++arcade_game.game_state;
}

/* $0AA6..$0AC2 exchanges the active and inactive 46-byte blocks. Use native
 * fields rather than depending on host padding or pointer representation.
 * Only the original range loops remain loops; actor/player identity is fixed. */
void arcade_players_swap(void)
{
    uint8_t i, saved;
    saved = arcade_game.difficulty_index;
    arcade_game.difficulty_index = arcade_game.saved_player.difficulty_index;
    arcade_game.saved_player.difficulty_index = saved;
    for (i = 0u; i < 2u; ++i) {
        saved = arcade_game.fruit_spawned[i];
        arcade_game.fruit_spawned[i] = arcade_game.saved_player.fruit_spawned[i];
        arcade_game.saved_player.fruit_spawned[i] = saved;
    }
    saved = arcade_game.dots_eaten;
    arcade_game.dots_eaten = arcade_game.saved_player.dots_eaten;
    arcade_game.saved_player.dots_eaten = saved;
    for (i = 0u; i < 3u; ++i) {
        saved = arcade_game.release_dots[i];
        arcade_game.release_dots[i] = arcade_game.saved_player.release_dots[i];
        arcade_game.saved_player.release_dots[i] = saved;
    }
    saved = arcade_game.release_mode;
    arcade_game.release_mode = arcade_game.saved_player.release_mode;
    arcade_game.saved_player.release_mode = saved;
    saved = arcade_game.level;
    arcade_game.level = arcade_game.saved_player.level;
    arcade_game.saved_player.level = saved;
    saved = arcade_game.lives;
    arcade_game.lives = arcade_game.saved_player.lives;
    arcade_game.saved_player.lives = saved;
    saved = arcade_game.displayed_lives;
    arcade_game.displayed_lives = arcade_game.saved_player.displayed_lives;
    arcade_game.saved_player.displayed_lives = saved;
    for (i = 0u; i < 30u; ++i) {
        saved = arcade_game.pellet_bits[i];
        arcade_game.pellet_bits[i] = arcade_game.saved_player.pellet_bits[i];
        arcade_game.saved_player.pellet_bits[i] = saved;
    }
    for (i = 0u; i < 4u; ++i) {
        saved = arcade_game.energizer_tiles[i];
        arcade_game.energizer_tiles[i] = arcade_game.saved_player.energizer_tiles[i];
        arcade_game.saved_player.energizer_tiles[i] = saved;
    }
}

/* $0899..$08CC. Demo mode bypasses the first READY producer. */
void arcade_round_first_ready(void)
{
    if (arcade_game.game_mode == 1u) {
        arcade_game.game_state = 9u;
        return;
    }
    arcade_queue_push(17u, 0u);
    arcade_queue_push(28u, 0x83u);
    arcade_queue_push(4u, 0u);
    arcade_queue_push(5u, 0u);
    arcade_queue_push(16u, 0u);
    arcade_queue_push(26u, 0u);
    (void)arcade_timed_add(0x54u, 0u, 0u);
    (void)arcade_timed_add(0x54u, 6u, 0u);
    arcade_game.flip_screen = (uint8_t)(arcade_game.cabinet & arcade_game.current_player);
    ++arcade_game.game_state;
}

/* $090D..$093F: only a player who has exhausted all lives while the other
 * still lives gets the extra PLAYER n / GAME OVER delay before swapping. */
void arcade_round_after_death(void)
{
    arcade_game.release_mode = 1u;
    arcade_pellets_save();
    ++arcade_game.game_state;
    if (arcade_game.lives == 0u && arcade_game.two_players != 0u &&
        arcade_game.saved_player.lives != 0u) {
        arcade_queue_push(28u, (uint8_t)(arcade_game.current_player + 3u));
        arcade_queue_push(28u, 5u);
        (void)arcade_timed_add(0x54u, 0u, 0u);
        return;
    }
    ++arcade_game.game_state;
}

/* $0940..$0971. A surviving inactive player takes the next turn even when
 * the active player also has lives. Scores stay in their fixed player slots. */
void arcade_round_next_player(void)
{
    if (arcade_game.two_players != 0u && arcade_game.saved_player.lives != 0u) {
        arcade_players_swap();
        arcade_game.current_player ^= 1u;
    } else if (arcade_game.lives == 0u) {
        arcade_credits_display();
        arcade_queue_push(28u, 5u);
        (void)arcade_timed_add(0x54u, 0u, 0u);
        ++arcade_game.game_state;
        return;
    }
    arcade_game.game_state = 9u;
}

/* $0972..$0987. Frontend policy may hold a direct-start session at GAME
 * OVER before calling this; the original return itself enters attract mode. */
void arcade_round_return_to_attract(void)
{
    arcade_game.game_substate = 0u;
    arcade_game.game_state = 0u;
    arcade_game.two_players = 0u;
    arcade_game.current_player = 0u;
    arcade_game.flip_screen = 0u;
    arcade_game.game_mode = 1u;
}

/* $0988..$09D1, also called by $0AA0 after a new level. The non-game path
 * additionally queues GAME OVER and the original credits display command. */
void arcade_round_restore(void)
{
    arcade_queue_push(0u, 1u);
    arcade_queue_push(1u, 1u);
    arcade_queue_push(2u, 0u);
    arcade_queue_push(17u, 0u);
    arcade_queue_push(19u, 0u);
    arcade_queue_push(3u, 0u);
    arcade_queue_push(4u, 0u);
    arcade_queue_push(5u, 0u);
    arcade_queue_push(16u, 0u);
    arcade_queue_push(26u, 0u);
    arcade_queue_push(28u, 6u);
    if (arcade_game.game_mode != 3u) {
        arcade_queue_push(28u, 5u);
        arcade_queue_push(29u, 0u);
    }
    (void)arcade_timed_add(0x54u, 0u, 0u);
    if (arcade_game.game_mode != 1u)
        (void)arcade_timed_add(0x54u, 6u, 0u);
    arcade_game.flip_screen = (uint8_t)(arcade_game.cabinet & arcade_game.current_player);
    ++arcade_game.game_state;
}

/* -------------------------------------------------------------------------
 * Sprite animation, palette and hardware staging.
 * ------------------------------------------------------------------------- */

/* $0E23..$0E35. Only exact eight resets the byte, including malformed inputs. */
void arcade_animation_tick(void)
{
    ++arcade_game.animation_clock;
    if (arcade_game.animation_clock != 8u) return;
    arcade_game.animation_clock = 0u;
    arcade_game.animation_frame ^= 1u;
}

/* $0AC3..$0BD5: the original four fixed palette paths. The counter is set to
 * fourteen before work, then decremented at the shared end, yielding thirteen.
 * The player's exact color/sound-bit behavior is retained, not normalized. */
void arcade_palette_tick(void)
{
    if (arcade_game.selected != 0u) return;
    if (arcade_game.frightened_phase == 0u) {
        arcade_game.frightened_phase = 14u;
        if (arcade_game.frightened != 0u && arcade_game.frightened_remaining < 256u) {
            arcade_game.sound_frightened |= 0x80u;
            if (arcade_game.sprites[4].color == 9u) arcade_game.sound_frightened &= 0x7fu;
            arcade_game.sprites[4].color = 9u;
        }
        if (arcade_game.ghost_frightened[ARCADE_BLINKY] == 0u)
            arcade_game.sprites[ARCADE_BLINKY].color = 1u;
        else if (arcade_game.frightened_remaining < 256u)
            arcade_game.sprites[ARCADE_BLINKY].color = arcade_game.sprites[ARCADE_BLINKY].color == 0x11u ? 0x12u : 0x11u;
        if (arcade_game.ghost_frightened[ARCADE_PINKY] == 0u)
            arcade_game.sprites[ARCADE_PINKY].color = 3u;
        else if (arcade_game.frightened_remaining < 256u)
            arcade_game.sprites[ARCADE_PINKY].color = arcade_game.sprites[ARCADE_PINKY].color == 0x11u ? 0x12u : 0x11u;
        if (arcade_game.ghost_frightened[ARCADE_INKY] == 0u)
            arcade_game.sprites[ARCADE_INKY].color = 5u;
        else if (arcade_game.frightened_remaining < 256u)
            arcade_game.sprites[ARCADE_INKY].color = arcade_game.sprites[ARCADE_INKY].color == 0x11u ? 0x12u : 0x11u;
        if (arcade_game.ghost_frightened[ARCADE_CLYDE] == 0u)
            arcade_game.sprites[ARCADE_CLYDE].color = 7u;
        else if (arcade_game.frightened_remaining < 256u)
            arcade_game.sprites[ARCADE_CLYDE].color = arcade_game.sprites[ARCADE_CLYDE].color == 0x11u ? 0x12u : 0x11u;
    }
    --arcade_game.frightened_phase;
}

/* $0BD6..$0C0C, called after normal/frightened palettes. */
void arcade_eyes_palette_tick(void)
{
    uint8_t color = arcade_game.game_substate == 0x22u ? 0u : 0x19u;
    if (arcade_game.ghost_inactive[ARCADE_BLINKY] != 0u) arcade_game.sprites[ARCADE_BLINKY].color = color;
    if (arcade_game.ghost_inactive[ARCADE_PINKY] != 0u) arcade_game.sprites[ARCADE_PINKY].color = color;
    if (arcade_game.ghost_inactive[ARCADE_INKY] != 0u) arcade_game.sprites[ARCADE_INKY].color = color;
    if (arcade_game.ghost_inactive[ARCADE_CLYDE] != 0u) arcade_game.sprites[ARCADE_CLYDE].color = color;
}

/* $0C0D..$0C41. Color RAM is a distinct platform window. Read one source
 * color before issuing the original ordered set of stores. */
void arcade_energizer_blink(void)
{
    uint8_t color;
    ++arcade_game.energizer_blink_clock;
    if (arcade_game.energizer_blink_clock != 10u) return;
    arcade_game.energizer_blink_clock = 0u;
    if (arcade_game.game_state == 3u) {
        color = ARCADE_COLOR_READ(0x4464u) == 0x10u ? 0u : 0x10u;
        ARCADE_COLOR_WRITE(0x4464u, color);
        ARCADE_COLOR_WRITE(0x4478u, color);
        ARCADE_COLOR_WRITE(0x4784u, color);
        ARCADE_COLOR_WRITE(0x4798u, color);
    } else {
        color = ARCADE_COLOR_READ(0x4732u) == 0x10u ? 0u : 0x10u;
        ARCADE_COLOR_WRITE(0x4732u, color);
        ARCADE_COLOR_WRITE(0x4678u, color);
    }
}

/* $039D..$03C7: position the four large-player quarters before converting
 * actor coordinates to sprite registers. All offsets wrap as original bytes. */
void arcade_intermission_sprite_positions(void)
{
    if (arcade_game.intermission1_state < 5u) return;
    arcade_game.ghost_pixel[3].row = arcade_game.player_pixel.row;
    arcade_game.fruit_pixel.row = arcade_game.player_pixel.row;
    arcade_game.ghost_pixel[1].row = (uint8_t)(arcade_game.player_pixel.row - 16u);
    arcade_game.ghost_pixel[2].row = (uint8_t)(arcade_game.player_pixel.row - 16u);
    arcade_game.ghost_pixel[1].column = (uint8_t)(arcade_game.player_pixel.column + 8u);
    arcade_game.ghost_pixel[3].column = (uint8_t)(arcade_game.player_pixel.column + 8u);
    arcade_game.ghost_pixel[2].column = (uint8_t)(arcade_game.player_pixel.column - 8u);
    arcade_game.fruit_pixel.column = (uint8_t)(arcade_game.player_pixel.column - 8u);
}

/* $141F/$1490..$171C: sprite coordinates and normal/cinematic image selection.
 * Original cinematic overrides run after ordinary images, before cabinet flips.
 * Directions are the original live-game domain 0..3. */
void arcade_sprite_update(void)
{
    uint8_t flipped = (uint8_t)(arcade_game.cabinet & arcade_game.current_player);
    uint8_t frame;
    uint8_t image;
    if (flipped == 0u) {
        arcade_game.sprite_pixel[0].column = (uint8_t)(~arcade_game.ghost_pixel[0].row + 9u);
        arcade_game.sprite_pixel[0].row = (uint8_t)(arcade_game.ghost_pixel[0].column + 6u);
        arcade_game.sprite_pixel[1].column = (uint8_t)(~arcade_game.ghost_pixel[1].row + 9u);
        arcade_game.sprite_pixel[1].row = (uint8_t)(arcade_game.ghost_pixel[1].column + 6u);
        arcade_game.sprite_pixel[2].column = (uint8_t)(~arcade_game.ghost_pixel[2].row + 9u);
        arcade_game.sprite_pixel[2].row = (uint8_t)(arcade_game.ghost_pixel[2].column + 7u);
        arcade_game.sprite_pixel[3].column = (uint8_t)(~arcade_game.ghost_pixel[3].row + 9u);
        arcade_game.sprite_pixel[3].row = (uint8_t)(arcade_game.ghost_pixel[3].column + 7u);
        arcade_game.sprite_pixel[4].column = (uint8_t)(~arcade_game.player_pixel.row + 9u);
        arcade_game.sprite_pixel[4].row = (uint8_t)(arcade_game.player_pixel.column + 7u);
        arcade_game.sprite_pixel[5].column = (uint8_t)(~arcade_game.fruit_pixel.row + 9u);
        arcade_game.sprite_pixel[5].row = (uint8_t)(arcade_game.fruit_pixel.column + 7u);
    } else {
        arcade_game.sprite_pixel[0].column = (uint8_t)(arcade_game.ghost_pixel[0].row + 8u);
        arcade_game.sprite_pixel[0].row = (uint8_t)(~arcade_game.ghost_pixel[0].column + 7u);
        arcade_game.sprite_pixel[1].column = (uint8_t)(arcade_game.ghost_pixel[1].row + 8u);
        arcade_game.sprite_pixel[1].row = (uint8_t)(~arcade_game.ghost_pixel[1].column + 7u);
        arcade_game.sprite_pixel[2].column = (uint8_t)(arcade_game.ghost_pixel[2].row + 8u);
        arcade_game.sprite_pixel[2].row = (uint8_t)(~arcade_game.ghost_pixel[2].column + 8u);
        arcade_game.sprite_pixel[3].column = (uint8_t)(arcade_game.ghost_pixel[3].row + 8u);
        arcade_game.sprite_pixel[3].row = (uint8_t)(~arcade_game.ghost_pixel[3].column + 8u);
        arcade_game.sprite_pixel[4].column = (uint8_t)(arcade_game.player_pixel.row + 8u);
        arcade_game.sprite_pixel[4].row = (uint8_t)(~arcade_game.player_pixel.column + 8u);
        arcade_game.sprite_pixel[5].column = (uint8_t)(arcade_game.fruit_pixel.row + 8u);
        arcade_game.sprite_pixel[5].row = (uint8_t)(~arcade_game.fruit_pixel.column + 8u);
    }
    if (arcade_game.lethal == 0u && arcade_game.selected == 0u) {
        switch (arcade_game.player_direction) {
        case ARCADE_RIGHT:
            frame = arcade_game.player_pixel.column & 7u;
            image = frame >= 6u ? 0x30u : (frame >= 4u ? 0x2eu : (frame >= 2u ? 0x2cu : 0x2eu));
            break;
        case ARCADE_DOWN:
            frame = arcade_game.player_pixel.row & 7u;
            image = frame >= 6u ? 0x2fu : (frame >= 4u ? 0x2du : (frame >= 2u ? 0x2fu : 0x30u));
            break;
        case ARCADE_LEFT:
            frame = arcade_game.player_pixel.column & 7u;
            image = frame >= 6u ? 0xaeu : (frame >= 4u ? 0xacu : (frame >= 2u ? 0xaeu : 0xb0u));
            break;
        default: /* ARCADE_UP */
            frame = arcade_game.player_pixel.row & 7u;
            image = frame >= 6u ? 0x30u : (frame >= 4u ? 0x6fu : (frame >= 2u ? 0x6du : 0x6fu));
            break;
        }
        if (flipped != 0u) {
            if ((image & 0xc0u) == 0u) image |= 0xc0u;
            else if (arcade_game.player_direction == ARCADE_LEFT && (image & 0x80u) != 0u) image ^= 0xc0u;
            else if (arcade_game.player_direction == ARCADE_UP && (image & 0x40u) != 0u) image ^= 0xc0u;
        }
        arcade_game.sprites[4].image = image;
    }
    if (arcade_game.lethal != 0u || arcade_game.selected == 0u) {
        frame = arcade_game.animation_frame;
        arcade_game.sprites[0].image = (uint8_t)(0x1cu + frame);
        arcade_game.sprites[1].image = (uint8_t)(0x1cu + frame);
        arcade_game.sprites[2].image = (uint8_t)(0x1cu + frame);
        arcade_game.sprites[3].image = (uint8_t)(0x1cu + frame);
        if (arcade_game.ghost_inactive[0] != 0u || arcade_game.ghost_frightened[0] == 0u)
            arcade_game.sprites[0].image = (uint8_t)(arcade_game.ghost_next_direction[0] * 2u + frame + 0x20u);
        if (arcade_game.ghost_inactive[1] != 0u || arcade_game.ghost_frightened[1] == 0u)
            arcade_game.sprites[1].image = (uint8_t)(arcade_game.ghost_next_direction[1] * 2u + frame + 0x20u);
        if (arcade_game.ghost_inactive[2] != 0u || arcade_game.ghost_frightened[2] == 0u)
            arcade_game.sprites[2].image = (uint8_t)(arcade_game.ghost_next_direction[2] * 2u + frame + 0x20u);
        if (arcade_game.ghost_inactive[3] != 0u || arcade_game.ghost_frightened[3] == 0u)
            arcade_game.sprites[3].image = (uint8_t)(arcade_game.ghost_next_direction[3] * 2u + frame + 0x20u);
    }
    /* $15E6: the four large-player quarters use the existing ghost/fruit
     * sprite slots. Preserve their original image ordering and color writes. */
    if (arcade_game.intermission1_state >= 5u) {
        frame = arcade_game.player_pixel.column & 15u;
        image = frame >= 12u ? 0x18u : (frame >= 8u ? 0x14u : (frame >= 4u ? 0x10u : 0x14u));
        arcade_game.sprites[1].image = image;
        arcade_game.sprites[2].image = (uint8_t)(image + 1u);
        arcade_game.sprites[3].image = (uint8_t)(image + 2u);
        arcade_game.sprites[5].image = (uint8_t)(image + 3u);
        arcade_game.sprites[4].image = 0x3fu;
        arcade_game.sprites[1].color = 0x16u;
        arcade_game.sprites[2].color = 0x16u;
        arcade_game.sprites[3].color = 0x16u;
        arcade_game.sprites[5].color = 0x16u;
    }
    /* $162D: hide the departed player; Blinky reveals the torn costume. */
    if (arcade_game.intermission2_state != 0u) {
        if (arcade_game.player_pixel_tile.column == 0x3du)
            arcade_game.sprites[4].color = 0u;
        if (arcade_game.intermission2_state >= 10u) {
            arcade_game.sprites[0].image = arcade_game.intermission2_state >= 12u ? 0x33u : 0x32u;
            arcade_game.sprites[0].color = 0x1du;
        }
    }
    /* $1652: bare Blinky and his trailing costume share the original two
     * slots; the costume alternates on the actor column's bit3. */
    if (arcade_game.intermission3_state != 0u) {
        if (arcade_game.player_pixel_tile.column == 0x3du)
            arcade_game.sprites[4].color = 0u;
        arcade_game.sprites[0].image = (uint8_t)(arcade_game.animation_frame + 8u);
        if (arcade_game.intermission3_state >= 3u) {
            image = (uint8_t)(((arcade_game.ghost_pixel[0].column & 8u) >> 3) + 0x0au);
            arcade_game.sprites[5].image = image;
            arcade_game.sprites[0].image = (uint8_t)(image + 2u);
            arcade_game.sprites[5].color = 0x1eu;
        }
    }
    if (flipped != 0u) {
        arcade_game.sprites[0].image |= 0xc0u;
        arcade_game.sprites[1].image |= 0xc0u;
        arcade_game.sprites[2].image |= 0xc0u;
        arcade_game.sprites[3].image |= 0xc0u;
        arcade_game.sprites[5].image |= 0xc0u;
    }
}

/* $00D5..$018B: copy, encode, priority-swap, then present six register pairs.
 * While eaten_phase==1, selected is the original live-game domain1..4. */
void arcade_sprite_stage(void)
{
#ifdef EB_HW_SPRITE_WRITE
    /* Resolve the two priority swaps in reverse order for each destination.
     * Send the logical pose, including flip bits, before board encoding.
     * The rotated display uses row for horizontal and column for vertical. */
    uint8_t slot;
    for (slot = 0u; slot < 6u; ++slot) {
        uint8_t actor = slot;
        if (arcade_game.frightened != 0u) {
            if (slot == 0u) actor = 4u;
            else if (slot == 4u) actor = 0u;
        }
        if (arcade_game.eaten_phase == 1u) {
            uint8_t picked = (uint8_t)(arcade_game.selected - 1u);
            if (actor == 1u) actor = picked;
            else if (actor == picked) actor = 1u;
        }
        EB_HW_SPRITE_WRITE(slot, arcade_game.sprite_pixel[actor].row,
            arcade_game.sprite_pixel[actor].column, arcade_game.sprites[actor].image,
            arcade_game.sprites[actor].color);
    }
#else
    uint8_t i;
    arcade_sprite_t sprite;
    arcade_coord_t pixel;
    /* The board rotates six fixed image registers at $00E4..$0113.
     * Keep the slot numbers constant so each pair uses direct addressing. */
#define ARCADE_STAGE(n) do { \
        uint8_t image = arcade_game.sprites[n].image; \
        arcade_sprite_output[n].image = (uint8_t)((image << 2) | (image >> 6)); \
        arcade_sprite_output[n].color = arcade_game.sprites[n].color; \
        arcade_sprite_output_pixel[n] = arcade_game.sprite_pixel[n]; \
    } while (0)
    ARCADE_STAGE(0);
    ARCADE_STAGE(1);
    ARCADE_STAGE(2);
    ARCADE_STAGE(3);
    ARCADE_STAGE(4);
    ARCADE_STAGE(5);
#undef ARCADE_STAGE
    if (arcade_game.eaten_phase == 1u) {
        i = (uint8_t)(arcade_game.selected - 1u);
        arcade_sprite_t *picked = &arcade_sprite_output[i];
        arcade_coord_t *location = &arcade_sprite_output_pixel[i];
        sprite = arcade_sprite_output[1];
        arcade_sprite_output[1] = *picked;
        *picked = sprite;
        pixel = arcade_sprite_output_pixel[1];
        arcade_sprite_output_pixel[1] = *location;
        *location = pixel;
    }
    if (arcade_game.frightened != 0u) {
        sprite = arcade_sprite_output[0];
        arcade_sprite_output[0] = arcade_sprite_output[4];
        arcade_sprite_output[4] = sprite;
        pixel = arcade_sprite_output_pixel[0];
        arcade_sprite_output_pixel[0] = arcade_sprite_output_pixel[4];
        arcade_sprite_output_pixel[4] = pixel;
    }
#endif
}

/* -------------------------------------------------------------------------
 * Sound engine and hardware staging.
 * ------------------------------------------------------------------------- */

/* $0E6C..$0EAC: the upper three control bits survive each normal siren update. */
void arcade_siren_tick(void)
{
    uint8_t siren;
    if (arcade_game.lethal != 0u) {
        arcade_game.sound_frightened = 0u;
        return;
    }
    if (arcade_game.dots_eaten >= 228u) siren = 0x10u;
    else if (arcade_game.dots_eaten >= 212u) siren = 8u;
    else if (arcade_game.dots_eaten >= 180u) siren = 4u;
    else if (arcade_game.dots_eaten >= 116u) siren = 2u;
    else siren = 1u;
    arcade_game.sound_frightened = (uint8_t)((arcade_game.sound_frightened & 0xe0u) | siren);
}

/* $2EE8: the original stores full rotated bytes; the physical WSG takes
 * only each low nibble. Preserve the bytes in the canonical register shadow. */
static void arcade_sound_frequency(uint8_t *output, uint16_t frequency)
{
    uint8_t low = (uint8_t)frequency;
    uint8_t high = (uint8_t)(frequency >> 8);
    output[0] = low;
    output[1] = (uint8_t)((low >> 4) | (low << 4));
    output[2] = high;
    output[3] = (uint8_t)((high >> 4) | (high << 4));
}

/* $2F22..$2F54. The otherwise-unused envelope entries5..15 point to RET
 * instructions. The table-dispatch accumulator then contains the target's
 * low byte, which is the original return value even for such raw states. */
static uint8_t arcade_sound_envelope(uint8_t envelope, uint8_t *volume)
{
    uint8_t mask;
    if (envelope == 0u) return *volume;
    if (envelope >= 5u) return (uint8_t)(0x45u + envelope);
    /*@ prove(envelope >= 1u && envelope < 5u); @*/
    mask = envelope == 1u ? 0u : (uint8_t)((1u << (envelope - 1u)) - 1u);
    if ((arcade_game.clock.forward & mask) != 0u) return *volume;
    if ((*volume & 15u) == 0u) return 0u;
    *volume = (uint8_t)((*volume & 15u) - 1u);
    return *volume;
}

/* $2DEE..$2F54 shared effects algorithm. The three callers retain fixed
 * original state and table bases; these pointers represent the genuine
 * variable IX/IY routine boundary, not an interchangeable game-state API. */
static uint8_t arcade_sound_effect(arcade_effect_t *state, uint8_t *commands,
                                   uint8_t *output, uint8_t table_base,
                                   uint8_t initial_clear_mask)
{
    uint8_t selected, index, clear_mask, shifted;
    uint16_t frequency;
    for (;;) {
        if (*commands == 0u) {
            if (state->active != 0u) {
                state->active = state->phase = state->frequency = state->volume = 0u;
                arcade_sound_frequency(output, 0u);
            }
            return 0u;
        }
        selected = 0x80u;
        index = 7u;
        while ((*commands & selected) == 0u) { selected >>= 1; --index; }
        clear_mask = selected;
        if ((state->active & selected) == 0u) {
            uint8_t cursor = (uint8_t)(table_base + (uint8_t)(index << 3));
            state->active = selected;
            state->waveform = arcade_effect_data[cursor];
            state->initial_frequency = arcade_effect_data[(uint8_t)(cursor + 1u)];
            state->frequency_step = arcade_effect_data[(uint8_t)(cursor + 2u)];
            state->period = arcade_effect_data[(uint8_t)(cursor + 3u)];
            state->frequency_delta = arcade_effect_data[(uint8_t)(cursor + 4u)];
            state->repeats = arcade_effect_data[(uint8_t)(cursor + 5u)];
            state->initial_volume = arcade_effect_data[(uint8_t)(cursor + 6u)];
            state->volume_delta = arcade_effect_data[(uint8_t)(cursor + 7u)];
            state->countdown = (uint8_t)(state->period & 0x7fu);
            state->frequency = state->initial_frequency;
            state->envelope = (uint8_t)(state->initial_volume >> 4);
            if ((state->envelope & 8u) == 0u) {
                state->volume = state->initial_volume;
                state->phase = 0u;
            }
            /* LDIR at $2E45 leaves E equal to low(IX+11), not selected.
             * Preserve that mask if a freshly initialized effect expires. */
            clear_mask = initial_clear_mask;
        }
        state->countdown = (uint8_t)(state->countdown - 1u);
        if (state->countdown == 0u) {
            if (state->repeats != 0u) {
                state->repeats = (uint8_t)(state->repeats - 1u);
                if (state->repeats == 0u) {
                    *commands = (uint8_t)(*commands & (uint8_t)~clear_mask);
                    continue;
                }
            }
            state->countdown = (uint8_t)(state->period & 0x7fu);
            if ((state->period & 0x80u) != 0u) {
                uint8_t previous = state->phase;
                state->frequency_step = (uint8_t)(0u - state->frequency_step);
                state->phase = (uint8_t)(state->phase | 1u);
                if ((previous & 1u) == 0u) break;
                state->phase = (uint8_t)(state->phase & 0xfeu);
            }
            state->initial_frequency = (uint8_t)(state->initial_frequency + state->frequency_delta);
            state->frequency = state->initial_frequency;
            state->initial_volume = (uint8_t)(state->initial_volume + state->volume_delta);
            if ((state->envelope & 8u) == 0u) state->volume = state->initial_volume;
        }
        break;
    }
    state->frequency = (uint8_t)(state->frequency + state->frequency_step);
    frequency = state->frequency;
    shifted = (uint8_t)((state->waveform >> 4) & 7u);
    /*@ prove(shifted <= 7u); @*/
    frequency = (uint16_t)(frequency << shifted);
    arcade_sound_frequency(output, frequency);
    return arcade_sound_envelope(state->envelope, &state->volume);
}

static void arcade_sound_song_clear(arcade_song_t *state, uint8_t *output)
{
    if (state->active != 0u) {
        state->active = state->note = state->frequency = state->volume = 0u;
        arcade_sound_frequency(output, 0u);
    }
}

/* $2D44..$2DED and $2F55..$2FB9. F0..F4/FF are music-format controls,
 * not CPU instructions. Their stream offsets are normalized in the data.
 * Reachable original song command masks are0..3, and envelope modes0..15. */
static uint8_t arcade_sound_song(arcade_song_t *state, uint8_t *commands,
                                 uint8_t *output, const uint16_t starts[2])
{
    uint8_t selected, value, shifted;
    uint8_t read_next = 1u;
    uint16_t frequency;
    if (*commands == 0u) {
        arcade_sound_song_clear(state, output);
        return 0u;
    }
    if ((*commands & 0xfcu) != 0u) { arcade_game.runtime_fault = 6u; return 0u; }
    selected = (*commands & 2u) != 0u ? 2u : 1u;
    if ((state->active & selected) == 0u) {
        state->active = selected;
        state->cursor = starts[selected == 2u ? 1u : 0u];
    } else {
        state->countdown = (uint8_t)(state->countdown - 1u);
        if (state->countdown != 0u) read_next = 0u;
    }
    if (read_next != 0u) {
        for (;;) {
            if (state->cursor >= sizeof arcade_music_data) {
                arcade_game.runtime_fault = 7u;
                return 0u;
            }
            value = arcade_music_data[state->cursor++];
            if (value < 0xf0u) break;
            if (value >= 0xf1u && value <= 0xf4u && state->cursor >= sizeof arcade_music_data) {
                arcade_game.runtime_fault = 7u;
                return 0u;
            }
            switch (value) {
            case 0xf0u:
                if ((uint16_t)(state->cursor + 1u) >= sizeof arcade_music_data) {
                    arcade_game.runtime_fault = 7u;
                    return 0u;
                }
                state->cursor = (uint16_t)((uint16_t)arcade_music_data[state->cursor] |
                    ((uint16_t)arcade_music_data[state->cursor + 1u] << 8));
                break;
            case 0xf1u:
                state->waveform = arcade_music_data[state->cursor++];
                break;
            case 0xf2u:
                state->shift = arcade_music_data[state->cursor++];
                break;
            case 0xf3u:
                state->initial_volume = arcade_music_data[state->cursor++];
                break;
            case 0xf4u:
                state->envelope = arcade_music_data[state->cursor++];
                break;
            case 0xffu:
                *commands = (uint8_t)(*commands & (uint8_t)~state->active);
                arcade_sound_song_clear(state, output);
                /* The original returns to its parser continuation after FF.
                 * It consumes the following stream through its next note. */
                break;
            default:
                break; /* F5..FE are original RET entries. */
            }
        }
        if ((value & 0x1fu) != 0u) state->note = value;
        state->volume = (state->envelope & 8u) != 0u ? 0u : state->initial_volume;
        state->countdown = arcade_effect_data[(uint8_t)(0x80u + (value >> 5))];
        if ((value & 0x1fu) != 0u)
            state->frequency = arcade_effect_data[(uint8_t)(0x88u + (value & 15u))];
    }
    shifted = (uint8_t)(state->shift + ((state->note & 0x10u) != 0u ? 1u : 0u));
    frequency = shifted < 16u ? (uint16_t)((uint16_t)state->frequency << shifted) : 0u;
    arcade_sound_frequency(output, frequency);
    return arcade_sound_envelope(state->envelope, &state->volume);
}

/* $2D0C followed by $2CC1, in the IRQ's original order. Effects run first;
 * a currently active song overrides its voice. There are no external calls
 * or caller-visible flag/carry state in the sound algorithms. */
void arcade_sound_tick(void)
{
    uint8_t volume;
    arcade_game.audio.registers[5] = arcade_sound_effect(&arcade_game.audio.effects[0],
        &arcade_game.sound_extra_life, &arcade_game.audio.registers[0], 0u, 0xa7u);
    arcade_game.audio.registers[10] = arcade_sound_effect(&arcade_game.audio.effects[1],
        &arcade_game.sound_frightened, &arcade_game.audio.registers[6], 16u, 0xb7u);
    arcade_game.audio.registers[15] = arcade_sound_effect(&arcade_game.audio.effects[2],
        &arcade_game.sound_effects, &arcade_game.audio.registers[11], 80u, 0xc7u);
    arcade_game.audio.registers[4] = 0u;
    volume = arcade_sound_song(&arcade_game.audio.songs[0], &arcade_game.audio.song_commands[0],
        &arcade_game.audio.registers[0], arcade_music_start[0]);
    if (arcade_game.audio.song_commands[0] != 0u) arcade_game.audio.registers[5] = volume;
    volume = arcade_sound_song(&arcade_game.audio.songs[1], &arcade_game.audio.song_commands[1],
        &arcade_game.audio.registers[6], arcade_music_start[1]);
    if (arcade_game.audio.song_commands[1] != 0u) arcade_game.audio.registers[10] = volume;
    volume = arcade_sound_song(&arcade_game.audio.songs[2], &arcade_game.audio.song_commands[2],
        &arcade_game.audio.registers[11], arcade_music_start[2]);
    if (arcade_game.audio.song_commands[2] != 0u) arcade_game.audio.registers[15] = volume;
}

/* $009D..$00D4: hardware sees the previous tick's shadow. A frontend can
 * synthesize these three voices or write a native hardware sound device. */
void arcade_sound_stage(void)
{
#ifdef EB_HW_VOICE_WRITE
    /* 20-bit phase increment per 96 kHz sample. Voices 1 and 2 have a
     * fixed zero low nibble. Present the previous tick before mixing again. */
    /* Fixed offsets avoid dynamic record strides. Form bytes before
     * widening, so a shift by four stays a byte operation on both CPUs. */
#define ARCADE_VOICE(channel, base, first_nibble) do { \
        uint8_t wave = arcade_game.audio.song_commands[channel] != 0u \
            ? arcade_game.audio.songs[channel].waveform : arcade_game.audio.effects[channel].waveform; \
        uint8_t low = (uint8_t)((arcade_game.audio.registers[(base) + 1u] << 4) | (first_nibble)); \
        uint8_t middle = (uint8_t)((arcade_game.audio.registers[(base) + 3u] << 4) | \
            (arcade_game.audio.registers[(base) + 2u] & 15u)); \
        uint8_t high = (uint8_t)(arcade_game.audio.registers[(base) + 4u] & 15u); \
        uint32_t step = ((uint32_t)high << 16) | ((uint32_t)middle << 8) | low; \
        EB_HW_VOICE_WRITE(channel, (uint8_t)(wave & 7u), step, \
            (uint8_t)(arcade_game.audio.registers[(base) + 5u] & 15u)); \
    } while (0)
    ARCADE_VOICE(0u, 0u, arcade_game.audio.registers[0] & 15u);
    ARCADE_VOICE(1u, 5u, 0u);
    ARCADE_VOICE(2u, 10u, 0u);
#undef ARCADE_VOICE
    /* Publish all voices together. Sustain phase across successive ticks. */
    EB_HW_AUDIO_COMMIT();
#else
    uint8_t i;
    for (i = 0u; i < 16u; ++i)
        arcade_game.audio.presented_registers[i] = arcade_game.audio.registers[i];
    arcade_game.audio.presented_waveform[0] = arcade_game.audio.song_commands[0] != 0u
        ? arcade_game.audio.songs[0].waveform : arcade_game.audio.effects[0].waveform;
    arcade_game.audio.presented_waveform[1] = arcade_game.audio.song_commands[1] != 0u
        ? arcade_game.audio.songs[1].waveform : arcade_game.audio.effects[1].waveform;
    arcade_game.audio.presented_waveform[2] = arcade_game.audio.song_commands[2] != 0u
        ? arcade_game.audio.songs[2].waveform : arcade_game.audio.effects[2].waveform;
#endif
}

/* -------------------------------------------------------------------------
 * Coins, start selection and player labels.
 * ------------------------------------------------------------------------- */

/* $26D0: switches are sampled when the original startup task executes.
 * Bits 0..1 choose free play/coinage, 2..3 lives, 4..5 bonus, 6 difficulty,
 * and 7 character names. The cabinet input remains port 1 bit 7. */
void arcade_read_dips(void)
{
    uint8_t setting = (uint8_t)(arcade_game.dip_switches & 3u);
    /*@ prove(setting <= 3u); @*/
    if (setting == 0u) arcade_game.credits = 0xffu;
    arcade_game.coins_per_credit = (uint8_t)((setting + 1u) >> 1);
    arcade_game.credits_per_coin = (uint8_t)((arcade_game.coins_per_credit & 2u) ^ setting);
    arcade_game.configured_lives = (uint8_t)(((arcade_game.dip_switches >> 2) & 3u) + 1u);
    if (arcade_game.configured_lives == 4u) ++arcade_game.configured_lives;
    arcade_game.bonus_threshold = arcade_bonus_thresholds[(arcade_game.dip_switches >> 4) & 3u];
    arcade_game.alternate_names = (uint8_t)((arcade_game.dip_switches & 0x80u) == 0u);
    arcade_game.difficulty_start = (arcade_game.dip_switches & 0x40u) != 0u ? 0u : 21u;
    arcade_game.cabinet = (uint8_t)((arcade_game.input1 & 0x80u) == 0u);
}

/* $02DF: credits are packed BCD. Widening this one addition exposes decimal
 * overflow explicitly; no C caller depends on a processor carry flag. */
void arcade_credit_add(void)
{
    uint16_t sum;
    ++arcade_game.partial_coins;
    if (arcade_game.partial_coins != arcade_game.coins_per_credit) return;
    arcade_game.partial_coins = 0u;
    sum = eb_bcd_add16(arcade_game.credits, arcade_game.credits_per_coin);
    arcade_game.credits = sum > 0xffu ? 0x99u : (uint8_t)sum;
    arcade_game.sound_extra_life |= 2u;
}

/* $0267: a coin closes its active-low switch for two frames after two open
 * frames (history 1100). Service credits bypass the mechanical coin counter. */
void arcade_coin_inputs_tick(void)
{
    arcade_game.coin_lockout = (uint8_t)((arcade_game.credits << 1) | (arcade_game.credits < 0x99u));
    if (arcade_game.credits >= 0x99u) return;
    arcade_game.coin_history[0] = (uint8_t)(((arcade_game.coin_history[0] << 1) | (arcade_game.input0 >> 7)) & 15u);
    if (arcade_game.coin_history[0] == 12u) arcade_credit_add();
    arcade_game.coin_history[1] = (uint8_t)(((arcade_game.coin_history[1] << 1) | ((arcade_game.input0 >> 6) & 1u)) & 15u);
    if (arcade_game.coin_history[1] == 12u) ++arcade_game.pending_coins;
    arcade_game.coin_history[2] = (uint8_t)(((arcade_game.coin_history[2] << 1) | ((arcade_game.input0 >> 5) & 1u)) & 15u);
    if (arcade_game.coin_history[2] == 12u) ++arcade_game.pending_coins;
}

/* $02AD: eight-frame counter pulse, sixteen frames per accepted coin. */
void arcade_coin_counter_tick(void)
{
    if (arcade_game.pending_coins == 0u) return;
    if (arcade_game.coin_phase == 0u) {
        arcade_game.coin_counter = 1u;
        arcade_credit_add();
    }
    if (arcade_game.coin_phase == 8u) arcade_game.coin_counter = 0u;
    ++arcade_game.coin_phase;
    if (arcade_game.coin_phase == 16u) {
        arcade_game.coin_phase = 0u;
        --arcade_game.pending_coins;
    }
}

/* $0306..$0324, called on the score clock's low-nibble wrap. Preserve raw
 * output bytes; hardware lamp adapters consume bit zero. */
void arcade_coin_lamps_tick(void)
{
    uint8_t lamps = (uint8_t)((uint8_t)~arcade_game.coin_lamp_mode |
        (arcade_game.score_blink_clock >> 4) | (arcade_game.score_blink_clock << 4));
    if (arcade_game.credits == 0u) lamps = 0u;
    arcade_game.start_lamps[1] = arcade_game.credits == 1u ? 0u : lamps;
    arcade_game.start_lamps[0] = lamps;
}

/* $05E5..$06BD: original start selection, prelude and transition into the
 * ordinary game-state table. Two-player start takes precedence with >=2
 * credits; free play uses FF and never subtracts a credit. */
void arcade_start_tick(void)
{
    switch (arcade_game.start_state) {
    case 0u:
        arcade_credits_display();
        arcade_queue_push(0u, 1u);
        arcade_queue_push(1u, 0u);
        arcade_queue_push(28u, 7u);
        arcade_queue_push(28u, 11u);
        arcade_queue_push(30u, 0u);
        ++arcade_game.start_state;
        arcade_game.coin_lamp_mode = 1u;
        if (arcade_game.bonus_threshold != 0xffu) {
            arcade_queue_push(28u, 10u);
            arcade_queue_push(31u, 0u);
        }
        break;
    case 1u:
        arcade_credits_display();
        arcade_message(arcade_game.credits == 1u ? 8u : 9u);
        if (arcade_game.credits != 1u && (arcade_game.input1 & 0x40u) == 0u)
            arcade_game.two_players = 1u;
        else {
            if ((arcade_game.input1 & 0x20u) != 0u) return;
            arcade_game.two_players = 0u;
        }
        if (arcade_game.coins_per_credit != 0u) {
            if (arcade_game.two_players != 0u)
                arcade_game.credits = eb_bcd_add8(arcade_game.credits, 0x99u);
            arcade_game.credits = eb_bcd_add8(arcade_game.credits, 0x99u);
            arcade_credits_display();
        }
        ++arcade_game.start_state;
        arcade_game.coin_lamp_mode = 0u;
        arcade_game.audio.song_commands[0] = arcade_game.audio.song_commands[1] = 1u;
        break;
    case 2u:
        arcade_queue_push(0u, 1u);
        arcade_queue_push(1u, 1u);
        arcade_queue_push(2u, 0u);
        arcade_queue_push(18u, 0u);
        arcade_queue_push(3u, 0u);
        arcade_queue_push(28u, 3u);
        arcade_queue_push(28u, 6u);
        arcade_queue_push(24u, 0u);
        arcade_queue_push(27u, 0u);
        arcade_game.level = 0u;
        arcade_game.lives = arcade_game.configured_lives;
        arcade_game.displayed_lives = arcade_game.configured_lives;
        arcade_queue_push(26u, 0u);
        (void)arcade_timed_add(0x57u, 1u, 0u);
        ++arcade_game.start_state;
        break;
    case 4u:
        --arcade_game.displayed_lives;
        arcade_lives_display();
        arcade_game.start_state = arcade_game.game_substate = arcade_game.game_state = 0u;
        ++arcade_game.game_mode;
        break;
    default:
        break;
    }
}

/* $02FD..$039C. The coin module supplies $0306..$0324 at the exact counter
 * boundary. In attract/early-start states both labels are always drawn;
 * otherwise only the active label blinks, preserving the other label. */
void arcade_player_label_tick(void)
{
    ++arcade_game.score_blink_clock;
    if ((arcade_game.score_blink_clock & 15u) == 0u) arcade_coin_lamps_tick();
    if (arcade_game.game_mode != 3u && arcade_game.start_state < 2u) {
        ARCADE_VIDEO_WRITE(0x43d8u, 0x50u);
        ARCADE_VIDEO_WRITE(0x43d9u, 0x55u);
        ARCADE_VIDEO_WRITE(0x43dau, 0x31u);
        ARCADE_VIDEO_WRITE(0x43c5u, 0x50u);
        ARCADE_VIDEO_WRITE(0x43c6u, 0x55u);
        ARCADE_VIDEO_WRITE(0x43c7u, 0x32u);
        return;
    }
    if (arcade_game.current_player == 0u) {
        ARCADE_VIDEO_WRITE(0x43d8u, (arcade_game.score_blink_clock & 16u) != 0u ? 0x40u : 0x50u);
        ARCADE_VIDEO_WRITE(0x43d9u, (arcade_game.score_blink_clock & 16u) != 0u ? 0x40u : 0x55u);
        ARCADE_VIDEO_WRITE(0x43dau, (arcade_game.score_blink_clock & 16u) != 0u ? 0x40u : 0x31u);
    } else {
        ARCADE_VIDEO_WRITE(0x43c5u, (arcade_game.score_blink_clock & 16u) != 0u ? 0x40u : 0x50u);
        ARCADE_VIDEO_WRITE(0x43c6u, (arcade_game.score_blink_clock & 16u) != 0u ? 0x40u : 0x55u);
        ARCADE_VIDEO_WRITE(0x43c7u, (arcade_game.score_blink_clock & 16u) != 0u ? 0x40u : 0x32u);
    }
    if (arcade_game.two_players == 0u) {
        ARCADE_VIDEO_WRITE(0x43c5u, 0x40u);
        ARCADE_VIDEO_WRITE(0x43c6u, 0x40u);
        ARCADE_VIDEO_WRITE(0x43c7u, 0x40u);
    }
}

/* -------------------------------------------------------------------------
 * Attract sequence and intermissions.
 * ------------------------------------------------------------------------- */

/* $0506..$051B, shared by the attract setup and the three cinematics. */
static void arcade_intermission_lane_tiles(void)
{
    uint16_t address;
    for (address = 0x4040u; address != 0x43c0u; address = (uint16_t)(address + 32u)) {
        ARCADE_VIDEO_WRITE((uint16_t)(address + 0x11u), 0xfcu);
        ARCADE_VIDEO_WRITE((uint16_t)(address + 0x13u), 0xfcu);
    }
}

/* $05BF..$05E4, called only at $4304/$4307/$430A/$430D. Preserve both
 * tile and color write order, including the reverse color traversal. */
static void arcade_attract_ghost_icon(uint16_t address, uint8_t color)
{
    ARCADE_VIDEO_WRITE(address, 0xb1u);
    ARCADE_VIDEO_WRITE((uint16_t)(address + 1u), 0xb3u);
    ARCADE_VIDEO_WRITE((uint16_t)(address + 2u), 0xb5u);
    ARCADE_VIDEO_WRITE((uint16_t)(address + 32u), 0xb0u);
    ARCADE_VIDEO_WRITE((uint16_t)(address + 33u), 0xb2u);
    ARCADE_VIDEO_WRITE((uint16_t)(address + 34u), 0xb4u);
    ARCADE_COLOR_WRITE((uint16_t)(address + 0x422u), color);
    ARCADE_COLOR_WRITE((uint16_t)(address + 0x421u), color);
    ARCADE_COLOR_WRITE((uint16_t)(address + 0x420u), color);
    ARCADE_COLOR_WRITE((uint16_t)(address + 0x402u), color);
    ARCADE_COLOR_WRITE((uint16_t)(address + 0x401u), color);
    ARCADE_COLOR_WRITE((uint16_t)(address + 0x400u), color);
}

/* $0585/$0593: all real producers run with a free timed-task slot. */
static void arcade_attract_message(uint8_t message, uint8_t delay)
{
    arcade_queue_push(28u, message);
    (void)arcade_timed_add(delay, 2u, 0u);
    ++arcade_game.game_substate;
}

/* $052C..$054A. This order differs from ordinary active-play sequencing. */
static void arcade_attract_script_tick(void)
{
    arcade_movement_substep();
    arcade_movement_substep();
    arcade_animation_tick();
    arcade_energizer_blink();
    arcade_eyes_palette_tick();
    arcade_reverse_player();
    arcade_reverse_blinky();
    arcade_reverse_pinky();
    arcade_reverse_inky();
    arcade_reverse_clyde();
}

/* $0413..$05A4. A return of one requests the ordinary $06BE round
 * dispatcher, corresponding to substate 35. The caller handles $03FE's
 * credit display and transition before entering this routine. */
uint8_t arcade_attract_tick(void)
{
    switch (arcade_game.game_substate) {
    case 0u:
        arcade_queue_push(0u, 1u);
        arcade_queue_push(1u, 0u);
        arcade_queue_push(4u, 0u);
        arcade_queue_push(30u, 0u);
        arcade_attract_message(0x0cu, 0x4au);
        break;
    case 2u:
        arcade_attract_ghost_icon(0x4304u, 1u);
        arcade_attract_message(0x0cu, 0x4au);
        break;
    case 4u:
        arcade_attract_message((uint8_t)(0x14u + arcade_game.alternate_names), 0x45u);
        break;
    case 6u:
        arcade_attract_message((uint8_t)(0x0du + arcade_game.alternate_names), 0x45u);
        break;
    case 8u:
        arcade_attract_ghost_icon(0x4307u, 3u);
        arcade_attract_message(0x0cu, 0x4au);
        break;
    case 10u:
        arcade_attract_message((uint8_t)(0x16u + arcade_game.alternate_names), 0x45u);
        break;
    case 12u:
        arcade_attract_message((uint8_t)(0x0fu + arcade_game.alternate_names), 0x45u);
        break;
    case 14u:
        arcade_attract_ghost_icon(0x430au, 5u);
        arcade_attract_message(0x0cu, 0x4au);
        break;
    case 16u:
        arcade_attract_message((uint8_t)(0x33u + arcade_game.alternate_names), 0x45u);
        break;
    case 18u:
        arcade_attract_message((uint8_t)(0x2fu + arcade_game.alternate_names), 0x45u);
        break;
    case 20u:
        arcade_attract_ghost_icon(0x430du, 7u);
        arcade_attract_message(0x0cu, 0x4au);
        break;
    case 22u:
        arcade_attract_message((uint8_t)(0x35u + arcade_game.alternate_names), 0x45u);
        break;
    case 24u:
        arcade_attract_message((uint8_t)(0x31u + arcade_game.alternate_names), 0x4au);
        break;
    case 26u:
        arcade_queue_push(28u, 0x11u);
        arcade_attract_message(0x12u, 0x4au);
        break;
    case 28u:
        arcade_attract_message(0x13u, 0x4au);
        arcade_players_init();
        --arcade_game.game_state;
        arcade_queue_push(17u, 0u);
        arcade_queue_push(5u, 1u);
        arcade_queue_push(16u, 0x14u);
        arcade_queue_push(4u, 1u);
        arcade_game.lives = 1u;
        arcade_game.two_players = 0u;
        arcade_game.displayed_lives = 0u;
        ARCADE_VIDEO_WRITE(0x4332u, 0x14u);
        arcade_intermission_lane_tiles();
        break;
    case 30u:
        if (arcade_game.player_pixel_tile.column == 0x21u) {
            arcade_game.ghost_state[ARCADE_BLINKY] = 1u;
            ++arcade_game.game_substate;
        } else arcade_attract_script_tick();
        break;
    case 31u:
        if (arcade_game.ghost_pixel_tile[ARCADE_BLINKY].column == 0x20u) {
            arcade_game.ghost_state[ARCADE_PINKY] = 1u;
            ++arcade_game.game_substate;
        } else arcade_attract_script_tick();
        break;
    case 32u:
        if (arcade_game.ghost_pixel_tile[ARCADE_BLINKY].column == 0x22u) {
            arcade_game.ghost_state[ARCADE_INKY] = 1u;
            ++arcade_game.game_substate;
        } else arcade_attract_script_tick();
        break;
    case 33u:
        if (arcade_game.ghost_pixel_tile[ARCADE_BLINKY].column == 0x24u) {
            arcade_game.ghost_state[ARCADE_CLYDE] = 1u;
            ++arcade_game.game_substate;
        } else arcade_attract_script_tick();
        break;
    case 34u:
        if ((uint8_t)(arcade_game.combo + arcade_game.eaten_phase) == 6u)
            ++arcade_game.game_substate;
        else arcade_attract_script_tick();
        break;
    case 35u:
        return 1u;
    default:
        break; /* Odd waiting substates are the original RET entries. */
    }
    return 0u;
}

/* Cinematic movement uses only the fixed player and Blinky entries, not
 * the active-round collision/house/frightened scheduler. The game-state
 * dispatcher reaches these routines only in automatic-movement state 32. */
static void arcade_intermission_player_move(void)
{
    if (arcade_player_move(0u, 0u) == ARCADE_PLAYER_INTERACTIONS) {
        uint16_t address = arcade_tile_address(arcade_game.player_pixel_tile);
        uint8_t tile = ARCADE_VIDEO_READ(address);
        uint8_t before = tile;
        arcade_player_interact(&tile);
        if (tile != before) ARCADE_VIDEO_WRITE(address, tile);
    }
}

static void arcade_intermission_blinky_move(void)
{
    uint8_t pixel_color = arcade_lookahead_color(arcade_game.ghost_pixel_tile[ARCADE_BLINKY]);
    uint8_t lookahead_color = arcade_lookahead_color(arcade_game.ghost_tile[ARCADE_BLINKY]);
    arcade_move_blinky(pixel_color, lookahead_color);
}

/* $2136: two Blinky steps followed by one animation-clock step. */
static void arcade_intermission_blinky_twice(void)
{
    arcade_intermission_blinky_move();
    arcade_intermission_blinky_move();
    arcade_animation_tick();
}

/* $2130: two player steps, then the exact $2136 tail. */
static void arcade_intermission_both_twice(void)
{
    arcade_intermission_player_move();
    arcade_intermission_player_move();
    arcade_intermission_blinky_twice();
}

/* $2237: second intermission's slow tearing phase moves Blinky only once. */
static void arcade_intermission_tear_step(void)
{
    arcade_intermission_player_move();
    arcade_intermission_player_move();
    arcade_intermission_blinky_move();
    arcade_animation_tick();
}

/* $2108..$219D: first intermission, seven valid substates. */
void arcade_intermission1_tick(void)
{
    switch (arcade_game.intermission1_state) {
    case 0u:
        if (arcade_game.player_pixel_tile.column != 0x21u) {
            arcade_intermission_both_twice();
            return;
        }
        arcade_game.ghost_state[ARCADE_BLINKY] = 1u;
        arcade_game.elroy2 = 1u;
        arcade_intermission_lane_tiles();
        ++arcade_game.intermission1_state;
        break;
    case 1u:
        if (arcade_game.player_pixel_tile.column != 0x1eu)
            arcade_intermission_both_twice();
        else ++arcade_game.intermission1_state;
        break;
    case 2u:
        if (arcade_game.ghost_pixel_tile[ARCADE_BLINKY].column != 0x1eu) {
            arcade_intermission_blinky_twice();
            return;
        }
        arcade_energize_begin();
        arcade_game.sound_frightened = 0u;
        arcade_game.sound_effects = 0u;
        arcade_reverse_player();
        arcade_game.player_step = arcade_game.player_next_step;
        arcade_game.player_direction = arcade_game.player_next_direction;
        (void)arcade_timed_add(0x45u, 7u, 0u);
        ++arcade_game.intermission1_state;
        break;
    case 3u:
        break; /* Original RET; callback 7 ends the pause. */
    case 4u:
        if (arcade_game.ghost_pixel_tile[ARCADE_BLINKY].column != 0x2fu)
            arcade_intermission_blinky_twice();
        else ++arcade_game.intermission1_state;
        break;
    case 5u:
        if (arcade_game.ghost_pixel_tile[ARCADE_BLINKY].column != 0x3du)
            arcade_intermission_both_twice();
        else ++arcade_game.intermission1_state;
        break;
    case 6u:
        arcade_intermission_player_move();
        arcade_intermission_player_move();
        if (arcade_game.player_pixel_tile.column != 0x3du) return;
        arcade_game.intermission1_state = 0u;
        (void)arcade_timed_add(0x45u, 0u, 0u);
        ++arcade_game.game_state;
        break;
    default:
        break;
    }
}

/* $219E..$2296: second intermission. Nail/cloth tiles are original video
 * bytes; the separate sprite presentation path handles the actor artwork. */
void arcade_intermission2_tick(void)
{
    switch (arcade_game.intermission2_state) {
    case 0u:
        ARCADE_COLOR_WRITE(0x45d2u, 1u);
        ARCADE_COLOR_WRITE(0x45d3u, 1u);
        ARCADE_COLOR_WRITE(0x45f2u, 1u);
        ARCADE_COLOR_WRITE(0x45f3u, 1u);
        arcade_intermission_lane_tiles();
        ARCADE_VIDEO_WRITE(0x41d2u, 0x60u);
        ARCADE_VIDEO_WRITE(0x41d3u, 0x61u);
        (void)arcade_timed_add(0x43u, 8u, 0u);
        ++arcade_game.intermission2_state;
        break;
    case 2u:
        if (arcade_game.player_pixel_tile.column != 0x2cu) {
            arcade_intermission_both_twice();
            return;
        }
        arcade_game.ghost_state[ARCADE_BLINKY] = 1u;
        arcade_game.elroy2 = 1u;
        ++arcade_game.intermission2_state;
        break;
    case 3u:
        if (arcade_game.ghost_pixel[ARCADE_BLINKY].column != 0x77u &&
            arcade_game.ghost_pixel[ARCADE_BLINKY].column != 0x78u) {
            arcade_intermission_both_twice();
            return;
        }
        arcade_game.player_patterns.elroy2 = 0x20842084ul;
        ++arcade_game.intermission2_state;
        break;
    case 4u:
        if (arcade_game.ghost_pixel[ARCADE_BLINKY].column != 0x78u) {
            arcade_intermission_tear_step();
            return;
        }
        ARCADE_VIDEO_WRITE(0x41d2u, 0x62u);
        ARCADE_VIDEO_WRITE(0x41d3u, 0x63u);
        ++arcade_game.intermission2_state;
        break;
    case 5u:
        if (arcade_game.ghost_pixel[ARCADE_BLINKY].column != 0x7bu) {
            arcade_intermission_tear_step();
            return;
        }
        ARCADE_VIDEO_WRITE(0x41d2u, 0x64u);
        ARCADE_VIDEO_WRITE(0x41d3u, 0x65u);
        ARCADE_VIDEO_WRITE(0x41f2u, 0x66u);
        ARCADE_VIDEO_WRITE(0x41f3u, 0x67u);
        ++arcade_game.intermission2_state;
        break;
    case 6u:
        if (arcade_game.ghost_pixel[ARCADE_BLINKY].column != 0x7eu) {
            arcade_intermission_tear_step();
            return;
        }
        ARCADE_VIDEO_WRITE(0x41d2u, 0x68u);
        ARCADE_VIDEO_WRITE(0x41d3u, 0x69u);
        ARCADE_VIDEO_WRITE(0x41f2u, 0x6au);
        ARCADE_VIDEO_WRITE(0x41f3u, 0x6bu);
        ++arcade_game.intermission2_state;
        break;
    case 7u:
        if (arcade_game.ghost_pixel[ARCADE_BLINKY].column != 0x80u) {
            arcade_intermission_tear_step();
            return;
        }
        (void)arcade_timed_add(0x4fu, 8u, 0u);
        ++arcade_game.intermission2_state;
        break;
    case 9u:
        arcade_game.ghost_pixel[ARCADE_BLINKY].column =
            (uint8_t)(arcade_game.ghost_pixel[ARCADE_BLINKY].column + 2u);
        ARCADE_VIDEO_WRITE(0x41d2u, 0x6cu);
        ARCADE_VIDEO_WRITE(0x41d3u, 0x6du);
        ARCADE_VIDEO_WRITE(0x41f2u, 0x40u);
        ARCADE_VIDEO_WRITE(0x41f3u, 0x40u);
        (void)arcade_timed_add(0x4au, 8u, 0u);
        ++arcade_game.intermission2_state;
        break;
    case 11u:
        (void)arcade_timed_add(0x54u, 8u, 0u);
        ++arcade_game.intermission2_state;
        break;
    case 13u:
        arcade_game.intermission2_state = 0u;
        arcade_game.game_state = (uint8_t)(arcade_game.game_state + 2u);
        break;
    default:
        break; /* Original RET entries: 1, 8, 10, 12. */
    }
}

/* $2297..$230A: third intermission and its trailing-cloth coordinates. */
void arcade_intermission3_tick(void)
{
    switch (arcade_game.intermission3_state) {
    case 0u:
        if (arcade_game.player_pixel_tile.column != 0x25u) {
            arcade_intermission_both_twice();
            return;
        }
        arcade_game.ghost_state[ARCADE_BLINKY] = 1u;
        arcade_game.elroy2 = 1u;
        arcade_intermission_lane_tiles();
        ++arcade_game.intermission3_state;
        break;
    case 1u:
        if (arcade_game.ghost_pixel[ARCADE_BLINKY].column != 0xffu &&
            arcade_game.ghost_pixel[ARCADE_BLINKY].column != 0xfeu) {
            arcade_intermission_both_twice();
            return;
        }
        arcade_game.ghost_pixel[ARCADE_BLINKY].column =
            (uint8_t)(arcade_game.ghost_pixel[ARCADE_BLINKY].column + 2u);
        arcade_game.reverse_pending[ARCADE_BLINKY] = 1u;
        arcade_reverse_blinky();
        (void)arcade_timed_add(0x4au, 9u, 0u);
        ++arcade_game.intermission3_state;
        break;
    case 2u:
        break;
    case 3u:
        if (arcade_game.ghost_pixel_tile[ARCADE_BLINKY].column == 0x2du) {
            ++arcade_game.intermission3_state;
            return;
        }
        arcade_game.fruit_pixel.row = arcade_game.ghost_pixel[ARCADE_BLINKY].row;
        arcade_game.fruit_pixel.column = (uint8_t)(arcade_game.ghost_pixel[ARCADE_BLINKY].column - 8u);
        arcade_intermission_both_twice();
        break;
    case 4u:
        if (arcade_game.ghost_pixel_tile[ARCADE_BLINKY].column == 0x1eu) {
            ++arcade_game.intermission3_state;
            return;
        }
        arcade_game.fruit_pixel.row = arcade_game.ghost_pixel[ARCADE_BLINKY].row;
        arcade_game.fruit_pixel.column = (uint8_t)(arcade_game.ghost_pixel[ARCADE_BLINKY].column - 8u);
        arcade_intermission_both_twice();
        break;
    case 5u:
        arcade_game.intermission3_state = 0u;
        (void)arcade_timed_add(0x45u, 0u, 0u);
        ++arcade_game.game_state;
        break;
    default:
        break;
    }
}

/* $0A2C..$0A7B: zero-based completed level selects the exact original table.
 * Levels >=20 all select the final no-intermission entry, without wrapping. */
void arcade_intermission_tick(void)
{
    arcade_game.sound_frightened = 0u;
    arcade_game.sound_effects = 0u;
    arcade_game.audio.song_commands[0] = 2u;
    arcade_game.audio.song_commands[1] = 2u;
    switch (arcade_game.level) {
    case 1u:
        arcade_intermission1_tick();
        break;
    case 4u:
        arcade_intermission2_tick();
        break;
    case 8u: case 12u: case 16u:
        arcade_intermission3_tick();
        break;
    default:
        arcade_game.game_state = (uint8_t)(arcade_game.game_state + 2u);
        arcade_game.audio.song_commands[0] = 0u;
        arcade_game.audio.song_commands[1] = 0u;
        break;
    }
}

/* -------------------------------------------------------------------------
 * Frame dispatch and public entry points.
 * ------------------------------------------------------------------------- */

/* The queued draws run on a freshly cleared interior. A buffered
 * display may cache the fixed background and the scatter addresses
 * of the 240 dots. Preserve the four raw energizer tile bytes. */
#ifndef ARCADE_RESTORE_MAZE
#define ARCADE_RESTORE_MAZE() arcade_maze_draw()
#endif
#ifndef ARCADE_RESTORE_DOTS
#define ARCADE_RESTORE_DOTS() arcade_pellets_draw()
#endif
#ifndef ARCADE_ERASE_DOTS
#define ARCADE_ERASE_DOTS() arcade_pellets_erase()
#endif

static void arcade_dispatch_tasks(void)
{
    while (arcade_queue_pop() != 0u) {
        uint8_t parameter = arcade_game.event.parameter;
        switch (arcade_game.event.command) {
        case 0u:
            arcade_screen_clear(parameter);
            break;
        case 1u:
            arcade_maze_colors(parameter);
            break;
        case 2u:
            ARCADE_RESTORE_MAZE();
            break;
        case 3u:
            ARCADE_RESTORE_DOTS();
            break;
        case 4u:
            arcade_actor_init(parameter);
            break;
        case 5u:
            arcade_house_seed(parameter);
            break;
        case 6u:
            arcade_colors_clear();
            break;
        case 7u:
            arcade_game.game_mode = 1u;
            arcade_game.boot_state = 0u;
            break;
        case 8u:
            arcade_target_blinky();
            break;
        case 9u:
            arcade_target_pinky();
            break;
        case 10u:
            arcade_target_inky();
            break;
        case 11u:
            arcade_target_clyde();
            break;
        case 12u:
            arcade_frightened_blinky();
            break;
        case 13u:
            arcade_frightened_pinky();
            break;
        case 14u:
            arcade_frightened_inky();
            break;
        case 15u:
            arcade_frightened_clyde();
            break;
        case 16u:
            if (arcade_difficulty_setup(parameter, arcade_level_selectors[arcade_game.difficulty_index]) != ARCADE_SETUP_DRAW_FRUIT_ROW)
                arcade_game.runtime_fault = 2u;
            else arcade_fruit_row();
            break;
        case 17u:
            arcade_round_clear();
            break;
        case 18u:
            arcade_pellets_init();
            break;
        case 19u:
            ARCADE_ERASE_DOTS();
            break;
        case 20u:
            arcade_read_dips();
            break;
        case 21u:
            arcade_pellets_save();
            break;
        case 22u:
            ++arcade_game.game_state;
            break;
        case 23u:
            arcade_target_player_auto();
            break;
        case 24u:
            arcade_scores_init();
            break;
        case 25u:
            if (arcade_score(parameter) != ARCADE_SCORE_DONE) arcade_game.runtime_fault = 3u;
            break;
        case 26u:
            arcade_lives_display();
            break;
        case 27u:
            arcade_fruit_row();
            break;
        case 28u:
            arcade_message(parameter);
            break;
        case 29u:
            arcade_credits_display();
            break;
        case 30u:
            arcade_positions_hide();
            break;
        case 31u:
            arcade_bonus_display();
            break;
        default:
            arcade_game.runtime_fault = 4u;
            return;
        }
    }
}

static void arcade_dispatch_timed(void)
{
    arcade_timed_begin();
    while (arcade_timed_next() != 0u) {
        switch (arcade_game.event.command) {
        case 0u:
            ++arcade_game.game_state;
            break;
        case 1u:
            ++arcade_game.start_state;
            break;
        case 2u:
            ++arcade_game.game_substate;
            break;
        case 3u:
            arcade_eaten_timeout();
            break;
        case 4u:
            arcade_fruit_expire();
            break;
        case 5u:
            arcade_fruit_caption_expire();
            break;
        case 6u:
            arcade_queue_push(0x1cu, 0x86u);
            break;
        case 7u:
            ++arcade_game.intermission1_state;
            break;
        case 8u:
            ++arcade_game.intermission2_state;
            break;
        case 9u:
            ++arcade_game.intermission3_state;
            break;
        default:
            arcade_game.runtime_fault = 5u;
            return;
        }
    }
}

/* $1017: preserve both collision calls and all four fixed ghost entries.
 * The selected-ghost score call is synchronous; pellet scores are queued. */
static void arcade_movement_substep(void)
{
    uint16_t address;
    uint8_t tile, before, turn_tile, forward_tile, pixel_color, lookahead_color;
    (void)arcade_death_tick();
    if (arcade_game.lethal != 0u) return;
    arcade_eaten_handoff();
    (void)arcade_eyes_blinky(arcade_lookahead_color(arcade_game.ghost_tile[ARCADE_BLINKY]));
    (void)arcade_eyes_pinky(arcade_lookahead_color(arcade_game.ghost_tile[ARCADE_PINKY]));
    (void)arcade_eyes_inky(arcade_lookahead_color(arcade_game.ghost_tile[ARCADE_INKY]));
    (void)arcade_eyes_clyde(arcade_lookahead_color(arcade_game.ghost_tile[ARCADE_CLYDE]));
    if (arcade_game.selected != 0u) { (void)arcade_eaten_tick(); return; }
    if (arcade_collide_tiles() != 0u) {
        (void)arcade_score((uint8_t)(arcade_game.combo + 1u));
        arcade_collision_finish();
    }
    if (arcade_collide_pixels() != 0u) {
        (void)arcade_score((uint8_t)(arcade_game.combo + 1u));
        arcade_collision_finish();
    }
    if (arcade_game.selected != 0u) return;
    turn_tile = ARCADE_VIDEO_READ(arcade_player_turn_address());
    forward_tile = ARCADE_VIDEO_READ(arcade_player_forward_address());
    if (arcade_player_move(turn_tile, forward_tile) == ARCADE_PLAYER_INTERACTIONS) {
        address = arcade_tile_address(arcade_game.player_pixel_tile);
        before = tile = ARCADE_VIDEO_READ(address);
        arcade_player_interact(&tile);
        if (tile != before) ARCADE_VIDEO_WRITE(address, tile);
    }
    pixel_color = arcade_pixel_color(arcade_game.ghost_pixel[ARCADE_BLINKY]);
    lookahead_color = arcade_lookahead_color(arcade_game.ghost_tile[ARCADE_BLINKY]);
    arcade_move_blinky(pixel_color, lookahead_color);
    pixel_color = arcade_pixel_color(arcade_game.ghost_pixel[ARCADE_PINKY]);
    lookahead_color = arcade_lookahead_color(arcade_game.ghost_tile[ARCADE_PINKY]);
    arcade_move_pinky(pixel_color, lookahead_color);
    pixel_color = arcade_pixel_color(arcade_game.ghost_pixel[ARCADE_INKY]);
    lookahead_color = arcade_lookahead_color(arcade_game.ghost_tile[ARCADE_INKY]);
    arcade_move_inky(pixel_color, lookahead_color);
    pixel_color = arcade_pixel_color(arcade_game.ghost_pixel[ARCADE_CLYDE]);
    lookahead_color = arcade_lookahead_color(arcade_game.ghost_tile[ARCADE_CLYDE]);
    arcade_move_clyde(pixel_color, lookahead_color);
    if (arcade_game.game_state != 3u) return;
    arcade_frightened_tick();
    arcade_release_pinky();
    arcade_release_inky();
    arcade_release_clyde();
}

static void arcade_active_round(void)
{
    if (arcade_game.dots_eaten == 244u) { arcade_game.game_state = 12u; return; }
    arcade_movement_substep();
    arcade_movement_substep();
    arcade_starvation_tick();
    arcade_house_step();
    arcade_animation_tick();
    if (arcade_phase_begin() != 0u)
        arcade_phase_finish(arcade_game.phase_thresholds.values[arcade_game.scatter_phase]);
    arcade_palette_tick();
    arcade_eyes_palette_tick();
    arcade_energizer_blink();
    arcade_siren_tick();
    arcade_fruit_spawn();
}

/* $06BE round-state table, shared by real play and the automatic demo.
 * Waiting states do nothing until an original timed callback advances them. */
static void arcade_round_tick(void)
{
    uint8_t state = arcade_game.game_state;
    switch (state) {
    case 0u:
        arcade_players_init();
        break;
    case 1u:
        arcade_round_first_ready();
        break;
    case 3u:
        arcade_active_round();
        break;
    case 4u:
        arcade_round_after_death();
        break;
    case 6u:
        arcade_round_next_player();
        break;
    case 8u:
        if (arcade_game.direct_start != 0u) arcade_game.game_over = 1u;
        else arcade_round_return_to_attract();
        break;
    case 9u: case 35u:
        arcade_round_restore();
        break;
    case 11u: case 37u:
        arcade_game.game_state = 3u;
        break;
    case 12u: /* $09D8: level complete; silence continuous effects. */
        (void)arcade_timed_add(0x54u, 0u, 0u);
        ++arcade_game.game_state;
        arcade_game.sound_frightened = 0u;
        arcade_game.sound_effects = 0u;
        break;
    case 14u: case 16u: case 18u: case 20u:
    case 22u: case 24u: case 26u: case 28u:
        arcade_queue_push(1u, (state & 2u) != 0u ? 2u : 0u);
        (void)arcade_timed_add(0x42u, 0u, 0u);
        arcade_ghost_pixels_set(arcade_unpack(0u));
        ++arcade_game.game_state;
        break;
    case 30u:
        /* $0A0E: retain the original clear/setup and 18-frame pause before
         * the level-dependent intermission dispatch. */
        arcade_queue_push(0u, 1u);
        arcade_queue_push(6u, 0u);
        arcade_queue_push(17u, 0u);
        arcade_queue_push(19u, 0u);
        arcade_queue_push(4u, 1u);
        arcade_queue_push(5u, 1u);
        arcade_queue_push(16u, 0x13u);
        (void)arcade_timed_add(0x43u, 0u, 0u);
        ++arcade_game.game_state;
        break;
    case 32u:
        arcade_intermission_tick();
        break;
    case 34u: /* $0A7C: new maze, advance the original difficulty selector. */
        arcade_game.audio.song_commands[0] = arcade_game.audio.song_commands[1] = 0u;
        arcade_game.fruit_spawned[0] = arcade_game.fruit_spawned[1] = 0u;
        arcade_game.dots_eaten = 0u;
        arcade_game.release_dots[0] = arcade_game.release_dots[1] = arcade_game.release_dots[2] = 0u;
        arcade_game.release_mode = 0u;
        arcade_pellets_init();
        ++arcade_game.level;
        if (arcade_level_selectors[arcade_game.difficulty_index] != 20u)
            ++arcade_game.difficulty_index;
        ++arcade_game.game_state;
        break;
    default:
        break; /* The original table's RET waiting entries. */
    }
}

/* Native power-on boundary. The board's destructive RAM/ROM self-test is not
 * a game algorithm; begin with cleared state and the verified startup task.
 * An adapter may set dip_switches before the first frame and supply the
 * cabinet bit in that frame's input1 port. C9 selects 1coin/1credit, 3lives, 10,000 bonus,
 * normal difficulty and the familiar character names. */
void arcade_boot(void)
{
    uint16_t length = (uint16_t)sizeof arcade_game;
    uint8_t *bytes = (uint8_t *)&arcade_game;
    while (length != 0u) { *bytes++ = 0u; --length; }
    arcade_game.input0 = arcade_game.input1 = 0xffu;
    arcade_game.dip_switches = 0xc9u;
    arcade_queue_init();
    arcade_screen_clear(0u);
    arcade_colors_clear();
}

/* Direct one-player launch at the start of a normal game. This substitutes
 * only for coin/start/attract selection. The normal READY delay, movement,
 * collisions, death, saved maze and restart states execute their translated
 * routines. Three lives and a 10,000-point bonus match the chosen DIP setup. */
void arcade_start_one_player(void)
{
    uint8_t high0 = arcade_game.high_score[0];
    uint8_t high1 = arcade_game.high_score[1];
    uint8_t high2 = arcade_game.high_score[2];
    uint16_t length = (uint16_t)sizeof arcade_game;
    uint8_t *bytes = (uint8_t *)&arcade_game;
    while (length != 0u) { *bytes++ = 0u; --length; }
    arcade_game.high_score[0] = high0;
    arcade_game.high_score[1] = high1;
    arcade_game.high_score[2] = high2;
    arcade_game.game_mode = 3u;
    arcade_game.direct_start = 1u;
    arcade_game.input0 = 0xffu;
    arcade_game.input1 = 0xffu;
    arcade_game.lives = 3u;
    arcade_game.displayed_lives = 2u;
    arcade_game.bonus_threshold = 0x10u;
    arcade_queue_init();
    arcade_screen_clear(0u);
    arcade_colors_clear();
    arcade_maze_colors(1u);
    arcade_maze_draw();
    arcade_pellets_init();
    arcade_pellets_draw();
    arcade_message(0u);
    arcade_message(3u);
    arcade_message(6u);
    arcade_draw_score(0u, 0x43fcu);
    arcade_draw_score(2u, 0x43f2u);
    arcade_lives_display();
    arcade_fruit_row();
}

/* A platform calls exactly once per 50,688 original Z80 clocks, i.e.
 * 2000/33 Hz. Inputs are active-low original joystick port bytes. The IRQ
 * advances timed tasks before gameplay; the main-loop queue drains after
 * the IRQ's two movement substeps, preserving pending direction latency. */
void arcade_frame(uint8_t input0, uint8_t input1)
{
    arcade_game.input0 = input0;
    arcade_game.input1 = input1;
    if (arcade_game.game_over != 0u || arcade_game.runtime_fault != 0u) return;
    arcade_sprite_stage();
    arcade_sound_stage();
    arcade_clock_tick();
    arcade_dispatch_timed();
    switch (arcade_game.game_mode) {
    case 0u: /* $03D4: initialization is queued once, then command7 enters attract. */
        if (arcade_game.boot_state == 0u) {
            arcade_queue_push(0u, 0u);
            arcade_queue_push(6u, 0u);
            arcade_queue_push(1u, 0u);
            arcade_queue_push(20u, 0u);
            arcade_queue_push(24u, 0u);
            arcade_queue_push(4u, 0u);
            arcade_queue_push(30u, 0u);
            arcade_queue_push(7u, 0u);
            ++arcade_game.boot_state;
        }
        break;
    case 1u: /* $03FE: a credit interrupts any point in the attract cycle. */
        arcade_credits_display();
        if (arcade_game.credits != 0u) {
            arcade_game.game_state = arcade_game.game_substate = 0u;
            ++arcade_game.game_mode;
        } else if (arcade_attract_tick() != 0u) arcade_round_tick();
        break;
    case 2u:
        arcade_start_tick();
        break;
    case 3u:
        arcade_round_tick();
        break;
    default:
        arcade_game.runtime_fault = 6u;
        return;
    }
    if (arcade_game.game_mode != 0u) {
        arcade_intermission_sprite_positions();
        arcade_sprite_update();
        if (arcade_game.direct_start == 0u) {
            arcade_coin_inputs_tick();
            arcade_coin_counter_tick();
        }
        arcade_player_label_tick();
    }
    if (arcade_game.game_mode == 1u) {
        arcade_game.sound_frightened = 0u;
        arcade_game.sound_effects = 0u;
    }
    arcade_sound_tick();
    arcade_dispatch_tasks();
}

#if defined(EB_HW_ACTIONS) != defined(EB_HW_SYSTEM)
#error Provide both EB_HW_ACTIONS and EB_HW_SYSTEM
#endif
#ifdef EB_HW_ACTIONS
/* Logical input adapter. Retain the raw frame entry for board traces.
 * Read each player and the cabinet switches exactly once per tick. */
static uint8_t arcade_direction_pins(uint8_t actions)
{
    /* UP and LEFT are already aligned. The board swaps DOWN and RIGHT. */
    return (uint8_t)((actions & (EB_ACTION_UP | EB_ACTION_LEFT)) |
        ((actions & EB_ACTION_RIGHT) >> 1) | ((actions & EB_ACTION_DOWN) << 1));
}

void arcade_hw_frame(uint8_t cocktail)
{
    uint8_t first = arcade_direction_pins(EB_HW_ACTIONS(0u));
    uint8_t second = arcade_direction_pins(EB_HW_ACTIONS(1u));
    uint8_t switches = EB_HW_SYSTEM();
    /* The coin/service group and start group each occupy consecutive pins.
     * Invert once, after assembling both active-high masks. */
    first |= (uint8_t)((switches & (EB_SYSTEM_COIN1 | EB_SYSTEM_COIN2 | EB_SYSTEM_SERVICE)) << 3);
    second |= (uint8_t)((switches & (EB_SYSTEM_START1 | EB_SYSTEM_START2)) << 5);
    if (cocktail != 0u) second |= 0x80u;
    first = (uint8_t)~first;
    second = (uint8_t)~second;
    arcade_frame(first, second);
}
#endif

/* -------------------------------------------------------------------------
 * Optional platform artwork.
 * ------------------------------------------------------------------------- */

#ifdef ARCADE_INCLUDE_ART
/* Graphics and palette data copied byte-for-byte from tests/fixtures/pacman/pacman.c.
 * No desktop game logic is included. Original artwork belongs to its owners;
 * the source-code license below does not assert rights over arcade artwork. */

/*
MIT License

Copyright (c) 2020 Andre Weissflog

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
*/

static const uint8_t asset_tiles[4096] = {
    0xcc, 0xee, 0x11, 0x11, 0x33, 0xee, 0xcc, 0x0, 0x11, 0x33, 0x66, 0x44, 0x44, 0x33, 0x11, 0x0,
    0x11, 0x11, 0xff, 0xff, 0x11, 0x11, 0x0, 0x0, 0x0, 0x0, 0x77, 0x77, 0x22, 0x0, 0x0, 0x0,
    0x11, 0x99, 0xdd, 0xdd, 0xff, 0x77, 0x33, 0x0, 0x33, 0x77, 0x55, 0x44, 0x44, 0x66, 0x22, 0x0,
    0x66, 0xff, 0x99, 0x99, 0x99, 0x33, 0x22, 0x0, 0x44, 0x66, 0x77, 0x55, 0x44, 0x44, 0x0, 0x0,
    0x44, 0xff, 0xff, 0x44, 0x44, 0xcc, 0xcc, 0x0, 0x0, 0x77, 0x77, 0x66, 0x33, 0x11, 0x0, 0x0,
    0xee, 0xff, 0x11, 0x11, 0x11, 0x33, 0x22, 0x0, 0x0, 0x55, 0x55, 0x55, 0x55, 0x77, 0x77, 0x0,
    0x66, 0xff, 0x99, 0x99, 0x99, 0xff, 0xee, 0x0, 0x0, 0x44, 0x44, 0x44, 0x66, 0x33, 0x11, 0x0,
    0x0, 0x0, 0x88, 0xff, 0x77, 0x0, 0x0, 0x0, 0x66, 0x77, 0x55, 0x44, 0x44, 0x66, 0x66, 0x0,
    0x66, 0x77, 0xdd, 0xdd, 0x99, 0x99, 0x66, 0x0, 0x0, 0x33, 0x44, 0x44, 0x55, 0x77, 0x33, 0x0,
    0xcc, 0xee, 0xbb, 0x99, 0x99, 0x99, 0x0, 0x0, 0x33, 0x77, 0x44, 0x44, 0x44, 0x77, 0x33, 0x0,
    0xff, 0xff, 0x44, 0x44, 0x44, 0xff, 0xff, 0x0, 0x11, 0x33, 0x66, 0x44, 0x66, 0x33, 0x11, 0x0,
    0x66, 0xff, 0x99, 0x99, 0x99, 0xff, 0xff, 0x0, 0x33, 0x77, 0x44, 0x44, 0x44, 0x77, 0x77, 0x0,
    0x22, 0x33, 0x11, 0x11, 0x33, 0xee, 0xcc, 0x0, 0x22, 0x66, 0x44, 0x44, 0x66, 0x33, 0x11, 0x0,
    0xcc, 0xee, 0x33, 0x11, 0x11, 0xff, 0xff, 0x0, 0x11, 0x33, 0x66, 0x44, 0x44, 0x77, 0x77, 0x0,
    0x11, 0x99, 0x99, 0x99, 0xff, 0xff, 0x0, 0x0, 0x44, 0x44, 0x44, 0x44, 0x77, 0x77, 0x0, 0x0,
    0x0, 0x88, 0x88, 0x88, 0x88, 0xff, 0xff, 0x0, 0x44, 0x44, 0x44, 0x44, 0x44, 0x77, 0x77, 0x0,
    0x0, 0x0, 0x0, 0x8, 0x8, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x1, 0x1, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x8, 0x8, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x1, 0x1, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x8, 0xc, 0xc, 0x8, 0x0, 0x0, 0x0, 0x0, 0x1, 0x3, 0x3, 0x1, 0x0, 0x0,
    0x0, 0x0, 0x8, 0xc, 0xc, 0x8, 0x0, 0x0, 0x0, 0x0, 0x1, 0x3, 0x3, 0x1, 0x0, 0x0,
    0xc, 0xe, 0xf, 0xf, 0xf, 0xf, 0xe, 0xc, 0x3, 0x7, 0xf, 0xf, 0xf, 0xf, 0x7, 0x3,
    0xc, 0xe, 0xf, 0xf, 0xf, 0xf, 0xe, 0xc, 0x3, 0x7, 0xf, 0xf, 0xf, 0xf, 0x7, 0x3,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x77, 0xff, 0xff, 0xff, 0xee, 0x0, 0x0, 0x0, 0x0, 0x0, 0x11, 0x33, 0x33,
    0xee, 0xcc, 0xcc, 0x88, 0x88, 0x0, 0x0, 0x0, 0x33, 0x33, 0x33, 0x11, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x88, 0x88, 0x0, 0x0, 0x0, 0xcc, 0xee, 0xff, 0xff, 0xff,
    0x88, 0x88, 0x88, 0x0, 0x0, 0x0, 0x0, 0x0, 0xff, 0x77, 0x77, 0x33, 0x22, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x66, 0x66, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xee, 0xdd, 0x0, 0xee, 0xdd, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xee, 0xdd, 0x0, 0xee, 0xdd, 0x0, 0x0,
    0xff, 0xff, 0x0, 0x0, 0x0, 0x0, 0xff, 0xff, 0x77, 0xff, 0xcc, 0xcc, 0xcc, 0xcc, 0xff, 0xff,
    0xbb, 0xbb, 0xbb, 0xbb, 0xff, 0xff, 0x0, 0x0, 0xdd, 0xdd, 0xdd, 0xdd, 0xdd, 0x11, 0x0, 0x0,
    0x0, 0x0, 0xff, 0xff, 0x0, 0x0, 0xff, 0xff, 0xcc, 0xcc, 0xff, 0xff, 0x0, 0x0, 0x77, 0xff,
    0x0, 0x0, 0xff, 0xff, 0x0, 0x0, 0xff, 0xff, 0x0, 0x0, 0x77, 0xff, 0xcc, 0xcc, 0xff, 0xff,
    0x33, 0x33, 0x33, 0x33, 0x33, 0x33, 0xff, 0xee, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xff, 0x77,
    0x33, 0x33, 0x33, 0x33, 0xff, 0xee, 0x0, 0x0, 0xcc, 0xcc, 0xcc, 0xcc, 0xff, 0x77, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xee, 0xff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x77, 0xff,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x88, 0xcc, 0x22, 0x22, 0x66, 0xcc, 0x88, 0x0, 0x33, 0x77, 0xcc, 0x88, 0x88, 0x77, 0x33, 0x0,
    0x22, 0x22, 0xee, 0xee, 0x22, 0x22, 0x0, 0x0, 0x0, 0x0, 0xff, 0xff, 0x44, 0x0, 0x0, 0x0,
    0x22, 0x22, 0xaa, 0xaa, 0xee, 0xee, 0x66, 0x0, 0x66, 0xff, 0xbb, 0x99, 0x99, 0xcc, 0x44, 0x0,
    0xcc, 0xee, 0x22, 0x22, 0x22, 0x66, 0x44, 0x0, 0x88, 0xdd, 0xff, 0xbb, 0x99, 0x88, 0x0, 0x0,
    0x88, 0xee, 0xee, 0x88, 0x88, 0x88, 0x88, 0x0, 0x0, 0xff, 0xff, 0xcc, 0x66, 0x33, 0x11, 0x0,
    0xcc, 0xee, 0x22, 0x22, 0x22, 0x66, 0x44, 0x0, 0x11, 0xbb, 0xaa, 0xaa, 0xaa, 0xee, 0xee, 0x0,
    0xcc, 0xee, 0x22, 0x22, 0x22, 0xee, 0xcc, 0x0, 0x0, 0x99, 0x99, 0x99, 0xdd, 0x77, 0x33, 0x0,
    0x0, 0x0, 0x0, 0xee, 0xee, 0x0, 0x0, 0x0, 0xcc, 0xee, 0xbb, 0x99, 0x88, 0xcc, 0xcc, 0x0,
    0xcc, 0xee, 0xaa, 0xaa, 0x22, 0x22, 0xcc, 0x0, 0x0, 0x66, 0x99, 0x99, 0xbb, 0xff, 0x66, 0x0,
    0x88, 0xcc, 0x66, 0x22, 0x22, 0x22, 0x0, 0x0, 0x77, 0xff, 0x99, 0x99, 0x99, 0xff, 0x66, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x88, 0x44, 0x22, 0x0, 0x88, 0x44, 0x22, 0x11, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x11, 0x11, 0x11, 0x0, 0x0, 0x0,
    0xff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xff, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88,
    0xff, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0xff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xff, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0xff,
    0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0xff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xff,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xee, 0xee, 0x88, 0x88, 0x88, 0xee, 0xee, 0x0, 0x33, 0x77, 0xcc, 0x88, 0xcc, 0x77, 0x33, 0x0,
    0xcc, 0xee, 0x22, 0x22, 0x22, 0xee, 0xee, 0x0, 0x66, 0xff, 0x99, 0x99, 0x99, 0xff, 0xff, 0x0,
    0x44, 0x66, 0x22, 0x22, 0x66, 0xcc, 0x88, 0x0, 0x44, 0xcc, 0x88, 0x88, 0xcc, 0x77, 0x33, 0x0,
    0x88, 0xcc, 0x66, 0x22, 0x22, 0xee, 0xee, 0x0, 0x33, 0x77, 0xcc, 0x88, 0x88, 0xff, 0xff, 0x0,
    0x22, 0x22, 0x22, 0x22, 0xee, 0xee, 0x0, 0x0, 0x88, 0x99, 0x99, 0x99, 0xff, 0xff, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0xee, 0xee, 0x0, 0x88, 0x99, 0x99, 0x99, 0x99, 0xff, 0xff, 0x0,
    0xee, 0xee, 0x22, 0x22, 0x66, 0xcc, 0x88, 0x0, 0x99, 0x99, 0x99, 0x88, 0xcc, 0x77, 0x33, 0x0,
    0xee, 0xee, 0x0, 0x0, 0x0, 0xee, 0xee, 0x0, 0xff, 0xff, 0x11, 0x11, 0x11, 0xff, 0xff, 0x0,
    0x22, 0x22, 0xee, 0xee, 0x22, 0x22, 0x0, 0x0, 0x88, 0x88, 0xff, 0xff, 0x88, 0x88, 0x0, 0x0,
    0xcc, 0xee, 0x22, 0x22, 0x22, 0x66, 0x44, 0x0, 0xff, 0xff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x22, 0x66, 0xee, 0xcc, 0x88, 0xee, 0xee, 0x0, 0x88, 0xcc, 0x66, 0x33, 0x11, 0xff, 0xff, 0x0,
    0x22, 0x22, 0x22, 0x22, 0xee, 0xee, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xff, 0xff, 0x0, 0x0,
    0xee, 0xee, 0x0, 0x88, 0x0, 0xee, 0xee, 0x0, 0xff, 0xff, 0x77, 0x33, 0x77, 0xff, 0xff, 0x0,
    0xee, 0xee, 0xcc, 0x88, 0x0, 0xee, 0xee, 0x0, 0xff, 0xff, 0x11, 0x33, 0x77, 0xff, 0xff, 0x0,
    0xcc, 0xee, 0x22, 0x22, 0x22, 0xee, 0xcc, 0x0, 0x77, 0xff, 0x88, 0x88, 0x88, 0xff, 0x77, 0x0,
    0x0, 0x88, 0x88, 0x88, 0x88, 0xee, 0xee, 0x0, 0x77, 0xff, 0x88, 0x88, 0x88, 0xff, 0xff, 0x0,
    0xaa, 0xcc, 0xee, 0xaa, 0x22, 0xee, 0xcc, 0x0, 0x77, 0xff, 0x88, 0x88, 0x88, 0xff, 0x77, 0x0,
    0x22, 0x66, 0xee, 0xcc, 0x88, 0xee, 0xee, 0x0, 0x77, 0xff, 0x99, 0x88, 0x88, 0xff, 0xff, 0x0,
    0xcc, 0xee, 0x22, 0x22, 0x22, 0x66, 0x44, 0x0, 0x0, 0x55, 0xdd, 0x99, 0x99, 0xff, 0x66, 0x0,
    0x0, 0x0, 0xee, 0xee, 0x0, 0x0, 0x0, 0x0, 0x88, 0x88, 0xff, 0xff, 0x88, 0x88, 0x0, 0x0,
    0xcc, 0xee, 0x22, 0x22, 0x22, 0xee, 0xcc, 0x0, 0xff, 0xff, 0x0, 0x0, 0x0, 0xff, 0xff, 0x0,
    0x0, 0x88, 0xcc, 0xee, 0xcc, 0x88, 0x0, 0x0, 0xff, 0xff, 0x11, 0x0, 0x11, 0xff, 0xff, 0x0,
    0xee, 0xee, 0xcc, 0x88, 0xcc, 0xee, 0xee, 0x0, 0xff, 0xff, 0x11, 0x33, 0x11, 0xff, 0xff, 0x0,
    0x66, 0xee, 0xcc, 0x88, 0xcc, 0xee, 0x66, 0x0, 0xcc, 0xee, 0x77, 0x33, 0x77, 0xee, 0xcc, 0x0,
    0x0, 0x0, 0xee, 0xee, 0x0, 0x0, 0x0, 0x0, 0xee, 0xff, 0x11, 0x11, 0xff, 0xee, 0x0, 0x0,
    0x22, 0x22, 0x22, 0xaa, 0xee, 0xee, 0x66, 0x0, 0xcc, 0xee, 0xff, 0xbb, 0x99, 0x88, 0x88, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x88, 0x22, 0x0, 0x0, 0x0, 0xcc, 0xee, 0xff, 0x33, 0x0, 0x0, 0x0,
    0xcc, 0x22, 0x11, 0x55, 0x55, 0x99, 0x22, 0xcc, 0x33, 0x44, 0x88, 0xaa, 0xaa, 0x99, 0x44, 0x33,
    0x0, 0x0, 0x0, 0x0, 0x88, 0x88, 0x88, 0xee, 0x22, 0x22, 0x0, 0x11, 0x22, 0x22, 0x22, 0x33,
    0xaa, 0xaa, 0xaa, 0x22, 0x0, 0x0, 0x0, 0xee, 0x22, 0x22, 0x22, 0x11, 0x0, 0x22, 0x22, 0x33,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x44, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x22,
    0x1, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xe, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x33, 0x77, 0xff, 0xff, 0xff, 0xff, 0xff, 0x0, 0x0, 0x0, 0x0, 0x33, 0x33, 0x33, 0x33, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee, 0x0,
    0x33, 0x33, 0x77, 0x77, 0xff, 0xff, 0xff, 0xff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x11, 0x33, 0x33,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee,
    0xff, 0xff, 0xff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x33, 0x33, 0x33, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xee, 0xee, 0xee, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x33, 0x33, 0x33, 0x33, 0x33, 0x77, 0x77, 0xff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee,
    0xff, 0xff, 0xff, 0xff, 0xff, 0x0, 0x0, 0x0, 0x11, 0x33, 0x33, 0x33, 0x33, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xee, 0xee, 0xee, 0xee, 0xee, 0x0, 0x0, 0x0,
    0x33, 0x11, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xce, 0xee, 0xee, 0xee, 0x66, 0x22, 0x22, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x22, 0xcc, 0x0, 0x22, 0xee, 0x22, 0x0, 0x0, 0x88, 0x77, 0x0, 0x0, 0xff, 0x44, 0x0, 0x0,
    0x22, 0xcc, 0x0, 0xcc, 0x22, 0x22, 0x22, 0x44, 0x88, 0x77, 0x0, 0x88, 0xdd, 0xaa, 0x88, 0x88,
    0x22, 0xcc, 0x0, 0xcc, 0x22, 0x22, 0x22, 0x44, 0x88, 0x77, 0x0, 0x99, 0xaa, 0xaa, 0xaa, 0xee,
    0x22, 0xcc, 0x0, 0x0, 0x0, 0xee, 0x0, 0x0, 0x88, 0x77, 0x0, 0xcc, 0xbb, 0x88, 0x88, 0xcc,
    0x0, 0xcc, 0x22, 0x22, 0xcc, 0x0, 0xcc, 0x22, 0x0, 0x77, 0x88, 0x88, 0x77, 0x0, 0x77, 0x88,
    0xcc, 0x22, 0x22, 0xcc, 0x0, 0x22, 0xee, 0x22, 0x77, 0x88, 0x88, 0x77, 0x0, 0x0, 0xff, 0x44,
    0x66, 0x22, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x88, 0x66, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xcc, 0x22, 0x22, 0xcc, 0x0, 0x22, 0x22, 0xaa, 0x77, 0x88, 0x88, 0x77, 0x0, 0x66, 0x99, 0x88,
    0x22, 0x44, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x88, 0x88, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xcc, 0x22, 0x22, 0xcc, 0x0, 0xcc, 0x22, 0x22, 0x77, 0x88, 0x88, 0x77, 0x0, 0x88, 0xdd, 0xaa,
    0x22, 0x44, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xaa, 0xee, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xcc, 0x22, 0x22, 0xcc, 0x0, 0xcc, 0x22, 0x22, 0x77, 0x88, 0x88, 0x77, 0x0, 0x99, 0xaa, 0xaa,
    0x22, 0xcc, 0x0, 0xcc, 0x22, 0x22, 0xcc, 0x0, 0x88, 0x77, 0x0, 0x77, 0x88, 0x88, 0x77, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xcc, 0x22, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x77, 0x88,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0xc0, 0x20, 0x90, 0x80, 0x0, 0x0, 0x30, 0x30, 0x10, 0x10, 0x0, 0x0,
    0x41, 0x21, 0x12, 0x3, 0x3, 0x1, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x8, 0xc, 0xc, 0x8c, 0xc, 0x0, 0x0, 0x0, 0x7, 0xf, 0xf, 0xc3, 0x1f,
    0x8, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x7, 0x8, 0xf, 0x2f, 0x4f, 0xe, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x7, 0x4f, 0xf, 0xa7, 0x87, 0x0, 0x0, 0x0, 0x0, 0x0, 0x10, 0x10, 0x10,
    0xd3, 0x87, 0x97, 0xf, 0x2f, 0x7, 0x0, 0x0, 0x33, 0x10, 0x10, 0x10, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x8, 0x8, 0x0, 0x0, 0x0, 0x8, 0xe, 0x8e, 0x1f, 0xf,
    0xc, 0x8, 0x8, 0x0, 0x0, 0x0, 0x0, 0x0, 0x4f, 0x1f, 0xf, 0x4f, 0xe, 0x8, 0x0, 0x0,
    0x0, 0x0, 0x1, 0x3, 0x87, 0x87, 0x87, 0x47, 0x0, 0x0, 0x0, 0x10, 0x10, 0x30, 0x30, 0x10,
    0xef, 0x47, 0x7, 0x7, 0x3, 0x1, 0x0, 0x0, 0x11, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x8, 0x8, 0xc, 0xc, 0xc, 0x0, 0x0, 0xe, 0xf, 0xf, 0xf, 0xf, 0xf,
    0xc, 0xc, 0xc, 0x8, 0x8, 0x0, 0x0, 0x0, 0xf, 0xf, 0xf, 0xf, 0xf, 0xe, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x1, 0xf, 0xf, 0xf, 0xf, 0x0, 0x0, 0x0, 0x0, 0x0, 0x1, 0x1, 0x2,
    0xf, 0xb, 0xc, 0xf, 0x1, 0x0, 0x0, 0x0, 0x2, 0x1, 0x1, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0xc, 0x68, 0x68, 0x68, 0x6e, 0x6e, 0x0, 0x0, 0x3, 0xf, 0xf, 0xf, 0xf, 0xf,
    0x68, 0x68, 0x68, 0x68, 0x68, 0xc, 0x0, 0x0, 0xf, 0xf, 0x7, 0xc, 0xf, 0x3, 0x0, 0x0,
    0x0, 0x0, 0x7, 0xf, 0xf, 0xf, 0xf, 0xf, 0x0, 0x0, 0x0, 0x0, 0x1, 0x1, 0x1, 0x20,
    0x87, 0xf, 0xf, 0xf, 0xf, 0xf, 0x0, 0x0, 0x10, 0x0, 0x1, 0x1, 0x1, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x8, 0xc, 0xc, 0xc, 0x0, 0x0, 0xc, 0xf, 0xcf, 0x2f, 0xf, 0xf,
    0x8, 0xc, 0xc, 0x8, 0x0, 0x0, 0x0, 0x0, 0xf, 0xf, 0xf, 0xf, 0xf, 0xc, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x30, 0x52, 0x61, 0xf1, 0xbc, 0x0, 0x0, 0x0, 0x0, 0x0, 0x2, 0x2, 0x3,
    0xd2, 0x63, 0x52, 0x30, 0x0, 0x0, 0x0, 0x0, 0x2, 0x2, 0x4, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x80, 0x48, 0x84, 0xc2, 0xe0, 0x0, 0x0, 0xe0, 0xb4, 0x7c, 0xe1, 0x5b, 0xa5,
    0x68, 0x84, 0xc0, 0x80, 0x0, 0x0, 0x0, 0x0, 0xf5, 0xe1, 0x5a, 0xbe, 0xe0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0xf, 0x33, 0x31, 0x71, 0xf3, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xf0, 0xf3, 0x71, 0x31, 0x33, 0xf, 0x0, 0x0, 0x10, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x8, 0xc, 0x8e, 0xcf, 0x88,
    0xcc, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xff, 0x88, 0xcf, 0x8e, 0xc, 0x8, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0xe0, 0xe0, 0xf1, 0x0, 0x0, 0x0, 0x0, 0x0, 0x10, 0x10, 0x20,
    0xe0, 0xf1, 0xe0, 0xe0, 0x0, 0x0, 0x0, 0x0, 0x20, 0x20, 0x10, 0x10, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x88, 0xcc, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x88, 0xdd,
    0x22, 0xcc, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xff, 0xef, 0x67, 0x77, 0x33, 0x11, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x11, 0x23, 0x67, 0x77, 0xff, 0xff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x0, 0x79, 0x69, 0xf, 0x1f, 0xff, 0xff, 0x33, 0x0,
    0x0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x0, 0x33, 0x79, 0x69, 0xf, 0x1f, 0xff, 0xff,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xcc, 0xcc, 0x88, 0x0, 0x88, 0xcc, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xcc, 0x88, 0x0, 0x88, 0xcc, 0xcc, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xff, 0xf0, 0xf0, 0xf7, 0x88, 0x0, 0x0, 0x0, 0x0, 0x33, 0x74, 0x74, 0xf8, 0xf9, 0xf9, 0xf9,
    0x0, 0x0, 0x0, 0x88, 0xf7, 0xf0, 0xf0, 0xff, 0xf9, 0xf9, 0xf9, 0xf8, 0x74, 0x74, 0x33, 0x0,
    0xff, 0xf0, 0xf0, 0xff, 0x0, 0x0, 0x0, 0x0, 0xff, 0xf0, 0xf0, 0xff, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0xff, 0xf0, 0xf0, 0xff, 0x0, 0x0, 0x0, 0x0, 0xff, 0xf0, 0xf0, 0xff,
    0x0, 0xcc, 0xe2, 0xe2, 0xf1, 0xf9, 0xf9, 0xf9, 0xff, 0xf0, 0xf0, 0xfe, 0x11, 0x0, 0x0, 0x0,
    0xf9, 0xf9, 0xf9, 0xf1, 0xe2, 0xe2, 0xcc, 0x0, 0x0, 0x0, 0x0, 0x11, 0xfe, 0xf0, 0xf0, 0xff,
    0xff, 0xf0, 0xf0, 0xf0, 0xf0, 0xf8, 0xf8, 0xf8, 0xff, 0xf0, 0xf0, 0xfe, 0x11, 0x0, 0x0, 0x0,
    0xf8, 0xf8, 0xf8, 0xf0, 0xf0, 0xf0, 0xf0, 0xff, 0x0, 0x0, 0x0, 0x11, 0xfe, 0xf0, 0xf0, 0xff,
    0xff, 0xf0, 0xf0, 0xf7, 0x88, 0x0, 0x0, 0x0, 0xff, 0xf0, 0xf0, 0xf0, 0xf0, 0xf1, 0xf1, 0xf1,
    0x0, 0x0, 0x0, 0x88, 0xf7, 0xf0, 0xf0, 0xff, 0xf1, 0xf1, 0xf1, 0xf0, 0xf0, 0xf0, 0xf0, 0xff,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xf9, 0xf9, 0xf9, 0xf9, 0xf9, 0xf9, 0xf9, 0xf9,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xf9, 0xf9, 0xf9, 0xf9, 0xf9, 0xf9, 0xf9, 0xf9,
    0xf9, 0xf9, 0xf9, 0xf9, 0xf9, 0xf9, 0xf9, 0xf9, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xf9, 0xf9, 0xf9, 0xf9, 0xf9, 0xf9, 0xf9, 0xf9, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xf8, 0xf8, 0xf8, 0xf8, 0xf8, 0xf8, 0xf8, 0xf8, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xf8, 0xf8, 0xf8, 0xf8, 0xf8, 0xf8, 0xf8, 0xf8, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xcc, 0xe2, 0xe2, 0xf1, 0xf1, 0xf1, 0xf1,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xf1, 0xf1, 0xf1, 0xf1, 0xe2, 0xe2, 0xcc, 0x0,
    0x0, 0x33, 0x74, 0x74, 0xf8, 0xf8, 0xf8, 0xf8, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xf8, 0xf8, 0xf8, 0xf8, 0x74, 0x74, 0x33, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xf1, 0xf1, 0xf1, 0xf1, 0xf1, 0xf1, 0xf1, 0xf1,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xf1, 0xf1, 0xf1, 0xf1, 0xf1, 0xf1, 0xf1, 0xf1,
    0x0, 0x0, 0x0, 0x0, 0x33, 0x74, 0xf8, 0xf8, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xf8, 0xf8, 0x74, 0x33, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0xff, 0xf0, 0xf0, 0xf0, 0x0, 0x0, 0x0, 0x0, 0xff, 0xf0, 0xf0, 0xf0,
    0xf0, 0xf0, 0xf0, 0xff, 0x0, 0x0, 0x0, 0x0, 0xf0, 0xf0, 0xf0, 0xff, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xcc, 0xe2, 0xf1, 0xf1,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xf1, 0xf1, 0xe2, 0xcc, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0xff, 0xf8, 0xf8, 0xf9, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xf9, 0xf8, 0xf8, 0xff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xff, 0xf1, 0xf1, 0xf9,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xf9, 0xf1, 0xf1, 0xff, 0x0, 0x0, 0x0, 0x0,
    0xf9, 0xf9, 0xf9, 0xf9, 0xf9, 0xf9, 0xf9, 0xff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xff, 0xf9, 0xf9, 0xf9, 0xf9, 0xf9, 0xf9, 0xf9, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x88, 0xf7, 0xf0, 0xf0, 0xf0, 0xf1, 0xf1, 0xf1, 0xf0, 0xf0, 0xf0, 0xf0, 0xf0,
    0xf0, 0xf0, 0xf0, 0xf7, 0x88, 0x0, 0x0, 0x0, 0xf0, 0xf0, 0xf0, 0xf0, 0xf0, 0xf1, 0xf1, 0xf1,
    0xf8, 0xf8, 0xf8, 0xf0, 0xf0, 0xf0, 0xf0, 0xf0, 0x0, 0x0, 0x0, 0x11, 0xfe, 0xf0, 0xf0, 0xf0,
    0xf0, 0xf0, 0xf0, 0xf0, 0xf0, 0xf8, 0xf8, 0xf8, 0xf0, 0xf0, 0xf0, 0xfe, 0x11, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x33, 0x74, 0xf8, 0xf8, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xf8, 0xf8, 0x74, 0x33, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xcc, 0xe2, 0xf1, 0xf1,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xf1, 0xf1, 0xe2, 0xcc, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x88, 0xf7, 0xf0, 0xf0, 0xf0, 0xf9, 0xf9, 0xf9, 0xf8, 0xf8, 0xf8, 0xf8, 0xf8,
    0xf0, 0xf0, 0xf0, 0xf7, 0x88, 0x0, 0x0, 0x0, 0xf8, 0xf8, 0xf8, 0xf8, 0xf8, 0xf9, 0xf9, 0xf9,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
};

static const uint8_t asset_sprites[4096] = {
    0x0, 0x0, 0x0, 0x8, 0xc, 0xc, 0x8c, 0xc, 0x0, 0x0, 0x30, 0x30, 0x10, 0x10, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0xc0, 0x20, 0x90, 0x80, 0x0, 0x0, 0x0, 0x7, 0xf, 0xf, 0xc3, 0x1f,
    0x8, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x41, 0x21, 0x12, 0x3, 0x3, 0x1, 0x0, 0x0, 0x7, 0x8, 0xf, 0x2f, 0x4f, 0xe, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x8, 0x8, 0x0, 0x0, 0x0, 0x0, 0x0, 0x10, 0x10, 0x10,
    0x0, 0x0, 0x0, 0x7, 0x4f, 0xf, 0xa7, 0x87, 0x0, 0x0, 0x0, 0x8, 0xe, 0x8e, 0x1f, 0xf,
    0xc, 0x8, 0x8, 0x0, 0x0, 0x0, 0x0, 0x0, 0x33, 0x10, 0x10, 0x10, 0x0, 0x0, 0x0, 0x0,
    0xd3, 0x87, 0x97, 0xf, 0x2f, 0x7, 0x0, 0x0, 0x4f, 0x1f, 0xf, 0x4f, 0xe, 0x8, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x8, 0x8, 0xc, 0xc, 0xc, 0x0, 0x0, 0x0, 0x10, 0x10, 0x30, 0x30, 0x10,
    0x0, 0x0, 0x1, 0x3, 0x87, 0x87, 0x87, 0x47, 0x0, 0x0, 0xe, 0xf, 0xf, 0xf, 0xf, 0xf,
    0xc, 0xc, 0xc, 0x8, 0x8, 0x0, 0x0, 0x0, 0x11, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xef, 0x47, 0x7, 0x7, 0x3, 0x1, 0x0, 0x0, 0xf, 0xf, 0xf, 0xf, 0xf, 0xe, 0x0, 0x0,
    0x0, 0x0, 0xc, 0x68, 0x68, 0x68, 0x6e, 0x6e, 0x0, 0x0, 0x0, 0x0, 0x0, 0x1, 0x1, 0x2,
    0x0, 0x0, 0x0, 0x1, 0xf, 0xf, 0xf, 0xf, 0x0, 0x0, 0x3, 0xf, 0xf, 0xf, 0xf, 0xf,
    0x68, 0x68, 0x68, 0x68, 0x68, 0xc, 0x0, 0x0, 0x2, 0x1, 0x1, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xf, 0xb, 0xc, 0xf, 0x1, 0x0, 0x0, 0x0, 0xf, 0xf, 0x7, 0xc, 0xf, 0x3, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x8, 0xc, 0xc, 0xc, 0x0, 0x0, 0x0, 0x0, 0x1, 0x1, 0x1, 0x20,
    0x0, 0x0, 0x7, 0xf, 0xf, 0xf, 0xf, 0xf, 0x0, 0x0, 0xc, 0xf, 0xcf, 0x2f, 0xf, 0xf,
    0x8, 0xc, 0xc, 0x8, 0x0, 0x0, 0x0, 0x0, 0x10, 0x0, 0x1, 0x1, 0x1, 0x0, 0x0, 0x0,
    0x87, 0xf, 0xf, 0xf, 0xf, 0xf, 0x0, 0x0, 0xf, 0xf, 0xf, 0xf, 0xf, 0xc, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x80, 0x48, 0x84, 0xc2, 0xe0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x2, 0x2, 0x3,
    0x0, 0x0, 0x0, 0x30, 0x52, 0x61, 0xf1, 0xbc, 0x0, 0x0, 0xe0, 0xb4, 0x7c, 0xe1, 0x5b, 0xa5,
    0x68, 0x84, 0xc0, 0x80, 0x0, 0x0, 0x0, 0x0, 0x2, 0x2, 0x4, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xd2, 0x63, 0x52, 0x30, 0x0, 0x0, 0x0, 0x0, 0xf5, 0xe1, 0x5a, 0xbe, 0xe0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0xf, 0x33, 0x31, 0x71, 0xf3, 0x0, 0x0, 0x0, 0x8, 0xc, 0x8e, 0xcf, 0x88,
    0xcc, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x10, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xf0, 0xf3, 0x71, 0x31, 0x33, 0xf, 0x0, 0x0, 0xff, 0x88, 0xcf, 0x8e, 0xc, 0x8, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x88, 0xcc, 0x0, 0x0, 0x0, 0x0, 0x0, 0x10, 0x10, 0x20,
    0x0, 0x0, 0x0, 0x0, 0x0, 0xe0, 0xe0, 0xf1, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x88, 0xdd,
    0x22, 0xcc, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x20, 0x20, 0x10, 0x10, 0x0, 0x0, 0x0, 0x0,
    0xe0, 0xf1, 0xe0, 0xe0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0xee, 0xcc, 0x88, 0x8c, 0x4e, 0xee, 0x88, 0x0, 0x0, 0x0, 0x11, 0x33, 0x33, 0x77, 0x77,
    0x0, 0x11, 0xff, 0xff, 0x8f, 0xf, 0x3c, 0xbc, 0x0, 0x7f, 0xbf, 0x7f, 0xaf, 0x5f, 0x7f, 0xff,
    0x88, 0xee, 0xee, 0xcc, 0x88, 0xcc, 0xee, 0x0, 0x77, 0x77, 0x33, 0x33, 0x11, 0x0, 0x0, 0x0,
    0xff, 0xff, 0x8f, 0xf, 0x3c, 0xbc, 0x11, 0x0, 0xff, 0xff, 0xff, 0x7f, 0x7f, 0xff, 0xff, 0x0,
    0x0, 0xcc, 0xee, 0xee, 0x8c, 0x8, 0xcc, 0xee, 0x0, 0x0, 0x0, 0x11, 0x33, 0x33, 0x77, 0x77,
    0x0, 0x11, 0xff, 0xff, 0x8f, 0xf, 0x3c, 0xbc, 0x0, 0x7f, 0xbf, 0x7f, 0xaf, 0x5f, 0x7f, 0xff,
    0xee, 0xcc, 0x88, 0xcc, 0xee, 0xee, 0xcc, 0x0, 0x77, 0x77, 0x33, 0x33, 0x11, 0x0, 0x0, 0x0,
    0xff, 0xff, 0x8f, 0xf, 0x3c, 0xbc, 0x11, 0x0, 0xff, 0xff, 0xff, 0x7f, 0x7f, 0xff, 0xff, 0x0,
    0x0, 0x0, 0x0, 0xee, 0xee, 0xee, 0xcc, 0xcc, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x60, 0x69, 0xf, 0x71, 0x69, 0xf, 0x17, 0x0, 0x0, 0x0, 0x88, 0xee, 0xff, 0xff, 0xff,
    0xcc, 0xcc, 0xcc, 0xee, 0xee, 0xee, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x11, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xff, 0xff, 0xff, 0x77, 0x33, 0x0, 0x0, 0x0,
    0x0, 0xee, 0xee, 0xee, 0xcc, 0xcc, 0xcc, 0xcc, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x60, 0x69, 0xf, 0x71, 0x69, 0xf, 0x17, 0x0, 0x0, 0x0, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xcc, 0xcc, 0xee, 0xee, 0xee, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x11, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xff, 0x77, 0x33, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x44, 0xee, 0xee, 0xee, 0xee, 0xee, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x11, 0x11, 0x11, 0x0,
    0xee, 0x66, 0x66, 0xee, 0xee, 0xee, 0x66, 0x22, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x44, 0xee, 0xee, 0xee, 0xee, 0x66, 0x66, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x66, 0x66, 0x66, 0x66, 0xee, 0xee, 0x66, 0x22, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x8, 0xc, 0xe, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0x7, 0x7, 0x7, 0x3,
    0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf,
    0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0x3, 0x1, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xf, 0xf, 0xf, 0x7, 0x3, 0x1, 0x0, 0x0, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0x7, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x3, 0x7, 0x7, 0x7, 0xf, 0xf, 0xf, 0xf,
    0x0, 0x8, 0xc, 0xe, 0xf, 0xf, 0xf, 0xf, 0x0, 0x0, 0x0, 0x0, 0x0, 0x8, 0xc, 0xe,
    0xf, 0xf, 0xf, 0xf, 0xe, 0xe, 0xe, 0xc, 0x0, 0x1, 0x3, 0x7, 0xf, 0xf, 0xf, 0xf,
    0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf,
    0xc, 0x8, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf,
    0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xe, 0x0, 0xf, 0xf, 0xf, 0xe, 0xc, 0x8, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xc, 0xe, 0xe, 0xe, 0xf, 0xf, 0xf, 0xf, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x1, 0x3, 0x7, 0x0, 0x1, 0x3, 0x7, 0xf, 0xf, 0xf, 0xf,
    0xe, 0xe, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0x7, 0x7, 0x7, 0x3,
    0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf,
    0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0x3, 0x1, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xf, 0xf, 0xf, 0x7, 0x3, 0x1, 0x0, 0x0, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0x7, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x1, 0x3,
    0x0, 0x0, 0x1, 0x3, 0x7, 0xf, 0xf, 0xf, 0x0, 0x0, 0x8, 0x8, 0xc, 0xc, 0xe, 0xe,
    0x0, 0x0, 0x0, 0x8, 0x8, 0x8, 0xc, 0xc, 0x3, 0x7, 0x7, 0x7, 0xf, 0xf, 0xf, 0xf,
    0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf,
    0xf, 0xf, 0xf, 0xf, 0xe, 0xe, 0xe, 0xc, 0x7, 0x7, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf,
    0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf,
    0xc, 0x8, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf,
    0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xe, 0x0, 0xf, 0xf, 0xf, 0xe, 0xc, 0x8, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x8, 0xc, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x1, 0x1, 0x3, 0x3, 0x7, 0x7, 0x0, 0x0, 0x8, 0xc, 0xe, 0xf, 0xf, 0xf,
    0xc, 0xe, 0xe, 0xe, 0xf, 0xf, 0xf, 0xf, 0x0, 0x0, 0x0, 0x1, 0x1, 0x1, 0x3, 0x3,
    0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf,
    0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0x7, 0x7, 0x7, 0x3,
    0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf,
    0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0x3, 0x1, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xf, 0xf, 0xf, 0x7, 0x3, 0x1, 0x0, 0x0, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0x7, 0x0,
    0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x1, 0x3,
    0x0, 0x0, 0x1, 0x3, 0x7, 0xf, 0xf, 0xf, 0x0, 0x7, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf,
    0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0x3, 0x7, 0x7, 0x7, 0xf, 0xf, 0xf, 0xf,
    0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf,
    0xf, 0xf, 0xf, 0xf, 0xe, 0xe, 0xe, 0xc, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf,
    0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf,
    0xc, 0x8, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf,
    0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xe, 0x0, 0xf, 0xf, 0xf, 0xe, 0xc, 0x8, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x8, 0xc, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf,
    0x0, 0xe, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0x0, 0x0, 0x8, 0xc, 0xe, 0xf, 0xf, 0xf,
    0xc, 0xe, 0xe, 0xe, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf,
    0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf, 0xf,
    0x0, 0xe0, 0xc0, 0x80, 0xc0, 0xe0, 0xe0, 0x80, 0x0, 0x0, 0x0, 0x10, 0x30, 0x30, 0x70, 0x70,
    0x0, 0x10, 0xf0, 0xf0, 0xf0, 0xf3, 0xf3, 0xf0, 0x0, 0xf0, 0xf1, 0xf2, 0xf2, 0xf1, 0xf1, 0xf2,
    0x80, 0xe0, 0xe0, 0xc0, 0x80, 0xc0, 0xe0, 0x0, 0x70, 0x70, 0x30, 0x30, 0x10, 0x0, 0x0, 0x0,
    0xf0, 0xf3, 0xf3, 0xf0, 0xf0, 0xf0, 0x10, 0x0, 0xf2, 0xf1, 0xf1, 0xf2, 0xf2, 0xf1, 0xf0, 0x0,
    0x0, 0xc0, 0xe0, 0xe0, 0xc0, 0x80, 0xc0, 0xe0, 0x0, 0x0, 0x0, 0x10, 0x30, 0x30, 0x70, 0x70,
    0x0, 0x10, 0xf0, 0xf0, 0xf0, 0xf3, 0xf3, 0xf0, 0x0, 0xf0, 0xf1, 0xf2, 0xf2, 0xf1, 0xf1, 0xf2,
    0xe0, 0xc0, 0x80, 0xc0, 0xe0, 0xe0, 0xc0, 0x0, 0x70, 0x70, 0x30, 0x30, 0x10, 0x0, 0x0, 0x0,
    0xf0, 0xf3, 0xf3, 0xf0, 0xf0, 0xf0, 0x10, 0x0, 0xf2, 0xf1, 0xf1, 0xf2, 0xf2, 0xf1, 0xf0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0xee, 0xcc, 0x88, 0xcc, 0xee, 0xee, 0x88, 0x0, 0x0, 0x0, 0x11, 0x33, 0x33, 0x77, 0x77,
    0x0, 0x11, 0xbc, 0x3c, 0xf, 0x8f, 0xff, 0xff, 0x0, 0xff, 0xff, 0x7f, 0x7f, 0xff, 0xff, 0xff,
    0x88, 0xee, 0xee, 0xcc, 0x88, 0xcc, 0xee, 0x0, 0x77, 0x77, 0x33, 0x33, 0x11, 0x0, 0x0, 0x0,
    0xbc, 0x3c, 0xf, 0x8f, 0xff, 0xff, 0x11, 0x0, 0xff, 0x7f, 0x7f, 0xff, 0xff, 0xff, 0xff, 0x0,
    0x0, 0xcc, 0xee, 0xee, 0xcc, 0x88, 0xcc, 0xee, 0x0, 0x0, 0x0, 0x11, 0x33, 0x33, 0x77, 0x77,
    0x0, 0x11, 0xbc, 0x3c, 0xf, 0x8f, 0xff, 0xff, 0x0, 0xff, 0xff, 0x7f, 0x7f, 0xff, 0xff, 0xff,
    0xee, 0xcc, 0x88, 0xcc, 0xee, 0xee, 0xcc, 0x0, 0x77, 0x77, 0x33, 0x33, 0x11, 0x0, 0x0, 0x0,
    0xbc, 0x3c, 0xf, 0x8f, 0xff, 0xff, 0x11, 0x0, 0xff, 0x7f, 0x7f, 0xff, 0xff, 0xff, 0xff, 0x0,
    0x0, 0xee, 0xcc, 0x88, 0xcc, 0xee, 0xee, 0x88, 0x0, 0x0, 0x0, 0x11, 0x33, 0x33, 0x77, 0x77,
    0x0, 0x11, 0xff, 0xcf, 0x8f, 0x8f, 0xcf, 0xff, 0x0, 0xff, 0xff, 0x7f, 0xf3, 0xf3, 0x7f, 0xff,
    0x88, 0xee, 0xee, 0xcc, 0x88, 0xcc, 0xee, 0x0, 0x77, 0x77, 0x33, 0x33, 0x11, 0x0, 0x0, 0x0,
    0xff, 0xcf, 0x8f, 0x8f, 0xcf, 0xff, 0x11, 0x0, 0xff, 0x7f, 0xf3, 0xf3, 0x7f, 0xff, 0xff, 0x0,
    0x0, 0xcc, 0xee, 0xee, 0xcc, 0x88, 0xcc, 0xee, 0x0, 0x0, 0x0, 0x11, 0x33, 0x33, 0x77, 0x77,
    0x0, 0x11, 0xff, 0xcf, 0x8f, 0x8f, 0xcf, 0xff, 0x0, 0xff, 0xff, 0x7f, 0xf3, 0xf3, 0x7f, 0xff,
    0xee, 0xcc, 0x88, 0xcc, 0xee, 0xee, 0xcc, 0x0, 0x77, 0x77, 0x33, 0x33, 0x11, 0x0, 0x0, 0x0,
    0xff, 0xcf, 0x8f, 0x8f, 0xcf, 0xff, 0x11, 0x0, 0xff, 0x7f, 0xf3, 0xf3, 0x7f, 0xff, 0xff, 0x0,
    0x0, 0xee, 0xcc, 0x88, 0xcc, 0xee, 0xee, 0x88, 0x0, 0x0, 0x0, 0x11, 0x33, 0x33, 0x77, 0x77,
    0x0, 0x11, 0xff, 0xff, 0x8f, 0xf, 0x3c, 0xbc, 0x0, 0xff, 0xff, 0xff, 0xff, 0x7f, 0x7f, 0xff,
    0x88, 0xee, 0xee, 0xcc, 0x88, 0xcc, 0xee, 0x0, 0x77, 0x77, 0x33, 0x33, 0x11, 0x0, 0x0, 0x0,
    0xff, 0xff, 0x8f, 0xf, 0x3c, 0xbc, 0x11, 0x0, 0xff, 0xff, 0xff, 0x7f, 0x7f, 0xff, 0xff, 0x0,
    0x0, 0xcc, 0xee, 0xee, 0xcc, 0x88, 0xcc, 0xee, 0x0, 0x0, 0x0, 0x11, 0x33, 0x33, 0x77, 0x77,
    0x0, 0x11, 0xff, 0xff, 0x8f, 0xf, 0x3c, 0xbc, 0x0, 0xff, 0xff, 0xff, 0xff, 0x7f, 0x7f, 0xff,
    0xee, 0xcc, 0x88, 0xcc, 0xee, 0xee, 0xcc, 0x0, 0x77, 0x77, 0x33, 0x33, 0x11, 0x0, 0x0, 0x0,
    0xff, 0xff, 0x8f, 0xf, 0x3c, 0xbc, 0x11, 0x0, 0xff, 0xff, 0xff, 0x7f, 0x7f, 0xff, 0xff, 0x0,
    0x0, 0xee, 0xcc, 0x88, 0xcc, 0xee, 0xee, 0x88, 0x0, 0x0, 0x0, 0x1, 0x30, 0x30, 0x67, 0x77,
    0x0, 0x11, 0xff, 0x3f, 0x1f, 0x1f, 0x3f, 0xff, 0x0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0x88, 0xee, 0xee, 0xcc, 0x88, 0xcc, 0xee, 0x0, 0x77, 0x67, 0x30, 0x30, 0x1, 0x0, 0x0, 0x0,
    0xff, 0x3f, 0x1f, 0x1f, 0x3f, 0xff, 0x11, 0x0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x0,
    0x0, 0xcc, 0xee, 0xee, 0xcc, 0x88, 0xcc, 0xee, 0x0, 0x0, 0x0, 0x1, 0x30, 0x30, 0x67, 0x77,
    0x0, 0x11, 0xff, 0x3f, 0x1f, 0x1f, 0x3f, 0xff, 0x0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xee, 0xcc, 0x88, 0xcc, 0xee, 0xee, 0xcc, 0x0, 0x77, 0x67, 0x30, 0x30, 0x1, 0x0, 0x0, 0x0,
    0xff, 0x3f, 0x1f, 0x1f, 0x3f, 0xff, 0x11, 0x0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x7, 0x8, 0x8, 0x7, 0x0, 0x7, 0x8, 0x0, 0xc, 0x2, 0x2, 0xc, 0x0, 0xc, 0x2,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x8, 0x7, 0x0, 0x6, 0x9, 0x8, 0x8, 0x6, 0x2, 0xc, 0x0, 0x2, 0x2, 0xa, 0x6, 0x2,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x7, 0x8, 0x8, 0x7, 0x0, 0x7, 0x8, 0x0, 0xc, 0x2, 0x2, 0xc, 0x0, 0xc, 0x2,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x8, 0x7, 0x0, 0x0, 0xf, 0x4, 0x2, 0x1, 0x2, 0xc, 0x0, 0x8, 0xe, 0x8, 0x8, 0x8,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x7, 0x8, 0x8, 0x7, 0x0, 0x7, 0x8, 0x0, 0xc, 0x2, 0x2, 0xc, 0x0, 0xc, 0x2,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x8, 0x7, 0x0, 0x6, 0x9, 0x9, 0x9, 0x6, 0x2, 0xc, 0x0, 0xc, 0x2, 0x2, 0x2, 0xc,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x7, 0x8, 0x8, 0x7, 0x0, 0x7, 0x8, 0x8, 0xc, 0x2, 0x2, 0xc, 0x0, 0xc, 0x2, 0x2,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x7, 0x0, 0x9, 0x9, 0x9, 0x7, 0x0, 0xf, 0xc, 0x0, 0xc, 0x2, 0x2, 0xc, 0x0, 0xe,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xcc, 0xcc, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x66, 0x77,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x11,
    0xcc, 0xcc, 0xcc, 0x88, 0x88, 0x0, 0x0, 0x0, 0x77, 0x77, 0x77, 0x33, 0x33, 0x11, 0x0, 0x0,
    0x88, 0xcc, 0xee, 0xff, 0xff, 0xff, 0x77, 0x0, 0x33, 0x77, 0xff, 0xff, 0xff, 0xff, 0xcc, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x11, 0x33, 0x33, 0x77, 0x77,
    0x0, 0x0, 0x77, 0xff, 0xff, 0xff, 0xee, 0xcc, 0x0, 0x0, 0xcc, 0xcc, 0x88, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x77, 0x77, 0x77, 0x33, 0x33, 0x11, 0x0, 0x0,
    0x88, 0xcc, 0xee, 0xff, 0xff, 0xff, 0x77, 0x0, 0x0, 0x0, 0x0, 0x0, 0x88, 0xcc, 0xcc, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x88, 0x88, 0xcc, 0xcc, 0x0, 0x0, 0x0, 0x11, 0x33, 0x33, 0x77, 0x77,
    0x0, 0x0, 0x0, 0x88, 0x88, 0xcc, 0xcc, 0xcc, 0x0, 0x0, 0x0, 0x33, 0x33, 0x77, 0x77, 0x77,
    0xcc, 0xcc, 0xcc, 0x88, 0x88, 0x0, 0x0, 0x0, 0x77, 0x77, 0x77, 0x33, 0x33, 0x11, 0x0, 0x0,
    0xee, 0xee, 0xee, 0xff, 0xff, 0xff, 0x77, 0x0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xcc, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x88, 0x88, 0x0, 0x0, 0x0, 0x0, 0x0, 0x11, 0x33, 0x33, 0x77, 0x77,
    0x0, 0x0, 0x77, 0xff, 0xff, 0xff, 0xff, 0xff, 0x0, 0x0, 0xcc, 0xff, 0xff, 0xff, 0xee, 0x0,
    0x0, 0x0, 0x0, 0x88, 0x88, 0x0, 0x0, 0x0, 0x77, 0x77, 0x77, 0x33, 0x33, 0x11, 0x0, 0x0,
    0xcc, 0xff, 0xff, 0xff, 0xff, 0xff, 0x77, 0x0, 0x0, 0x0, 0xee, 0xff, 0xff, 0xff, 0xcc, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x88, 0x88, 0xcc, 0xcc, 0x0, 0x0, 0x0, 0x11, 0x33, 0x33, 0x77, 0x77,
    0x0, 0x0, 0x77, 0xff, 0xff, 0xff, 0xff, 0xff, 0x0, 0x0, 0xcc, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xcc, 0xcc, 0xcc, 0x88, 0x88, 0x0, 0x0, 0x0, 0x77, 0x77, 0x77, 0x33, 0x33, 0x11, 0x0, 0x0,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x77, 0x0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xcc, 0x0,
    0x1, 0x2, 0x4, 0xc, 0x8, 0x84, 0x84, 0x8, 0x1, 0x0, 0x0, 0x0, 0x9, 0x5, 0x3, 0x0,
    0x0, 0x8, 0x7, 0x78, 0xfa, 0xf5, 0xea, 0x7b, 0x0, 0x0, 0x0, 0xb, 0xb5, 0xea, 0x77, 0x32,
    0x8, 0x84, 0x84, 0x8, 0xc, 0x4, 0x2, 0x1, 0x0, 0x1, 0x1, 0x1, 0x3, 0x4, 0x8, 0x0,
    0x26, 0x5d, 0xb2, 0x7c, 0x7, 0x0, 0x0, 0x0, 0x72, 0xe6, 0xcc, 0xfc, 0xe3, 0xe, 0x0, 0x0,
    0x0, 0x60, 0x60, 0xe0, 0xe0, 0xe8, 0xcc, 0x88, 0x0, 0x0, 0x0, 0x1, 0x0, 0x0, 0x67, 0x77,
    0x0, 0x11, 0xff, 0x3f, 0x1f, 0x1f, 0x3f, 0xff, 0x0, 0x0, 0xf0, 0xf8, 0xfd, 0xff, 0xff, 0xff,
    0x88, 0xee, 0xee, 0xcc, 0x88, 0xcc, 0xee, 0x0, 0x77, 0x67, 0x0, 0x0, 0x1, 0x0, 0x0, 0x0,
    0xff, 0x3f, 0x1f, 0x1f, 0x3f, 0xff, 0x11, 0x0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x0,
    0x0, 0x60, 0x60, 0xe0, 0xe0, 0xe8, 0xcc, 0x88, 0x0, 0x0, 0x0, 0x11, 0x23, 0x23, 0x77, 0x77,
    0x0, 0x11, 0xff, 0x1d, 0xc, 0xf, 0x1f, 0xff, 0x0, 0x0, 0xf0, 0xf8, 0xfd, 0xff, 0xff, 0xff,
    0x88, 0xee, 0xee, 0xcc, 0x88, 0xcc, 0xee, 0x0, 0x77, 0x77, 0x23, 0x23, 0x11, 0x0, 0x0, 0x0,
    0xff, 0x1d, 0xc, 0xf, 0x1f, 0xff, 0x11, 0x0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x11, 0x11, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0xff, 0xff, 0xff, 0x77, 0x33, 0x11, 0x0, 0x0, 0x0, 0xcc, 0xee, 0xee, 0xff, 0xff,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x11, 0x11, 0x0,
    0x0, 0x11, 0x33, 0x77, 0xff, 0xff, 0xff, 0x0, 0xff, 0xff, 0xff, 0xee, 0xee, 0xcc, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x77, 0xff, 0x77, 0x77, 0x33, 0x11, 0x11, 0x0, 0x0, 0xcc, 0xee, 0xee, 0xff, 0xff, 0xff,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x11, 0x11, 0x33, 0x77, 0x77, 0xff, 0x77, 0xee, 0xff, 0xff, 0xff, 0xee, 0xee, 0xcc, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x33, 0x33, 0x33, 0x11, 0x11, 0x11, 0x0, 0x0, 0x88, 0xcc, 0xee, 0xee, 0xff, 0xff, 0xff,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x11, 0x11, 0x11, 0x33, 0x33, 0x33, 0xee, 0xff, 0xff, 0xff, 0xee, 0xee, 0xcc, 0x88,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x11, 0x11, 0x11, 0x11, 0x0, 0x0, 0x0, 0x0, 0xcc, 0xee, 0xee, 0xff, 0xff, 0xff, 0xff,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x11, 0x11, 0x11, 0x11, 0xee, 0xff, 0xff, 0xff, 0xff, 0xee, 0xee, 0xcc,
    0x0, 0x0, 0x0, 0x0, 0x88, 0x88, 0x88, 0x88, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x66, 0x77, 0x77, 0x77, 0xff, 0xff, 0xff,
    0x0, 0x88, 0x88, 0x88, 0x88, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xff, 0xff, 0xff, 0xff, 0x77, 0x77, 0x77, 0x66,
    0x0, 0x0, 0x88, 0x88, 0xcc, 0xcc, 0xcc, 0x88, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x11, 0x33, 0x33, 0x33, 0x77, 0x77, 0xff,
    0x0, 0x88, 0xcc, 0xcc, 0xcc, 0x88, 0x88, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xff, 0xff, 0x77, 0x77, 0x33, 0x33, 0x33, 0x11,
    0x0, 0x0, 0xcc, 0xee, 0xee, 0xee, 0xee, 0xcc, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x11, 0x33, 0x33, 0x77,
    0x88, 0xcc, 0xee, 0xee, 0xee, 0xee, 0xcc, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xff, 0x77, 0x33, 0x33, 0x11, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x44, 0xee, 0xee, 0xee, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x33, 0x77,
    0xcc, 0xee, 0xee, 0xee, 0x44, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xff, 0x77, 0x33, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x44, 0xee, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x33,
    0xcc, 0xee, 0x44, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xff, 0x33, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xcc, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x22, 0x44, 0x11, 0x22, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x22, 0x11, 0x0, 0x0, 0x0, 0x11, 0x99, 0x44, 0x0, 0x0,
    0x0, 0x22, 0x11, 0x88, 0x44, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x11, 0x22, 0x0, 0x11, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x88, 0x22, 0x22, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
};

static const uint8_t asset_hwcolors[32] = {
    0x0, 0x7, 0x66, 0xef, 0x0, 0xf8, 0xea, 0x6f, 0x0, 0x3f, 0x0, 0xc9, 0x38, 0xaa, 0xaf, 0xf6,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
};

static const uint8_t asset_palette[256] = {
    0x0, 0x0, 0x0, 0x0, 0x0, 0xf, 0xb, 0x1, 0x0, 0x0, 0x0, 0x0, 0x0, 0xf, 0xb, 0x3,
    0x0, 0x0, 0x0, 0x0, 0x0, 0xf, 0xb, 0x5, 0x0, 0x0, 0x0, 0x0, 0x0, 0xf, 0xb, 0x7,
    0x0, 0x0, 0x0, 0x0, 0x0, 0xb, 0x1, 0x9, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xf, 0x0, 0xe, 0x0, 0x1, 0xc, 0xf,
    0x0, 0xe, 0x0, 0xb, 0x0, 0xc, 0xb, 0xe, 0x0, 0xc, 0xf, 0x1, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x1, 0x2, 0xf, 0x0, 0x7, 0xc, 0x2, 0x0, 0x9, 0x6, 0xf, 0x0, 0xd, 0xc, 0xf,
    0x0, 0x5, 0x3, 0x9, 0x0, 0xf, 0xb, 0x0, 0x0, 0xe, 0x0, 0xb, 0x0, 0xe, 0x0, 0xb,
    0x0, 0x0, 0x0, 0x0, 0x0, 0xf, 0xe, 0x1, 0x0, 0xf, 0xb, 0xe, 0x0, 0xe, 0x0, 0xf,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
};

#endif /* ARCADE_INCLUDE_ART */
