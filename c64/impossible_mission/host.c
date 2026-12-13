/* Desktop presentation adapter for Impossible Mission (C64).
 *
 * Uses the shared C64 VIC-II and SID shims in ../shared/ (shared with the
 * Ghostbusters port). All hardware-specific video rendering, row-split charset
 * switching, sprite rasterization, SID synthesis, and optional SDL2 I/O live
 * here, outside impossible_mission_c64.c.
 *
 * Headless screenshot / audio smoke test:
 *   cc -std=c99 -O2 -I compiler/include ports/c64/impossible_mission/host.c -o build/im_host
 *   ./build/im_host <unpacked_62464_bin_or_prg> [out.ppm]
 *
 * Interactive SDL2 build:
 *   cc -std=c99 -O2 -DIM_SDL $(sdl2-config --cflags) -I compiler/include \
 *      ports/c64/impossible_mission/host.c $(sdl2-config --libs) -o build/im_host_sdl
 */
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void im_host_voice(uint8_t ch, uint8_t wave, uint16_t step, uint8_t volume);
static void im_host_pulse(uint8_t ch, uint16_t width);
static void im_host_env(uint8_t ch, uint8_t a, uint8_t d, uint8_t s, uint8_t r);
static void im_host_gate(uint8_t ch, uint8_t on);
static void im_host_volume(uint8_t level);
#define EB_HW_VOICE_WRITE im_host_voice
#define EB_HW_VOICE_PULSE im_host_pulse
#define EB_HW_VOICE_ENVELOPE im_host_env
#define EB_HW_VOICE_GATE im_host_gate
#define EB_HW_AUDIO_VOLUME im_host_volume
#include "impossible_mission_c64.c"
#include "../shared/c64_vic.h"
#include "../shared/c64_sid.h"
#include "../shared/c64_ess.h"
#include "../shared/c64_chargen_alnum.h"
#include "epyx_art.h"

/* Compile-time switch for desktop testing cheat hotkeys (set -DIM_CHEATS=0 to disable). */
#ifndef IM_CHEATS
#define IM_CHEATS 1
#endif

#ifdef IM_SDL
#include <SDL.h>
#endif

/* C64 VIC Bank 1 ($4000..$7FFF), minimap border tiles ($B563..$B592),
 * and ESS speech ROM ($E000..$FBFF). */
static uint8_t vic_bank1[16384];
static uint8_t host_sprites[16384];
static uint8_t room_charset[2048];
static uint8_t pocket_charset[2048];
static uint8_t title_charset[2048];
static uint8_t elvin_charset[2048];
static uint8_t title_base_screen[IM_SCREEN_BYTES];
static uint8_t title_base_color[IM_SCREEN_BYTES];
static uint8_t minimap_border_tiles[48];
static uint8_t ess_tables[0x1c00u];
static uint8_t host_vic_regs[48];
static uint8_t host_spr_ptrs[8];
static uint8_t host_sid_regs[25];
static c64_row_split_t host_splits[25];
static c64_sid_t host_sid;
static c64_ess_t host_ess;
static uint8_t host_title_active;
static uint8_t host_intro_active;
static uint8_t host_elvin_active;
static uint8_t host_score_decorated;
static uint8_t host_death_stage_timer;
static uint32_t host_erode_rng = 0x12345678u;

/* $B78A..$B9FA: Authentic 1984 C64 5-panel chrome-blue riveted end-of-game score screen. */
static void host_score_put_u16(uint16_t off, uint16_t val)
{
    uint8_t d = 4u;
    for (;;) {
        im_screen[off + d] = (uint8_t)(0x8bu + (uint8_t)(val % 10u));
        im_color[off + d] = 0x01u;
        val = (uint16_t)(val / 10u);
        if (val == 0u || d == 0u) break;
        --d;
    }
}

static void host_score_draw_box(uint8_t top_row, uint8_t bot_row)
{
    uint8_t c, r;
    uint16_t o = im_rowcol_off(top_row, 0u);
    im_screen[o + 0u] = 0xc8u; im_screen[o + 1u] = 0xc9u;
    for (c = 2u; c < 38u; ++c) im_screen[o + c] = 0xcau;
    im_screen[o + 38u] = 0xcbu; im_screen[o + 39u] = 0xccu;
    im_screen[o + 4u] = 0xdau; im_screen[o + 6u] = 0xdau; im_screen[o + 8u] = 0xdau;
    im_screen[o + 31u] = 0xdau; im_screen[o + 33u] = 0xdau; im_screen[o + 35u] = 0xdau;

    for (r = (uint8_t)(top_row + 1u); r < bot_row; ++r) {
        o = im_rowcol_off(r, 0u);
        im_screen[o + 0u] = 0xcdu;
        im_screen[o + 1u] = (r == (uint8_t)(bot_row - 1u)) ? 0xceu : 0xd8u;
        im_screen[o + 38u] = (r == (uint8_t)(bot_row - 1u)) ? 0xcfu : 0xd7u;
        im_screen[o + 39u] = 0xd0u;
    }

    o = im_rowcol_off(bot_row, 0u);
    im_screen[o + 0u] = 0xd1u; im_screen[o + 1u] = 0xd2u;
    for (c = 2u; c < 38u; ++c) im_screen[o + c] = 0xd3u;
    im_screen[o + 38u] = 0xd5u; im_screen[o + 39u] = 0xd6u;
    im_screen[o + 4u] = 0xd4u; im_screen[o + 6u] = 0xd4u; im_screen[o + 8u] = 0xd4u;
    im_screen[o + 31u] = 0xd4u; im_screen[o + 33u] = 0xd4u; im_screen[o + 35u] = 0xd4u;
}

static void host_score_decorate(void)
{
    uint8_t i;
    uint8_t won = im_state.mission_won;
    uint16_t rem_sec = 0u;
    uint8_t *sp;
    uint8_t *cp;

    im_state.bg_color = 0x00u;
    im_state.bg1_color = 0x03u;
    im_state.bg2_color = 0x0eu;
    im_clear_screen();
    im_fill_buf1000(im_color, 0x09u);

    host_score_draw_box(0u, 3u);
    host_score_draw_box(4u, 7u);
    host_score_draw_box(8u, 10u);
    host_score_draw_box(11u, 15u);
    host_score_draw_box(16u, 24u);

    if (won != 0u) {
        uint8_t hr = (im_state.clock_hour == 0x12u) ? 0u : im_state.clock_hour;
        if (hr < 6u) {
            uint8_t m = (uint8_t)(((im_state.clock_min >> 4) * 10u) + (im_state.clock_min & 0x0fu));
            uint8_t s = (uint8_t)(((im_state.clock_sec >> 4) * 10u) + (im_state.clock_sec & 0x0fu));
            uint16_t elapsed = (uint16_t)((uint16_t)hr * 3600u + (uint16_t)m * 60u + (uint16_t)s);
            if (elapsed < 21600u) rem_sec = (uint16_t)(21600u - elapsed);
        }
    }

    im_end_puts(im_rowcol_off(1u, 4u), "PUZZLE PIECES FOUND", 0x07u);
    host_score_put_u16(im_rowcol_off(1u, 30u), (uint16_t)im_state.pieces_found);
    im_end_puts(im_rowcol_off(2u, 4u), "PASSWORDS FOUND", 0x07u);
    host_score_put_u16(im_rowcol_off(2u, 30u), (uint16_t)im_state.codes_found);

    im_end_puts(im_rowcol_off(5u, 4u), "PUZZLES SOLVED", 0x07u);
    host_score_put_u16(im_rowcol_off(5u, 30u), (uint16_t)im_state.puzzles_solved);
    im_end_puts(im_rowcol_off(6u, 4u), "SECONDS REMAINING", 0x07u);
    host_score_put_u16(im_rowcol_off(6u, 30u), rem_sec);

    if (won != 0u) {
        im_end_puts(im_rowcol_off(9u, 5u), "M I S S I O N  C O M P L E T E", 0x05u);
    } else {
        im_end_puts(im_rowcol_off(9u, 3u), "M I S S I O N  T E R M I N A T E D", 0x02u);
    }

    im_end_puts(im_rowcol_off(13u, 5u), "T O T A L   S C O R E", 0x07u);
    sp = im_screen + im_rowcol_off(13u, 29u);
    cp = im_color + im_rowcol_off(13u, 29u);
    for (i = 3u; i > 0u; ) {
        uint8_t b = im_state.score_bcd[--i];
        *sp++ = (uint8_t)(0x8bu + (b >> 4));
        *sp++ = (uint8_t)(0x8bu + (b & 0x0fu));
        *cp++ = 0x01u;
        *cp++ = 0x01u;
    }

    im_end_puts(im_rowcol_off(18u, 9u), "H A L L  O F  F A M E", 0x07u);
    im_end_puts(im_rowcol_off(21u, 8u), "PRESS FIRE TO PLAY AGAIN", 0x03u);
}

#if IM_CHEATS
static uint8_t host_cheat_immune;
static uint8_t host_cheat_special_idx;

/* Cleanly close any room/terminal/pocket state and warp into elevator shaft
 * (0..7) at its top, optionally scrolling down to an exact floor & doorway
 * side (target_floor < 0 = stop at top; target_side: 0=right, 1=left). */
static void host_cheat_warp_elevator(uint8_t shaft, int8_t target_floor, uint8_t target_side, uint8_t raster)
{
    uint8_t top_y = 0xb8u;
    uint8_t y;
    uint16_t step;

    shaft &= 7u;
    im_search_close();
    im_state.in_room = 0u;
    im_state.terminal_req = 0u;
    im_state.term_ui_open = 0u;
    im_state.simon_req = 0u;
    im_state.simon_state = 0u;
    im_state.simon_freq = 0u;
    im_state.pocket_ui = 0u;
    im_state.pocket_mode = 0u;
    im_state.pocket_req = 0u;
    im_state.pocket_drag = 0xffu;
    im_state.clock_paused = 0u;
    im_state.timeout = 0u;
    im_state.death_timer = 0u;
    im_state.agent_dying = 0u;
    im_state.control_req = 0u;
    im_state.game_over = 0u;
    im_state.elev_moving = 0u;
    im_state.top_cap = 0u;
    im_state.bot_cap = 0u;

    im_state.elev_x = (uint8_t)(0x6bu + (uint8_t)(shaft << 4));
    for (y = 0xb8u; y < 0xe8u; ++y) {
        im_state.elev_y = y;
        if (im_map_probe_bot() != 0xffu) {
            top_y = y;
            break;
        }
    }
    im_state.elev_y = top_y;
    im_return_to_elevator(raster);
    im_room_curtain_finish();

    if (target_floor >= 0) {
        uint8_t want_row = (uint8_t)target_floor;
        for (step = 0u; step < 320u; ++step) {
            uint8_t cur_row = im_state.elev_y >= 0xb8u
                ? (uint8_t)((uint8_t)(im_state.elev_y - 0xb8u) >> 3) : 0u;
            if (im_state.corr_row[target_side] == 0x0bu && cur_row == want_row) {
                break;
            }
            if (im_elevator_move_down(raster) == 0u) {
                break;
            }
        }
    }

    im_state.elev_moving = 0u;
    im_state.elev_pitch_a = 0u;
    im_state.elev_pitch_b = 0u;
    im_state.elev_motor_on = 0u;
    im_state.agent_pose = 0x0eu;
    im_state.elev_dir = (target_floor >= 0 && target_side == 0u) ? 0x01u : 0x80u;
    im_state.agent_x_lo[0] = 0xacu;
    im_state.agent_x_lo[1] = 0xacu;
    im_state.agent_x_lo[2] = 0xacu;
    im_state.agent_y[0] = 0x6au;
    im_state.agent_y[1] = 0x5eu;
    im_state.agent_y[2] = 0x73u;
    im_state.agent_x_msb = 0x00u;
    im_agent_sync_sprites();
    im_sprites.enabled = 0xcfu;
    im_minimap_cursor_tick();
}

static void host_cheat_step_elevator(int8_t delta, uint8_t raster)
{
    uint8_t cur_shaft = (uint8_t)((uint8_t)(im_state.elev_x - 0x6bu) >> 4);
    uint8_t next_shaft = (uint8_t)((cur_shaft + 8 + delta) & 7u);
    host_cheat_warp_elevator(next_shaft, -1, 0u, raster);
    printf("[CHEAT] Warped to top of elevator shaft %u/8\n", (unsigned)(next_shaft + 1u));
    fflush(stdout);
}

static uint8_t host_cheat_has_piece(uint8_t piece_id)
{
    uint8_t i;
    for (i = 0u; i < 47u && (im_found_pieces[i] & 0x80u) == 0u; ++i) {
        if ((im_found_pieces[i] & 0x3fu) == piece_id) return 1u;
    }
    return 0u;
}

/* Give all 4 pieces of the first unsolved puzzle that still lacks pieces. */
static void host_cheat_give_puzzle_pieces(void)
{
    static const uint8_t pcols[3] = { 0x05u, 0x07u, 0x03u };
    uint8_t card;
    for (card = 0u; card < IM_CARD_COUNT; ++card) {
        uint8_t p, missing = 0u;
        if (im_state.solved_cards[card] != 0u) continue;
        for (p = 0u; p < 4u; ++p) {
            if (!host_cheat_has_piece((uint8_t)((uint8_t)(card << 2) + p))) missing = 1u;
        }
        if (!missing) continue;
        for (p = 0u; p < 4u; ++p) {
            uint8_t pid = (uint8_t)((uint8_t)(card << 2) + p);
            if (!host_cheat_has_piece(pid)) {
                uint8_t n = 0u;
                while (n < 46u && (im_found_pieces[n] & 0x80u) == 0u) ++n;
                if (n < 46u) {
                    im_found_pieces[n] = pid;
                    im_found_colors[n] = pcols[card % 3u];
                    im_found_pieces[n + 1u] = 0xffu;
                    im_state.pieces_found = (uint8_t)(im_state.pieces_found + 1u);
                }
            }
        }
        if (im_state.pocket_ui != 0u) {
            im_pocket_refresh_tray();
            im_pocket_sync_frame();
            im_pocket_beep(0x6479u);
        }
        printf("[CHEAT] Collected all 4 pieces for puzzle #%u/9\n", (unsigned)(card + 1u));
        fflush(stdout);
        return;
    }
    printf("[CHEAT] All remaining puzzles already have all 4 pieces (or are solved)\n");
    fflush(stdout);
}

/* Align all 4 pieces of the next unsolved puzzle (unflipping H/V) and combine
 * them via the real pocket-computer solver to reveal the next password letter. */
static void host_cheat_solve_one_puzzle(void)
{
    uint8_t card = 0xffu;
    uint8_t c, p;
    /* Prefer an unsolved puzzle that already has pieces collected, else first unsolved. */
    for (c = 0u; c < IM_CARD_COUNT; ++c) {
        if (im_state.solved_cards[c] != 0u) continue;
        if (card == 0xffu) card = c;
        if (host_cheat_has_piece((uint8_t)(c << 2))) {
            card = c;
            break;
        }
    }
    if (card == 0xffu) {
        printf("[CHEAT] All 9 puzzles already solved! Warp to Control Room (K) and press UP at the door.\n");
        fflush(stdout);
        return;
    }

    /* Clear work slots 1 & 2, align each piece (undoing H/V flip flags), and
     * combine sequentially through im_pocket_combine_slots -> im_check_puzzle_solved. */
    im_zero144(im_piece_work + im_mul144(1u));
    im_zero144(im_piece_work + im_mul144(2u));
    im_state.slot_occupied[1] = 0u;
    im_state.slot_occupied[2] = 0u;
    im_state.slot_color[1] = 0x05u;
    im_state.slot_color[2] = 0x05u;
    for (p = 0u; p < 4u; ++p) {
        uint8_t pid = (uint8_t)((uint8_t)(card << 2) + p);
        uint8_t flags = im_pieces[(uint8_t)(pid << 2) + 3u];
        uint8_t *slot2 = im_piece_work + im_mul144(2u);
        im_compose_puzzle_piece(pid, slot2);
        if ((flags & 0x04u) != 0u) im_flip_piece_h(2u);
        if ((flags & 0x08u) != 0u) im_flip_piece_v(2u);
        im_state.slot_occupied[2] = 1u;
        (void)im_pocket_combine_slots(1u, 2u);
    }
    im_zero144(im_piece_work + im_mul144(2u));
    im_state.slot_occupied[2] = 0u;
    if (im_state.pocket_ui != 0u) {
        im_state.selected_slot = 0xffu;
        im_state.pocket_scroll = 0u;
        im_pocket_refresh_tray();
        im_pocket_sync_frame();
        im_pocket_beep(0xc8f3u);
    } else if (im_state.in_room == 0u && im_state.pocket_mode == 0u) {
        im_draw_minimap();
    }
    printf("[CHEAT] Aligned & solved puzzle #%u/9 (total solved: %u/9%s)\n",
           (unsigned)(card + 1u), (unsigned)im_state.puzzles_solved,
           (im_state.puzzles_solved >= IM_CARD_COUNT) ? " - PASSWORD COMPLETE!" : "");
    fflush(stdout);
}

/* Warp to the hallway directly beside the next special room:
 *   0: Elvin Atombender's Control Room (room 0x05, giant blue door 0xFE)
 *   1: Simon-Says Musical Checkerboard Room #1 (room 0x11, terminal 0xFB)
 *   2: Simon-Says Musical Checkerboard Room #2 (room 0x1B, terminal 0xFB) */
static void host_cheat_warp_special_room(uint8_t raster)
{
    static const uint8_t special_ids[3] = { 0x05u, 0x11u, 0x1bu };
    static const char *const special_names[3] = {
        "Elvin's Control Room (0x05)",
        "Simon-Says Music Room #1 (0x11)",
        "Simon-Says Music Room #2 (0x1B)"
    };
    uint8_t pick = (uint8_t)(host_cheat_special_idx % 3u);
    uint8_t rid = special_ids[pick];
    uint8_t row, col;
    host_cheat_special_idx = (uint8_t)((pick + 1u) % 3u);

    for (row = 0u; row < 6u; ++row) {
        for (col = 0u; col < 9u; ++col) {
            if (im_room_grid[im_grid_row_off[row] + col] == rid) {
                /* Rooms 0..15 have both doors; 16..23 open left (from shaft col-1 -> walk RIGHT);
                 * 24..31 open right (from shaft col -> walk LEFT). */
                uint8_t side = (rid >= 24u) ? 1u : 0u;
                uint8_t shaft = (side == 0u) ? (uint8_t)(col - 1u) : col;
                host_cheat_warp_elevator(shaft, (int8_t)row, side, raster);
                printf("[CHEAT] Hallway beside %s -> shaft %u, floor %u (walk %s)\n",
                       special_names[pick], (unsigned)(shaft + 1u), (unsigned)(row + 1u),
                       (side == 0u) ? "RIGHT" : "LEFT");
                fflush(stdout);
                return;
            }
        }
    }
    printf("[CHEAT] Special room 0x%02x not found on grid\n", (unsigned)rid);
    fflush(stdout);
}
#endif

/* Blended 1984 US Epyx title screen + generated multi-screen hallway attract mode.
 * Rows 0..16 keep the verbatim 1984 Epyx PRESENTS / IMPOSSIBLE MISSION header
 * and grid; rows 17..23 raster-split into a live C64 room hallway where Agent
 * 4128 uses a security computer, somersaults over patrolling robots across
 * newly generated hallway screens, and gets zapped by a robot plasma beam,
 * followed by the full 3-box 1984 Epyx credits screen before looping. */
typedef struct {
    uint8_t bg0;
    uint8_t bg1;
    uint8_t bg2;
    uint8_t plat_col;
    uint8_t rob_col_a;
    uint8_t rob_col_b;
} host_attract_pal_t;

static const host_attract_pal_t host_attract_pals[4] = {
    { 0x07u, 0x01u, 0x0eu, 0x0eu, 0x02u, 0x07u }, /* Classic yellow lab, blue deck, red/yellow robot */
    { 0x03u, 0x01u, 0x0eu, 0x0fu, 0x04u, 0x02u }, /* Classic cyan tech corridor, yellow deck, purple robot */
    { 0x05u, 0x01u, 0x0eu, 0x0bu, 0x02u, 0x0au }, /* Classic green vault, cyan deck, red/pink robot */
    { 0x07u, 0x0fu, 0x02u, 0x0cu, 0x06u, 0x0eu }, /* Warm yellow/red lab, purple deck, blue robot */
};

enum {
    HOST_ATTRACT_CREDITS_SCENE = 5u,
    AT_END = 0u,
    AT_RUN_TO = 1u,    /* Run right or left to target X (arg * 2) */
    AT_PAUSE = 2u,     /* Stand upright facing current dir for arg frames */
    AT_FACE = 3u,      /* Turn to dir (0=right, 1=left) & pause briefly */
    AT_SEARCH = 4u,    /* Back-turned pose ($0F) for arg frames; param = CRT col flag */
    AT_JUMP_ROB = 5u,  /* Sprint right & somersault cleanly over Robot param (0 or 1) */
    AT_JUMP_FWD = 6u,  /* Perform one standalone somersault jump right */
    AT_ZAP = 7u,       /* Sprint right to arg*2, then Robot 1 zaps & disintegrates Agent */
    AT_EXIT_RIGHT = 8u /* Sprint off right doorway to generate next hallway */
};

typedef struct {
    uint8_t op;
    uint8_t arg;
    uint8_t param;
} host_attract_cmd_t;

/* Human-paced 5-hallway attract choreography (~72s) before the full 1984 Epyx
 * credits screen (~7s): real pauses after every jump, micro-adjustments,
 * computer use, double-robot vaults, and plasma electrocution. */
static const host_attract_cmd_t host_attract_script_0[] = {
    { AT_RUN_TO,     44u, 0u },  /* Enter doorway, stop to survey lab */
    { AT_PAUSE,      40u, 0u },
    { AT_RUN_TO,     52u, 0u },  /* Step to filing cabinet */
    { AT_PAUSE,      18u, 0u },
    { AT_SEARCH,     56u, 0u },  /* Search filing cabinet */
    { AT_PAUSE,      24u, 0u },
    { AT_RUN_TO,     96u, 0u },  /* Overshoot Security Computer Terminal slightly */
    { AT_PAUSE,      24u, 0u },
    { AT_RUN_TO,     82u, 0u },  /* Turn left & carefully align with terminal */
    { AT_PAUSE,      18u, 0u },
    { AT_SEARCH,    130u, 1u },  /* Use Security Computer Terminal (CRT flickers, no popup) */
    { AT_FACE,        0u, 0u },
    { AT_PAUSE,      30u, 0u },
    { AT_RUN_TO,     98u, 0u },  /* Move forward a few steps */
    { AT_PAUSE,      20u, 0u },
    { AT_JUMP_FWD,    0u, 0u },  /* Practice somersault jump across right half */
    { AT_PAUSE,      36u, 0u },  /* Pause after landing */
    { AT_EXIT_RIGHT,  0u, 0u },  /* Exit right doorway -> generate Hallway 2 */
    { AT_END,         0u, 0u }
};

static const host_attract_cmd_t host_attract_script_1[] = {
    { AT_RUN_TO,     36u, 0u },  /* Enter cyan robot patrol corridor */
    { AT_PAUSE,      44u, 0u },  /* Watch oncoming robot patrol */
    { AT_RUN_TO,     58u, 0u },  /* Edge closer to robot */
    { AT_PAUSE,      24u, 0u },
    { AT_RUN_TO,     44u, 0u },  /* Back up left to line up runway */
    { AT_FACE,        0u, 0u },
    { AT_PAUSE,      32u, 0u },  /* Wait for the right opening */
    { AT_JUMP_ROB,    0u, 0u },  /* Somersault cleanly over Robot 0 */
    { AT_PAUSE,      36u, 0u },  /* Pause after jump! */
    { AT_FACE,        1u, 0u },  /* Glance back at the robot turning after him */
    { AT_PAUSE,      26u, 0u },
    { AT_RUN_TO,    117u, 0u },  /* Move right to desktop CRT */
    { AT_PAUSE,      18u, 0u },
    { AT_RUN_TO,    110u, 0u },  /* Micro-adjust left onto CRT */
    { AT_PAUSE,      14u, 0u },
    { AT_SEARCH,     68u, 0u },  /* Check desktop CRT */
    { AT_FACE,        0u, 0u },
    { AT_PAUSE,      24u, 0u },
    { AT_RUN_TO,    124u, 0u },  /* Move a few steps, pause, then jump again */
    { AT_PAUSE,      20u, 0u },
    { AT_JUMP_FWD,    0u, 0u },
    { AT_PAUSE,      32u, 0u },  /* Pause after second jump */
    { AT_EXIT_RIGHT,  0u, 0u },  /* Exit right doorway -> generate Hallway 3 */
    { AT_END,         0u, 0u }
};

static const host_attract_cmd_t host_attract_script_2[] = {
    { AT_RUN_TO,     32u, 0u },  /* Enter double-robot corridor */
    { AT_PAUSE,      42u, 0u },  /* Survey both patrolling robots */
    { AT_RUN_TO,     48u, 0u },  /* Move forward cautiously */
    { AT_PAUSE,      22u, 0u },
    { AT_RUN_TO,     38u, 0u },  /* Step back to time first robot */
    { AT_FACE,        0u, 0u },
    { AT_PAUSE,      28u, 0u },
    { AT_JUMP_ROB,    0u, 0u },  /* Jump over Robot 0 */
    { AT_PAUSE,      40u, 0u },  /* Pause after landing between robots */
    { AT_RUN_TO,    102u, 0u },  /* Move closer to Robot 1 */
    { AT_PAUSE,      26u, 0u },
    { AT_RUN_TO,     94u, 0u },  /* Micro-adjust back slightly */
    { AT_FACE,        0u, 0u },
    { AT_PAUSE,      28u, 0u },  /* Line up second jump */
    { AT_JUMP_ROB,    0u, 1u },  /* Jump cleanly over Robot 1! */
    { AT_PAUSE,      38u, 0u },  /* Pause after landing */
    { AT_EXIT_RIGHT,  0u, 0u },  /* Exit right doorway -> generate Hallway 4 */
    { AT_END,         0u, 0u }
};

static const host_attract_cmd_t host_attract_script_3[] = {
    { AT_RUN_TO,     40u, 0u },  /* Enter mainframe lounge */
    { AT_PAUSE,      36u, 0u },
    { AT_RUN_TO,     58u, 0u },  /* Approach patrol zone */
    { AT_PAUSE,      32u, 0u },  /* Watch robot turn & patrol */
    { AT_RUN_TO,     46u, 0u },  /* Adjust position back */
    { AT_FACE,        0u, 0u },
    { AT_PAUSE,      26u, 0u },
    { AT_JUMP_ROB,    0u, 0u },  /* Somersault over Robot 0 */
    { AT_PAUSE,      38u, 0u },  /* Pause after jump */
    { AT_RUN_TO,    144u, 0u },  /* Overshoot mainframe cabinet slightly */
    { AT_PAUSE,      18u, 0u },
    { AT_RUN_TO,    137u, 0u },  /* Back up to align with mainframe */
    { AT_PAUSE,      14u, 0u },
    { AT_SEARCH,     78u, 0u },  /* Search mainframe tape cabinet */
    { AT_FACE,        0u, 0u },
    { AT_PAUSE,      26u, 0u },
    { AT_EXIT_RIGHT,  0u, 0u },  /* Exit right doorway -> generate Hallway 5 */
    { AT_END,         0u, 0u }
};

static const host_attract_cmd_t host_attract_script_4[] = {
    { AT_RUN_TO,     32u, 0u },  /* Enter dead-end vault */
    { AT_PAUSE,      44u, 0u },  /* Size up both security robots */
    { AT_RUN_TO,     46u, 0u },  /* Edge forward cautiously */
    { AT_PAUSE,      24u, 0u },
    { AT_RUN_TO,     35u, 0u },  /* Step back slightly for jump spacing */
    { AT_FACE,        0u, 0u },
    { AT_PAUSE,      28u, 0u },
    { AT_JUMP_ROB,    0u, 0u },  /* Somersault cleanly over Robot 0 */
    { AT_PAUSE,      42u, 0u },  /* Pause after landing, facing Robot 1 */
    { AT_RUN_TO,     98u, 0u },  /* Creep a few steps forward */
    { AT_PAUSE,      26u, 0u },  /* Hesitate */
    { AT_RUN_TO,     92u, 0u },  /* Step back slightly */
    { AT_FACE,        0u, 0u },
    { AT_PAUSE,      24u, 0u },  /* Commit to sprint... */
    { AT_ZAP,       105u, 0u },  /* Robot 1 blasts plasma lightning & electrocutes Agent! */
    { AT_END,         0u, 0u }
};

static const host_attract_cmd_t *const host_attract_scripts[5] = {
    host_attract_script_0,
    host_attract_script_1,
    host_attract_script_2,
    host_attract_script_3,
    host_attract_script_4
};

static uint16_t host_title_tick;
static uint8_t host_title_scene;       /* 0..4 = generated hallways, 5 = full Epyx credits */
static uint8_t host_title_loop;        /* Increments each full cycle to rotate palettes/bg props */
static uint16_t host_title_scene_tick;
static uint16_t host_title_ax[3];      /* Sprites 1..3 X (supports authentic somersault tuck deltas) */
static uint8_t host_title_ay[3];       /* Sprites 1..3 Y (supports authentic somersault arc deltas) */
static uint8_t host_title_dir;         /* 0 = facing right, 1 = facing left */
static uint8_t host_title_pose;
static uint8_t host_title_cmd;         /* Current index into host_attract_scripts[scene] */
static uint8_t host_title_phase;       /* Sub-phase within current command */
static uint8_t host_title_wait;        /* Frame countdown for pauses/searches/death beat */
static uint8_t host_title_death_timer; /* Nonzero during attract electrocution dissolve */
static uint8_t host_title_room_bg0;
static uint8_t host_title_room_bg1;
static uint8_t host_title_room_bg2;
static uint16_t host_title_rob_x[2];
static uint16_t host_title_rob_min_x[2];
static uint16_t host_title_rob_max_x[2];
static uint8_t host_title_rob_dir[2];  /* 0 = moving left, 1 = moving right */
static uint8_t host_title_rob_img[2];
static uint8_t host_title_rob_en;      /* Bit 0 = sprite 4, bit 1 = sprite 5 */
static uint8_t host_title_rob_col_a;
static uint8_t host_title_rob_col_b;
static uint8_t host_title_plasma_on;
static uint8_t host_title_term_col;

static void host_build_title_charset(void)
{
    memset(title_charset, 0, sizeof(title_charset));
    im_rle_decode(im_epyx_title_chr_rle, title_charset);
    im_rle_decode(im_epyx_title_scr_rle, title_base_screen);
    im_rle_decode(im_epyx_title_col_rle, title_base_color);
    memset(elvin_charset, 0, sizeof(elvin_charset));
    im_rle_decode(im_elvin_win_chr_rle, elvin_charset);
}

static void host_title_footer_puts(uint8_t col, const char *s, uint8_t color)
{
    uint16_t off = 24u * 40u + col;
    while (*s != '\0' && col < 40u) {
        uint8_t ch = (uint8_t)*s++;
        uint8_t tile = IM_BLANK_TILE;
        if (ch >= 'A' && ch <= 'Z') tile = (uint8_t)(0x71u + (ch - 'A'));
        else if (ch >= '0' && ch <= '9') tile = (uint8_t)(0x8bu + (ch - '0'));
        else if (ch == '.') tile = 0xfeu;
        im_screen[off] = tile;
        im_color[off] = color;
        ++off;
        ++col;
    }
}

static void host_title_stamp_prop(uint8_t fcol, uint8_t fid)
{
    uint8_t w = (uint8_t)(im_furn_w[fid] + 1u);
    uint8_t h = (uint8_t)((im_furn_cnt[fid] + 1u) / w);
    uint8_t frow = (uint8_t)(23u - h);
    (void)im_stamp_furniture(im_screen, frow, fcol, fid, 0u, 1u);
}

static void host_title_set_agent_standing(uint16_t x)
{
    host_title_ax[0] = x;
    host_title_ax[1] = x;
    host_title_ax[2] = x;
    host_title_ay[1] = 0xc2u; /* Feet rest right on row 23 deck (0x32 + 23*8 - 40 = 0xC2) */
    host_title_ay[0] = (uint8_t)(0xc2u + 0x0cu);
    host_title_ay[2] = (uint8_t)(0xc2u + 0x15u);
}

static void host_title_sync_sprites(void)
{
    uint8_t img;
    uint8_t i;

    if (host_title_scene >= HOST_ATTRACT_CREDITS_SCENE) {
        im_sprites.enabled = 0u;
        return;
    }

    im_sprites.enabled = 0u;
    im_sprites.multicolor = 0xf0u;
    im_sprites.expand_x = 0x00u;
    im_sprites.expand_y = 0x00u;
    im_sprites.x_msb = 0x00u;
    /* ROM agent sprites face left unflipped; flip_x mirrors when facing right (dir == 0). */
    im_sprites.flip_x = (host_title_dir == 0u) ? 0x0eu : 0x00u;
    im_state.spr_shared_col = 0x01u; /* White/silver robot chassis */
    im_state.spr_mc2_color = 0x00u;  /* Black robot visor & hover base */

    /* Agent 4128 (sprites 1..3), hidden once electrocution dissolution completes */
    if (!(host_title_scene == 4u && host_title_phase == 3u)) {
        img = im_pose_spr_img[host_title_pose];
        im_sprites.enabled |= 0x0eu;
        if (host_title_death_timer > 6u) {
            uint8_t flash = ((host_title_tick & 2u) != 0u) ? 0x01u :
                            ((host_title_tick & 4u) != 0u) ? 0x03u : 0x00u;
            im_sprites.color[1] = 0x01u;
            im_sprites.color[2] = flash;
            im_sprites.color[3] = flash;
        } else {
            im_sprites.color[1] = 0x01u; /* Authentic white jacket highlight */
            im_sprites.color[2] = 0x00u; /* Crisp black silhouette on bright room wall */
            im_sprites.color[3] = 0x00u;
        }
        if (host_title_pose >= 0x14u && host_title_pose < 0x1au) {
            im_sprites.enabled &= 0xfbu;
        } else {
            im_sprites.image[2] = img;
            ++img;
        }
        im_sprites.image[3] = img;
        ++img;
        if (host_title_pose >= 0x07u && host_title_pose < 0x0eu) {
            ++img;
        }
        im_sprites.image[1] = img;
        for (i = 0u; i < 3u; ++i) {
            uint8_t s = (uint8_t)(1u + i);
            im_sprites.x_lo[s] = (uint8_t)host_title_ax[i];
            if ((host_title_ax[i] & 0x0100u) != 0u) im_sprites.x_msb |= im_bit_mask[s];
            im_sprites.y[s] = host_title_ay[i];
        }
    }

    /* Security robots (sprites 4 & 5) resting on row 23 deck (y = 0xEA - 21 = 0xD5) */
    for (i = 0u; i < 2u; ++i) {
        if ((host_title_rob_en & (uint8_t)(1u << i)) != 0u) {
            uint8_t s = (uint8_t)(4u + i);
            uint16_t rx = host_title_rob_x[i];
            im_sprites.enabled |= im_bit_mask[s];
            im_sprites.x_lo[s] = (uint8_t)rx;
            if ((rx & 0x0100u) != 0u) im_sprites.x_msb |= im_bit_mask[s];
            im_sprites.y[s] = 0xd5u;
            im_sprites.image[s] = host_title_rob_img[i];
            im_sprites.color[s] = ((host_title_tick & 8u) != 0u)
                ? host_title_rob_col_a : host_title_rob_col_b;
        }
    }

    /* Crackling 48px horizontal plasma lightning beam (sprite 0) fired left from Robot 2 */
    if (host_title_plasma_on != 0u) {
        uint16_t bx = (uint16_t)(host_title_rob_x[1] - 44u);
        im_sprites.enabled |= 0x01u;
        im_sprites.expand_x |= 0x01u;
        im_sprites.multicolor &= 0xfeu;
        im_sprites.x_lo[0] = (uint8_t)bx;
        if ((bx & 0x0100u) != 0u) im_sprites.x_msb |= 0x01u;
        im_sprites.y[0] = 0xd5u;
        im_sprites.image[0] = (uint8_t)(0x14u + ((host_title_tick >> 1) & 3u));
        im_sprites.color[0] = ((host_title_tick & 4u) != 0u) ? 0x01u : 0x06u;
    }
}

static void host_title_generate_scene(uint8_t scene)
{
    uint8_t r, c;
    const host_attract_pal_t *pal = &host_attract_pals[(scene + host_title_loop) & 3u];

    host_title_scene = scene;
    host_title_scene_tick = 0u;
    host_title_cmd = 0u;
    host_title_phase = 0u;
    host_title_wait = 0u;
    host_title_death_timer = 0u;
    host_death_stage_timer = 0u;
    host_title_rob_en = 0u;
    host_title_plasma_on = 0u;
    host_title_rob_dir[0] = 0u;
    host_title_rob_dir[1] = 0u;

    /* Always start from the verbatim 1984 US Epyx title screen. */
    memcpy(im_screen, title_base_screen, sizeof(im_screen));
    memcpy(im_color, title_base_color, sizeof(im_color));
    im_state.in_room = 1u;
    im_state.charset_sel = 0u;
    im_state.bg_color = 0x06u;
    im_state.bg1_color = 0x0cu;
    im_state.bg2_color = 0x0fu;

    if (scene >= HOST_ATTRACT_CREDITS_SCENE) {
        /* Full authentic 3-box 1984 US Epyx credits screen. */
        im_sprites.enabled = 0u;
        return;
    }

    host_title_room_bg0 = pal->bg0;
    host_title_room_bg1 = pal->bg1;
    host_title_room_bg2 = pal->bg2;
    host_title_rob_col_a = pal->rob_col_a;
    host_title_rob_col_b = pal->rob_col_b;

    /* Clear live room hallway (rows 17..22) and draw authentic floor deck (row 23). */
    for (r = 17u; r < 23u; ++r) {
        uint16_t o = (uint16_t)r * 40u;
        memset(im_screen + o, IM_BLANK_TILE, 40u);
        memset(im_color + o, pal->plat_col, 40u);
        if (r == 17u) {
            im_screen[o] = 0x47u;
            im_screen[o + 39u] = 0x48u;
        } else if (scene == 4u) {
            im_screen[o + 39u] = 0x48u; /* Dead-end right wall in finale */
        }
    }
    for (c = 0u; c < 40u; ++c) {
        im_screen[23u * 40u + c] = ((c & 1u) == 0u) ? 0x45u : 0x46u;
        im_color[23u * 40u + c] = pal->plat_col;
    }
    im_screen[23u * 40u + 0u] = 0x47u;
    im_screen[23u * 40u + 39u] = 0x48u;

    /* Footer credits & prompt bar (row 24, dark blue matching Epyx boxes). */
    memset(im_screen + 24u * 40u, IM_BLANK_TILE, 40u);
    memset(im_color + 24u * 40u, 0x03u, 40u);
    host_title_footer_puts(1u, "DENNIS CASWELL  1984 EPYX", 0x03u);
    host_title_footer_puts(29u, "PRESS FIRE", 0x07u);

    /* Stamp authentic C64 room furniture & initialize each generated hallway. */
    host_title_set_agent_standing(0x18u);
    host_title_dir = 0u;
    host_title_pose = 0x0du;
    host_title_term_col = 18u;
    if (scene == 0u) {
        /* Hallway 1: Security Terminal Lab */
        host_title_stamp_prop(4u, ((host_title_loop & 1u) == 0u) ? 0u : 20u);
        host_title_stamp_prop(10u, 5u);  /* Filing cabinet */
        host_title_stamp_prop(18u, 1u);  /* Security Computer Terminal */
        host_title_stamp_prop(26u, ((host_title_loop & 1u) == 0u) ? 8u : 17u);
        host_title_stamp_prop(35u, 16u);
    } else if (scene == 1u) {
        /* Hallway 2: Robot Patrol Corridor */
        host_title_stamp_prop(3u, ((host_title_loop & 1u) == 0u) ? 20u : 0u);
        host_title_stamp_prop(9u, 7u);   /* CANDY vending machine */
        host_title_stamp_prop(22u, 2u);  /* Desktop CRT computer */
        host_title_stamp_prop(29u, 17u); /* Blue sofa */
        host_title_stamp_prop(36u, 9u);
        host_title_rob_en = 0x01u;
        host_title_rob_x[0] = 224u;
        host_title_rob_min_x[0] = 152u;
        host_title_rob_max_x[0] = 244u;
        host_title_rob_img[0] = 0xc6u;
    } else if (scene == 2u) {
        /* Hallway 3: Double-Robot Vault Corridor */
        host_title_stamp_prop(3u, 6u);   /* Lab station */
        host_title_stamp_prop(10u, 10u); /* Brick fireplace */
        host_title_stamp_prop(22u, 7u);  /* CANDY machine */
        host_title_stamp_prop(30u, 20u); /* Bookshelf */
        host_title_stamp_prop(35u, 16u); /* Reading lamp */
        host_title_rob_en = 0x03u;
        host_title_rob_x[0] = 154u;
        host_title_rob_min_x[0] = 132u;
        host_title_rob_max_x[0] = 172u;
        host_title_rob_img[0] = 0xc6u;
        host_title_rob_x[1] = 256u;
        host_title_rob_min_x[1] = 238u;
        host_title_rob_max_x[1] = 276u;
        host_title_rob_img[1] = 0xc6u;
    } else if (scene == 3u) {
        /* Hallway 4: Mainframe Lounge */
        host_title_stamp_prop(3u, 11u);  /* Armchair & lamp */
        host_title_stamp_prop(9u, 17u);  /* Blue sofa */
        host_title_stamp_prop(19u, 5u);  /* Filing cabinet */
        host_title_stamp_prop(26u, 8u);  /* Executive desk */
        host_title_stamp_prop(34u, 0u);  /* Mainframe tape cabinet */
        host_title_rob_en = 0x01u;
        host_title_rob_x[0] = 228u;
        host_title_rob_min_x[0] = 160u;
        host_title_rob_max_x[0] = 244u;
        host_title_rob_img[0] = 0xc6u;
    } else {
        /* Hallway 5: Dead-End Robot Ambush & Electrocution Finale */
        host_title_stamp_prop(3u, 11u);
        host_title_stamp_prop(10u, ((host_title_loop & 1u) == 0u) ? 10u : 8u);
        host_title_stamp_prop(21u, 6u);
        host_title_stamp_prop(28u, 22u);
        host_title_stamp_prop(35u, 23u);
        host_title_rob_en = 0x03u;
        host_title_rob_x[0] = 156u;
        host_title_rob_min_x[0] = 132u;
        host_title_rob_max_x[0] = 176u;
        host_title_rob_img[0] = 0xc6u;
        host_title_rob_x[1] = 264u;
        host_title_rob_min_x[1] = 264u;
        host_title_rob_max_x[1] = 264u;
        host_title_rob_img[1] = 0xc6u;
    }

    host_title_sync_sprites();
}

static void host_title_open(void)
{
    host_title_active = 1u;
    host_title_tick = 0u;
    host_title_loop = 0u;
    /* Boot onto the verbatim 3-box 1984 US Epyx title screen; after ~10s of
     * idle time, reveal the hidden multi-screen hallway attract demo. */
    host_title_generate_scene(HOST_ATTRACT_CREDITS_SCENE);
}

static void host_title_advance_jump(void)
{
    uint8_t idx = (uint8_t)(host_title_pose - 0x10u);
    int16_t dx12 = (int16_t)(int8_t)im_jump_dx12[idx];
    int16_t dx3 = (int16_t)(int8_t)im_jump_dx3[idx];
    host_title_ay[0] = (uint8_t)(host_title_ay[0] + im_jump_dy1[idx]);
    host_title_ay[1] = (uint8_t)(host_title_ay[1] + im_jump_dy2[idx]);
    host_title_ay[2] = (uint8_t)(host_title_ay[2] + im_jump_dy3[idx]);
    host_title_ax[0] = (uint16_t)((int16_t)host_title_ax[0] + dx12);
    host_title_ax[1] = (uint16_t)((int16_t)host_title_ax[1] + dx12);
    host_title_ax[2] = (uint16_t)((int16_t)host_title_ax[2] + dx3);
    host_title_pose = (uint8_t)(host_title_pose - 1u);
    if (host_title_pose < 0x10u) {
        host_title_pose = 0x0du;
        host_title_set_agent_standing(host_title_ax[0]);
    }
}

static void host_title_step_robots(uint8_t jump_active, uint8_t jump_rob_idx)
{
    uint8_t ri;
    if ((host_title_tick & 1u) != 0u) return;

    for (ri = 0u; ri < 2u; ++ri) {
        if ((host_title_rob_en & (uint8_t)(1u << ri)) == 0u) continue;
        if (host_title_rob_min_x[ri] == host_title_rob_max_x[ri]) continue; /* Stationary sentinel */

        if (jump_active != 0u && ri == jump_rob_idx) {
            /* While Agent charges in to vault this robot, glide gently left (or look after him). */
            if (host_title_ax[0] < host_title_rob_x[ri] + 20u) {
                if (host_title_rob_img[ri] < 0xc6u) {
                    if ((host_title_tick & 3u) == 0u) ++host_title_rob_img[ri];
                } else if (host_title_rob_x[ri] > 88u) {
                    host_title_rob_x[ri] -= 1u;
                }
            } else if ((host_title_tick & 7u) == 0u && host_title_rob_img[ri] > 0xc0u) {
                --host_title_rob_img[ri];
            }
            continue;
        }

        /* Normal guard patrol within [min_x, max_x] with smooth 3D turns ($C6 <-> $C0). */
        if (host_title_ax[0] > host_title_rob_x[ri] + 30u) {
            if ((host_title_tick & 7u) == 0u && host_title_rob_img[ri] > 0xc0u) {
                --host_title_rob_img[ri];
            }
        } else if (host_title_rob_dir[ri] == 0u) {
            if (host_title_rob_img[ri] < 0xc6u) {
                if ((host_title_tick & 7u) == 0u) ++host_title_rob_img[ri];
            } else if (host_title_rob_x[ri] > host_title_rob_min_x[ri]) {
                host_title_rob_x[ri] -= 1u;
            } else {
                host_title_rob_dir[ri] = 1u;
            }
        } else {
            if (host_title_rob_img[ri] > 0xc0u) {
                if ((host_title_tick & 7u) == 0u) --host_title_rob_img[ri];
            } else if (host_title_rob_x[ri] < host_title_rob_max_x[ri]) {
                host_title_rob_x[ri] += 1u;
            } else {
                host_title_rob_dir[ri] = 0u;
            }
        }
    }
}

static void host_title_next_cmd(void)
{
    ++host_title_cmd;
    host_title_phase = 0u;
    host_title_wait = 0u;
}

static void host_title_step(void)
{
    uint8_t c;
    uint8_t anim_step;
    const host_attract_cmd_t *cmd;

    ++host_title_tick;
    ++host_title_scene_tick;
    /* Exact in-game agent cadence: im_state.speed_val == 3 (every 3 frames = 20 Hz). */
    anim_step = (uint8_t)((host_title_tick % 3u) == 0u);

    if (host_title_scene >= HOST_ATTRACT_CREDITS_SCENE) {
        /* Long 10-second display of the authentic 3-box 1984 US Epyx title screen
         * before transitioning into the multi-screen hallway attract demo. */
        if (host_title_scene_tick >= 600u) {
            host_title_generate_scene(0u);
        }
        return;
    }

    /* Pulse "PRESS FIRE" on row 24 */
    {
        uint8_t blink = ((host_title_tick & 0x10u) == 0u) ? 0x07u : 0x01u;
        for (c = 29u; c < 39u; ++c) {
            im_color[24u * 40u + c] = blink;
        }
    }

    cmd = &host_attract_scripts[host_title_scene][host_title_cmd];
    host_title_step_robots((uint8_t)(cmd->op == AT_JUMP_ROB), cmd->param);

    switch (cmd->op) {
    case AT_RUN_TO: {
        uint16_t target = (uint16_t)cmd->arg * 2u;
        if (host_title_ax[0] == target) {
            host_title_pose = 0x0eu;
            host_title_next_cmd();
        } else if (anim_step != 0u) {
            uint8_t want_dir = (target < host_title_ax[0]) ? 1u : 0u;
            if (host_title_dir != want_dir) {
                host_title_dir = want_dir;
                host_title_pose = 0x0du;
            } else {
                host_title_pose = (host_title_pose == 0u || host_title_pose >= 0x0eu)
                    ? 0x0du : (uint8_t)(host_title_pose - 1u);
            }
            if (want_dir == 0u) {
                uint16_t nx = (uint16_t)(host_title_ax[0] + 5u);
                if (nx >= target) {
                    host_title_set_agent_standing(target);
                    host_title_pose = 0x0eu;
                    host_title_next_cmd();
                } else {
                    host_title_set_agent_standing(nx);
                }
            } else {
                if (host_title_ax[0] <= target + 5u) {
                    host_title_set_agent_standing(target);
                    host_title_pose = 0x0eu;
                    host_title_next_cmd();
                } else {
                    host_title_set_agent_standing((uint16_t)(host_title_ax[0] - 5u));
                }
            }
        }
        break;
    }
    case AT_PAUSE:
        host_title_pose = 0x0eu;
        if (host_title_phase == 0u) {
            host_title_phase = 1u;
            host_title_wait = cmd->arg;
        } else if (host_title_wait > 0u) {
            --host_title_wait;
        } else {
            host_title_next_cmd();
        }
        break;
    case AT_FACE:
        host_title_dir = cmd->arg;
        host_title_pose = 0x0eu;
        if (host_title_phase == 0u) {
            host_title_phase = 1u;
            host_title_wait = 12u;
        } else if (host_title_wait > 0u) {
            --host_title_wait;
        } else {
            host_title_next_cmd();
        }
        break;
    case AT_SEARCH:
        host_title_pose = 0x0fu; /* Authentic back-turned computer/search pose */
        if (cmd->param != 0u) {
            /* Subtly flicker Security Computer Terminal CRT (no screen popup). */
            uint8_t crt_col = ((host_title_tick & 8u) != 0u) ? 0x0du :
                              ((host_title_tick & 4u) != 0u) ? 0x0bu : 0x09u;
            im_color[20u * 40u + host_title_term_col] = crt_col;
            im_color[20u * 40u + host_title_term_col + 1u] = crt_col;
        }
        if (host_title_phase == 0u) {
            host_title_phase = 1u;
            host_title_wait = cmd->arg;
        } else if (host_title_wait > 0u) {
            --host_title_wait;
        } else {
            host_title_pose = 0x0eu;
            host_title_next_cmd();
        }
        break;
    case AT_JUMP_ROB: {
        uint8_t ri = (cmd->param < 2u) ? cmd->param : 0u;
        host_title_dir = 0u;
        if (anim_step != 0u) {
            if (host_title_pose >= 0x10u) {
                host_title_advance_jump();
                if (host_title_pose < 0x10u) {
                    host_title_pose = 0x0eu;
                    host_title_next_cmd();
                }
            } else {
                host_title_pose = (host_title_pose == 0u || host_title_pose >= 0x0eu)
                    ? 0x0du : (uint8_t)(host_title_pose - 1u);
                host_title_set_agent_standing((uint16_t)(host_title_ax[0] + 5u));
                if (host_title_rob_x[ri] > host_title_ax[0] &&
                    (host_title_rob_x[ri] - host_title_ax[0]) <= 54u) {
                    host_title_pose = 0x1bu; /* Launch authentic 1984 somersault over robot! */
                    host_title_phase = 1u;
                } else if (host_title_ax[0] >= 310u) {
                    host_title_pose = 0x0eu;
                    host_title_next_cmd();
                }
            }
        }
        break;
    }
    case AT_JUMP_FWD:
        host_title_dir = 0u;
        if (anim_step != 0u) {
            if (host_title_phase == 0u) {
                host_title_pose = 0x1bu;
                host_title_phase = 1u;
            } else if (host_title_pose >= 0x10u) {
                host_title_advance_jump();
                if (host_title_pose < 0x10u) {
                    host_title_pose = 0x0eu;
                    host_title_next_cmd();
                }
            }
        }
        break;
    case AT_ZAP: {
        uint16_t zap_x = (uint16_t)cmd->arg * 2u;
        if (host_title_phase == 0u) {
            host_title_dir = 0u;
            if (anim_step != 0u) {
                host_title_pose = (host_title_pose == 0u || host_title_pose >= 0x0eu)
                    ? 0x0du : (uint8_t)(host_title_pose - 1u);
                host_title_set_agent_standing((uint16_t)(host_title_ax[0] + 5u));
                if (host_title_ax[0] >= zap_x) {
                    host_title_set_agent_standing(zap_x);
                    host_title_phase = 2u;
                    host_title_plasma_on = 1u;
                    host_title_death_timer = 78u;
                }
            }
        } else if (host_title_phase == 2u) {
            if (host_title_death_timer > 6u) {
                --host_title_death_timer;
                host_title_plasma_on = (host_title_death_timer > 24u) ? 1u : 0u;
            } else {
                host_title_death_timer = 0u;
                host_title_plasma_on = 0u;
                host_title_phase = 3u;
                host_title_wait = 110u;
            }
        } else {
            if ((host_title_tick & 3u) == 0u && host_title_rob_x[1] < 292u) {
                if (host_title_rob_img[1] > 0xc0u) --host_title_rob_img[1];
                else host_title_rob_x[1] += 1u;
            }
            if (host_title_wait > 0u) {
                --host_title_wait;
            } else {
                ++host_title_loop;
                host_title_generate_scene(HOST_ATTRACT_CREDITS_SCENE);
                return;
            }
        }
        break;
    }
    case AT_EXIT_RIGHT:
        host_title_dir = 0u;
        if (anim_step != 0u) {
            host_title_pose = (host_title_pose == 0u || host_title_pose >= 0x0eu)
                ? 0x0du : (uint8_t)(host_title_pose - 1u);
            host_title_set_agent_standing((uint16_t)(host_title_ax[0] + 5u));
            if (host_title_ax[0] >= 332u) {
                host_title_generate_scene((uint8_t)(host_title_scene + 1u));
                return;
            }
        }
        break;
    default:
        host_title_generate_scene((uint8_t)(host_title_scene + 1u));
        return;
    }

    host_title_sync_sprites();
}

static int load_game_assets(const char *path)
{
    FILE *f = fopen(path, "rb");
    uint8_t *buf;
    long sz;
    size_t base_off;
    if (!f) {
        return 0;
    }
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0x4000L) {
        fclose(f);
        return 0;
    }
    buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) {
        fclose(f);
        return 0;
    }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        free(buf);
        fclose(f);
        return 0;
    }
    fclose(f);

    /* Accept raw 64 KiB RAM dump, 62,464-byte $0800..$FBFF image, or $0800 PRG. */
    if (sz == 65536L) {
        memcpy(vic_bank1, buf + 0x4000u, sizeof(vic_bank1));
        memcpy(minimap_border_tiles, buf + 0xb563u, sizeof(minimap_border_tiles));
        memcpy(ess_tables, buf + 0xe000u, sizeof(ess_tables));
    } else if (sz == 62466L && buf[0] == 0x00u && buf[1] == 0x08u) {
        base_off = 2u;
        memcpy(vic_bank1, buf + base_off + (0x4000u - 0x0800u), sizeof(vic_bank1));
        memcpy(minimap_border_tiles, buf + base_off + (0xb563u - 0x0800u), sizeof(minimap_border_tiles));
        memcpy(ess_tables, buf + base_off + (0xe000u - 0x0800u), sizeof(ess_tables));
    } else if (sz >= 62464L) {
        memcpy(vic_bank1, buf + (0x4000u - 0x0800u), sizeof(vic_bank1));
        memcpy(minimap_border_tiles, buf + (0xb563u - 0x0800u), sizeof(minimap_border_tiles));
        memcpy(ess_tables, buf + (0xe000u - 0x0800u), sizeof(ess_tables));
    } else {
        free(buf);
        return 0;
    }
    c64_chargen_patch_im_bank1(vic_bank1);
    memcpy(host_sprites, vic_bank1, sizeof(host_sprites));
    memcpy(room_charset, &vic_bank1[0x1000u], sizeof(room_charset));
    memcpy(pocket_charset, &vic_bank1[0x1800u], sizeof(pocket_charset));
    host_build_title_charset();
    free(buf);
    return 1;
}

/* Test whether logical sprite s has a non-transparent pixel at VIC coord (vx, vy). */
static uint8_t im_host_spr_pixel(uint8_t s, int vx, int vy)
{
    uint8_t bit = im_bit_mask[s];
    int lx = vx - (int)im_spr_get_x(s);
    int ly = vy - (int)im_sprites.y[s];
    const uint8_t *spr;
    uint8_t byte_val;

    if ((im_sprites.expand_x & bit) != 0u) lx >>= 1;
    if ((im_sprites.expand_y & bit) != 0u) ly >>= 1;
    if (lx < 0 || lx >= 24 || ly < 0 || ly >= 21) return 0u;
    if ((im_sprites.flip_x & bit) != 0u && s >= 1u && s <= 3u) {
        lx = 23 - lx;
    }
    spr = &vic_bank1[(uint16_t)im_sprites.image[s] * 64u + (uint16_t)ly * 3u];
    byte_val = spr[lx >> 3];
    if ((im_sprites.multicolor & bit) != 0u) {
        uint8_t shift = (uint8_t)(6u - (uint8_t)(lx & 6));
        return (uint8_t)(((byte_val >> shift) & 0x03u) != 0u);
    }
    return (uint8_t)((byte_val & (0x80u >> (lx & 7))) != 0u);
}

/* Compute pixel-exact VIC-II $D01E sprite-to-sprite overlap mask for host play.
 * Pixel-level checks are essential because robots ($C0..$C6, pixels in x=4..17)
 * fire plasma ($16/$17 at robot_x+18 / robot_x-44) whose 24x21 bounding boxes
 * overlap by 6 transparent margin pixels while actual pixels never touch. */
static uint8_t im_host_sprite_overlap(void)
{
    uint8_t mask = 0u;
    uint8_t a, b;
    for (a = 0u; a < IM_SPRITE_COUNT; ++a) {
        int ax, ay, aw, ah;
        if ((im_sprites.enabled & im_bit_mask[a]) == 0u || im_sprites.y[a] == 0u) continue;
        ax = (int)im_spr_get_x(a);
        ay = (int)im_sprites.y[a];
        aw = (im_sprites.expand_x & im_bit_mask[a]) ? 48 : 24;
        ah = (im_sprites.expand_y & im_bit_mask[a]) ? 42 : 21;
        for (b = (uint8_t)(a + 1u); b < IM_SPRITE_COUNT; ++b) {
            int bx, by, bw, bh, x0, y0, x1, y1, x, y;
            int hit = 0;
            if ((im_sprites.enabled & im_bit_mask[b]) == 0u || im_sprites.y[b] == 0u) continue;
            bx = (int)im_spr_get_x(b);
            by = (int)im_sprites.y[b];
            bw = (im_sprites.expand_x & im_bit_mask[b]) ? 48 : 24;
            bh = (im_sprites.expand_y & im_bit_mask[b]) ? 42 : 21;
            x0 = ax > bx ? ax : bx;
            y0 = ay > by ? ay : by;
            x1 = (ax + aw) < (bx + bw) ? (ax + aw) : (bx + bw);
            y1 = (ay + ah) < (by + bh) ? (ay + ah) : (by + bh);
            if (x0 >= x1 || y0 >= y1) continue;
            for (y = y0; y < y1 && !hit; ++y) {
                for (x = x0; x < x1; ++x) {
                    if (im_host_spr_pixel(a, x, y) && im_host_spr_pixel(b, x, y)) {
                        hit = 1;
                        break;
                    }
                }
            }
            if (hit) {
                mask |= (uint8_t)(im_bit_mask[a] | im_bit_mask[b]);
            }
        }
    }
    return mask;
}

/* Translate platform-neutral logical game state into the shared C64 VIC-II view. */
static void im_host_sync_vic(c64_vic_view_t *view)
{
    uint8_t i;
    memset(host_vic_regs, 0, sizeof(host_vic_regs));
    memset(host_splits, 0, sizeof(host_splits));

    host_vic_regs[0x16] = 0x18u; /* 40-col multicolor text mode */
    host_vic_regs[0x21] = im_state.bg_color & 0x0fu;
    host_vic_regs[0x22] = im_state.bg1_color & 0x0fu;
    host_vic_regs[0x23] = im_state.bg2_color & 0x0fu;
    host_vic_regs[0x25] = im_state.spr_shared_col & 0x0fu;
    host_vic_regs[0x26] = im_state.spr_mc2_color & 0x0fu;

    host_vic_regs[0x10] = im_sprites.x_msb;
    host_vic_regs[0x15] = im_sprites.enabled;
    host_vic_regs[0x17] = im_sprites.expand_y;
    host_vic_regs[0x1c] = im_sprites.multicolor;
    host_vic_regs[0x1d] = im_sprites.expand_x;
    {
        uint8_t dtimer = (host_title_active != 0u) ? host_title_death_timer : im_state.death_timer;
        uint8_t electro = (uint8_t)(dtimer > 6u && (host_title_active != 0u || im_state.timeout != IM_DEATH_FALL));
        if (electro != 0u && host_death_stage_timer == 0u) {
            /* $9720: snapshot agent sprites 1..3 (already H-flipped if facing right)
             * into scratch slots $F9..$FB for pixel-by-pixel disintegration ($961D). */
            for (i = 1u; i <= 3u; ++i) {
                uint8_t dst_slot = (uint8_t)(0xf8u + i);
                const uint8_t *src = &vic_bank1[(uint16_t)im_sprites.image[i] * 64u];
                uint8_t *dst = &host_sprites[(uint16_t)dst_slot * 64u];
                if ((im_sprites.flip_x & im_bit_mask[i]) != 0u) {
                    uint8_t row;
                    for (row = 0u; row < 21u; ++row) {
                        dst[row * 3u + 0u] = im_bitrev[src[row * 3u + 2u]];
                        dst[row * 3u + 1u] = im_bitrev[src[row * 3u + 1u]];
                        dst[row * 3u + 2u] = im_bitrev[src[row * 3u + 0u]];
                    }
                    dst[63] = 0u;
                } else {
                    memcpy(dst, src, 64u);
                }
            }
            host_death_stage_timer = dtimer;
        } else if (electro != 0u && dtimer != host_death_stage_timer) {
            /* $961D..$964A: during final 33 steps (dtimer <= 72, even ticks),
             * clear 49 random bits per sprite in $F9..$FB so agent dissolves into static. */
            if (dtimer <= 72u && (dtimer & 1u) == 0u) {
                uint8_t k;
                for (k = 0u; k < 49u; ++k) {
                    for (i = 1u; i <= 3u; ++i) {
                        uint8_t *dst = &host_sprites[(uint16_t)(0xf8u + i) * 64u];
                        uint8_t bidx, mask;
                        host_erode_rng = host_erode_rng * 1664525u + 1013904223u;
                        mask = (uint8_t)~(1u << ((host_erode_rng >> 24) & 7u));
                        bidx = (uint8_t)((host_erode_rng >> 16) & 63u);
                        dst[bidx] &= mask;
                    }
                }
            }
            host_death_stage_timer = dtimer;
        } else if (electro == 0u) {
            host_death_stage_timer = 0u;
        }
        for (i = 0u; i < IM_SPRITE_COUNT; ++i) {
            uint8_t img = im_sprites.image[i];
            host_vic_regs[i * 2u] = im_sprites.x_lo[i];
            host_vic_regs[i * 2u + 1u] = im_sprites.y[i];
            host_vic_regs[0x27 + i] = im_sprites.color[i] & 0x0fu;
            if (electro != 0u && i >= 1u && i <= 3u) {
                img = (uint8_t)(0xf8u + i);
            } else if ((im_sprites.flip_x & im_bit_mask[i]) != 0u && i >= 1u && i <= 3u) {
                /* Mirror horizontal sprite flips (sprites 1..3 facing right, $87A8) into
                 * unused scratch slots $F9..$FB (< sprite_count 255) without modifying vic_bank1. */
                uint8_t dst_slot = (uint8_t)(0xf8u + i);
                const uint8_t *src = &vic_bank1[(uint16_t)img * 64u];
                uint8_t *dst = &host_sprites[(uint16_t)dst_slot * 64u];
                uint8_t row;
                for (row = 0u; row < 21u; ++row) {
                    dst[row * 3u + 0u] = im_bitrev[src[row * 3u + 2u]];
                    dst[row * 3u + 1u] = im_bitrev[src[row * 3u + 1u]];
                    dst[row * 3u + 2u] = im_bitrev[src[row * 3u + 0u]];
                }
                img = dst_slot;
            }
            host_spr_ptrs[i] = img;
        }
    }

    /* Authentic 1984 Elvin Atombender control-room victory graphic ($AADF..$AB0F),
     * followed by the 5-panel chrome-blue riveted score screen ($B78A..$B9FA). */
    if (host_title_active == 0u && im_state.game_over == 2u) {
        if (host_elvin_active == 0u) {
            im_rle_decode(im_elvin_win_scr_rle, im_screen);
            im_rle_decode(im_elvin_win_col_rle, im_color);
            host_elvin_active = 1u;
        }
        host_score_decorated = 0u;
        host_vic_regs[0x15] = 0x00u;
        host_vic_regs[0x21] = 0x0bu; /* Dark grey control-room wall ($D021) */
        host_vic_regs[0x22] = 0x0fu; /* Light grey console & glasses ($D022) */
        host_vic_regs[0x23] = 0x0au; /* Light red / pink skin tone ($D023) */
    } else if (host_title_active == 0u && im_state.game_over == 3u) {
        host_elvin_active = 0u;
        if (host_score_decorated == 0u) {
            host_score_decorate();
            host_score_decorated = 1u;
        }
        host_vic_regs[0x21] = 0x00u;
        host_vic_regs[0x22] = 0x03u;
        host_vic_regs[0x23] = 0x0eu;
    } else {
        host_elvin_active = 0u;
        host_score_decorated = 0u;
    }

    /* Blended 1984 Epyx title + live hallway raster splits (rows 17..23 room, row 24 footer). */
    if (host_title_active != 0u && host_title_scene < HOST_ATTRACT_CREDITS_SCENE) {
        for (i = 17u; i < 24u; ++i) {
            host_splits[i].enabled = 1u;
            host_splits[i].bg_color = host_title_room_bg0;
            host_splits[i].mc_mode = 1u;
            host_splits[i].has_mc_colors = 1u;
            host_splits[i].mc1 = host_title_room_bg1;
            host_splits[i].mc2 = host_title_room_bg2;
            host_splits[i].charset = &vic_bank1[0x1000u];
        }
        host_splits[24].enabled = 1u;
        host_splits[24].bg_color = 0x06u;
        host_splits[24].mc_mode = 0u;
        host_splits[24].has_mc_colors = 0u;
        host_splits[24].charset = &vic_bank1[0x0800u];
    } else if (im_state.in_room == 0u && host_intro_active == 0u && host_elvin_active == 0u) {
        memcpy(pocket_charset, &vic_bank1[0x1800u], sizeof(pocket_charset));
        if (im_state.pocket_mode == 0u) {
            /* $B646..$B68D: map live corridor map + frame tiles into $5C50..$5FAF */
            memcpy(&pocket_charset[0x0450u], im_map, IM_MAP_BYTES);
            memcpy(&pocket_charset[0x0780u], minimap_border_tiles, sizeof(minimap_border_tiles));
            /* $B716..$B725: sprite $36 ($4D80) = 2x3 pixel minimap cursor */
            memset(&host_sprites[0x0d80u], 0, 64u);
            host_sprites[0x0d80u] = 0xc0u;
            host_sprites[0x0d83u] = 0xc0u;
            host_sprites[0x0d86u] = 0xc0u;
        } else {
            memcpy(&pocket_charset[0x0450u], im_piece_work, IM_WORK_BYTES);
            if (im_state.pocket_ui == 2u && im_state.pocket_drag < IM_PIECE_SLOTS) {
                /* $3FA9..$3FFF: pack 6x3-tile dragged piece into sprites $36 (left) & $37 (right). */
                const uint8_t *src = &im_piece_work[(uint16_t)im_state.pocket_drag * IM_CARD_BYTES];
                uint8_t *s36 = &host_sprites[0x36u * 64u];
                uint8_t *s37 = &host_sprites[0x37u * 64u];
                uint8_t y;
                memset(s36, 0, 64u);
                memset(s37, 0, 64u);
                for (y = 0u; y < 21u; ++y) {
                    uint8_t tr = (uint8_t)(y >> 3);
                    uint8_t py = (uint8_t)(y & 7u);
                    const uint8_t *row_p = src + (uint16_t)tr * 48u + py;
                    s36[y * 3u + 0u] = row_p[0u];
                    s36[y * 3u + 1u] = row_p[8u];
                    s36[y * 3u + 2u] = row_p[16u];
                    s37[y * 3u + 0u] = row_p[24u];
                    s37[y * 3u + 1u] = row_p[32u];
                    s37[y * 3u + 2u] = row_p[40u];
                }
            }
        }
        for (i = 15u; i < 25u; ++i) {
            host_splits[i].enabled = 1u;
            host_splits[i].bg_color = 0x00u;
            host_splits[i].mc_mode = 1u;
            host_splits[i].has_mc_colors = 1u;
            host_splits[i].mc1 = 0x0eu;
            host_splits[i].mc2 = 0x06u;
            host_splits[i].charset = pocket_charset;
        }
    }

    view->screen = im_screen;
    view->color = im_color;
    if (host_title_active != 0u) {
        view->charset = title_charset;
    } else if (host_elvin_active != 0u) {
        view->charset = elvin_charset;
    } else if (im_state.charset_sel == 1u) {
        if (im_state.room_mode == 0x11u || im_state.room_mode == 0x1bu ||
            im_state.search_popup != 0u) {
            /* $5000..$508F: Simon-Says rooms AND search popup box overlay tiles $00..$11. */
            memcpy(room_charset, im_simon_buf, 144u);
            view->charset = room_charset;
        } else {
            view->charset = &vic_bank1[0x1000u];
        }
    } else {
        view->charset = &vic_bank1[0x0800u];
    }
    view->sprites = host_sprites;        /* $4000 + ptr * 64 */
    view->sprite_count = 255u;
    view->spr_ptr = host_spr_ptrs;
    view->vic = host_vic_regs;
    view->row_splits = host_splits;
}

/* Each SID voice occupies seven registers. The shape bits sit in the
 * high nibble of control. A pitch or shape update preserves the gate. */
static void im_host_voice(uint8_t ch, uint8_t wave, uint16_t step, uint8_t volume)
{
    uint8_t *voice = host_sid_regs + 7u * ch;
    uint8_t shape = (wave >= 0x10u) ? (uint8_t)(wave & 0xf0u) : (uint8_t)(wave << 4);
    voice[0] = (uint8_t)step;
    voice[1] = (uint8_t)(step >> 8);
    voice[4] = (uint8_t)(shape | (voice[4] & 1u));
    if (volume != 0u) voice[6] = volume == 15u ? 0x8fu : volume == 10u ? 0x6fu : 0x4fu;
}

static void im_host_pulse(uint8_t ch, uint16_t width)
{
    uint8_t *voice = host_sid_regs + 7u * ch;
    voice[2] = (uint8_t)width;
    voice[3] = (uint8_t)((width >> 8) & 0x0fu);
}

static void im_host_env(uint8_t ch, uint8_t a, uint8_t d, uint8_t s, uint8_t r)
{
    uint8_t *voice = host_sid_regs + 7u * ch;
    voice[5] = (uint8_t)(((a & 0x0fu) << 4) | (d & 0x0fu));
    voice[6] = (uint8_t)(((s & 0x0fu) << 4) | (r & 0x0fu));
}

static void im_host_gate(uint8_t ch, uint8_t on)
{
    uint8_t *control = &host_sid_regs[7u * ch + 4u];
    *control = (uint8_t)((*control & 0xfeu) | (on & 1u));
    c64_sid_gate(&host_sid, ch, (uint8_t)(on & 1u));
}

static void im_host_volume(uint8_t level)
{
    host_sid_regs[0x18] = (uint8_t)(level & 0x0fu);
}

#ifndef IM_SDL
static int write_ppm(const char *path, const uint8_t *rgba)
{
    FILE *f = fopen(path, "wb");
    int i;
    if (!f) return 0;
    fprintf(f, "P6\n%d %d\n255\n", C64_SCREEN_W, C64_SCREEN_H);
    for (i = 0; i < C64_SCREEN_W * C64_SCREEN_H; ++i) {
        fwrite(rgba + i * 4, 1, 3, f);
    }
    fclose(f);
    return 1;
}
#endif

int main(int argc, char **argv)
{
    static uint8_t rgba[C64_SCREEN_W * C64_SCREEN_H * 4];
    int16_t pcm[800];
    c64_vic_view_t view;

    if (argc < 2 || !load_game_assets(argv[1])) {
        fprintf(stderr, "Usage: %s <im_clean.prg|game_ram.bin> [out.ppm]\n", argv[0]);
        return 1;
    }

    c64_sid_init(&host_sid, 48000u);
    host_sid_regs[0x18] = 0x0fu;
    im_reset(0x37u);
    /* Enable cab (sprite 0), minimap cursor (sprite 6), cable (sprite 7). */
    im_sprites.enabled |= 0xc1u;

#ifdef IM_SDL
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window *win = SDL_CreateWindow("Impossible Mission (cc8b C64/X16 core)",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        C64_SCREEN_W * 3, C64_SCREEN_H * 3, SDL_WINDOW_SHOWN);
    SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED);
    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ABGR8888,
        SDL_TEXTUREACCESS_STREAMING, C64_SCREEN_W, C64_SCREEN_H);
    SDL_AudioSpec want, have;
    SDL_AudioDeviceID adev;
    uint32_t ess_acc = 0u;
    int32_t ess_prev = 0;
    int32_t ess_cur = 0;
    int32_t ess_lp = 0;
    uint8_t intro_stage = 0u;
    uint8_t intro_wait = 0u;
    uint32_t start_tick;
    uint32_t frame_num = 0u;

    memset(&want, 0, sizeof(want));
    want.freq = 48000;
    want.format = AUDIO_S16SYS;
    want.channels = 1;
    want.samples = 512;
    adev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (adev != 0) {
        /* Pre-buffer 2 frames (33ms) of silence so CoreAudio never underruns on frame 0. */
        memset(pcm, 0, sizeof(pcm));
        SDL_QueueAudio(adev, pcm, sizeof(pcm));
        SDL_QueueAudio(adev, pcm, sizeof(pcm));
        SDL_PauseAudioDevice(adev, 0);
    }

    if (argc >= 4 && strcmp(argv[2], "--room") == 0) {
        uint8_t room_id = (uint8_t)atoi(argv[3]);
        im_build_room(room_id, 0u);
        im_room_curtain_finish();
        im_state.jump_state = 0xffu;
    } else {
        /* Boot onto the 1984 Epyx Impossible Mission title screen. */
        host_title_open();
    }
#if IM_CHEATS
    printf("Cheats enabled (IM_CHEATS=1):\n"
           "  [ / ]  Warp to top of prev / next elevator shaft\n"
           "  G      Toggle immunity to robots, plasma, and orbs\n"
           "  P      Collect all 4 puzzle pieces for one puzzle\n"
           "  O      Align & solve one puzzle (reveals password letter)\n"
           "  K      Warp to hallway beside special room (Control Room / Simon #1 / Simon #2)\n");
    fflush(stdout);
#endif

    start_tick = SDL_GetTicks();
    {
        int running = 1;
        while (running) {
            SDL_Event ev;
            uint8_t joy = 0u;
            const uint8_t *ks;
            while (SDL_PollEvent(&ev)) {
                if (ev.type == SDL_QUIT) running = 0;
                if (ev.type == SDL_KEYDOWN) {
                    if (ev.key.keysym.sym == SDLK_ESCAPE) running = 0;
                    if (ev.key.keysym.sym == SDLK_r) {
                        host_title_active = 0u;
                        host_intro_active = 0u;
                        intro_stage = 0u;
                        host_ess.active = 0u;
                        im_reset((uint8_t)(SDL_GetTicks() & 0xffu));
                        im_sprites.enabled |= 0xc1u;
                    }
                    if (host_title_active != 0u &&
                        (ev.key.keysym.sym == SDLK_SPACE || ev.key.keysym.sym == SDLK_RETURN)) {
                        /* Transition from Epyx title screen into $39F1 rock-backdrop
                         * intro + "Another visitor. Stay awhile... stay forever!" */
                        uint8_t seed = (uint8_t)(host_title_tick ^ (SDL_GetTicks() & 0xffu));
                        host_title_active = 0u;
                        host_intro_active = 1u;
                        intro_stage = 1u;
                        im_reset(seed);
                        im_sprites.enabled |= 0x81u;
                        im_draw_intro_backdrop(seed);
                        c64_ess_start(&host_ess, C64_ESS_FMT_IM, ess_tables, 0xe000u,
                                      (uint16_t)sizeof(ess_tables), 0xe000u, 2u);
                    } else if (intro_stage != 0u &&
                        (ev.key.keysym.sym == SDLK_SPACE || ev.key.keysym.sym == SDLK_RETURN)) {
                        intro_stage = 4u;
                        host_ess.active = 0u;
                    }
#if IM_CHEATS
                    if (host_title_active == 0u && intro_stage == 0u) {
                        uint8_t rseed = (uint8_t)(im_state.frame ^ (SDL_GetTicks() & 0xffu));
                        if (ev.key.keysym.sym == SDLK_LEFTBRACKET) {
                            host_cheat_step_elevator(-1, rseed);
                        } else if (ev.key.keysym.sym == SDLK_RIGHTBRACKET) {
                            host_cheat_step_elevator(1, rseed);
                        } else if (ev.key.keysym.sym == SDLK_g) {
                            host_cheat_immune ^= 1u;
                            SDL_SetWindowTitle(win, host_cheat_immune
                                ? "Impossible Mission (cc8b C64/X16 core) [IMMUNE]"
                                : "Impossible Mission (cc8b C64/X16 core)");
                            printf("[CHEAT] Robot/orb immunity: %s\n", host_cheat_immune ? "ON" : "OFF");
                            fflush(stdout);
                        } else if (ev.key.keysym.sym == SDLK_p) {
                            host_cheat_give_puzzle_pieces();
                        } else if (ev.key.keysym.sym == SDLK_o) {
                            host_cheat_solve_one_puzzle();
                        } else if (ev.key.keysym.sym == SDLK_k) {
                            host_cheat_warp_special_room(rseed);
                        }
                    }
#endif
                }
            }
            ks = SDL_GetKeyboardState(NULL);
            if (ks[SDL_SCANCODE_UP] || ks[SDL_SCANCODE_W]) joy |= IM_JOY_UP;
            if (ks[SDL_SCANCODE_DOWN] || ks[SDL_SCANCODE_S]) joy |= IM_JOY_DOWN;
            if (ks[SDL_SCANCODE_LEFT] || ks[SDL_SCANCODE_A]) joy |= IM_JOY_LEFT;
            if (ks[SDL_SCANCODE_RIGHT] || ks[SDL_SCANCODE_D]) joy |= IM_JOY_RIGHT;
            if (ks[SDL_SCANCODE_SPACE] || ks[SDL_SCANCODE_RETURN]) joy |= IM_JOY_FIRE;

            if (host_title_active != 0u) {
                host_title_step();
            } else if (intro_stage != 0u) {
                if (intro_stage == 1u && !host_ess.active) {
                    intro_stage = 2u;
                    intro_wait = 32u;
                } else if (intro_stage == 2u) {
                    if (intro_wait > 0u) {
                        --intro_wait;
                    } else {
                        intro_stage = 3u;
                        c64_ess_start(&host_ess, C64_ESS_FMT_IM, ess_tables, 0xe000u,
                                      (uint16_t)sizeof(ess_tables), 0xe000u, 3u);
                    }
                } else if (intro_stage == 3u && !host_ess.active) {
                    intro_stage = 4u;
                }
                if (intro_stage == 4u) {
                    intro_stage = 0u;
                    host_intro_active = 0u;
                    im_draw_pocket_chrome();
                    im_clear_pocket_window();
                    im_draw_minimap();
                    im_sprites.enabled |= 0x40u;
                }
            } else {
#if IM_CHEATS
                uint8_t ov = host_cheat_immune ? 0u : im_host_sprite_overlap();
#else
                uint8_t ov = im_host_sprite_overlap();
#endif
                im_step_frame(joy, ov, im_state.frame);
                im_hw_stage_audio();
            }

            if (im_state.speech_req != 0u) {
                uint8_t phrase = (uint8_t)(im_state.speech_req - 1u);
                im_state.speech_req = 0u;
                if (phrase < 8u) {
                    c64_ess_start(&host_ess, C64_ESS_FMT_IM, ess_tables, 0xe000u,
                                  (uint16_t)sizeof(ess_tables), 0xe000u, phrase);
                }
            }

            if (adev != 0 && SDL_GetQueuedAudioSize(adev) < 48000u / 2u) {
                int i;
                c64_sid_render(&host_sid, host_sid_regs, pcm, 800);
                /* Boost SID output to match C64 line level alongside ESS speech
                 * ($D418=5 normal gameplay, 0..7 modulated during electrocution). */
                for (i = 0; i < 800; ++i) {
                    int32_t s = (int32_t)pcm[i] * 7;
                    if (s > 32767) s = 32767;
                    if (s < -32768) s = -32768;
                    pcm[i] = (int16_t)s;
                }
                if (host_ess.active || ess_lp != 0) {
                    for (i = 0; i < 800; ++i) {
                        int32_t interp;
                        ess_acc += 10126u;
                        while (ess_acc >= 48000u) {
                            ess_acc -= 48000u;
                            ess_prev = ess_cur;
                            ess_cur = host_ess.active ? (int32_t)c64_ess_step(&host_ess) * 140 : 0;
                        }
                        interp = ess_prev + (int32_t)(((int64_t)(ess_cur - ess_prev) * (int64_t)ess_acc) / 48000);
                        /* Gentle 1-pole low-pass (~4.5 kHz) matching C64 analog audio stage. */
                        ess_lp += (interp - ess_lp) >> 2;
                        {
                            int32_t mixed = (int32_t)pcm[i] + ess_lp;
                            if (mixed > 32767) mixed = 32767;
                            if (mixed < -32768) mixed = -32768;
                            pcm[i] = (int16_t)mixed;
                        }
                    }
                }
                SDL_QueueAudio(adev, pcm, sizeof(pcm));
            }

            im_host_sync_vic(&view);
            c64_vic_render_rgba(&view, rgba);
            SDL_UpdateTexture(tex, NULL, rgba, C64_SCREEN_W * 4);
            SDL_RenderClear(ren);
            SDL_RenderCopy(ren, tex, NULL, NULL);
            SDL_RenderPresent(ren);

            ++frame_num;
            {
                uint32_t target_tick = start_tick + (uint32_t)((uint64_t)frame_num * 1000u / 60u);
                int32_t rem = (int32_t)(target_tick - SDL_GetTicks());
                if (rem > 0) {
                    SDL_Delay((uint32_t)rem);
                } else if (rem < -100) {
                    start_tick = SDL_GetTicks();
                    frame_num = 0u;
                }
            }
        }
    }
    if (adev != 0) {
        SDL_CloseAudioDevice(adev);
    }
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
#else
#if IM_CHEATS
    if (argc >= 3 && strcmp(argv[2], "--test-cheats") == 0) {
        uint8_t k;
        host_cheat_immune = 1u;
        host_cheat_step_elevator(1, 0x37u);
        host_cheat_step_elevator(-1, 0x37u);
        for (k = 0u; k < 3u; ++k) {
            host_cheat_warp_special_room(0x37u);
        }
        host_cheat_warp_special_room(0x37u); /* Land back at Elvin's Control Room hallway */
        for (k = 0u; k < 9u; ++k) {
            host_cheat_give_puzzle_pieces();
            host_cheat_solve_one_puzzle();
        }
        if (im_state.puzzles_solved != 9u || im_check_control_room() == 0u) {
            fprintf(stderr, "Cheat test failed: solved=%u\n", (unsigned)im_state.puzzles_solved);
            return 1;
        }
        printf("Cheat self-test passed (9/9 puzzles solved, Control Room unlocked, immune=%u)\n",
               (unsigned)host_cheat_immune);
    } else
#endif
    if (argc >= 4 && strcmp(argv[2], "--title") == 0) {
        int i;
        int steps = (argc >= 5) ? atoi(argv[4]) : 48;
        host_title_open();
        for (i = 0; i < steps; ++i) host_title_step();
    } else if (argc >= 4 && strcmp(argv[2], "--elvin") == 0) {
        im_state.game_over = 2u;
        im_state.end_timer = 180u;
    } else if (argc >= 4 && strcmp(argv[2], "--room") == 0) {
        uint8_t room_id = (uint8_t)atoi(argv[3]);
        im_build_room(room_id, 0u);
        im_room_curtain_finish();
        im_step_frame(IM_JOY_RIGHT, im_host_sprite_overlap(), 0x37u);
    } else {
        im_step_frame(IM_JOY_DOWN, im_host_sprite_overlap(), 0x37u);
    }
    im_host_sync_vic(&view);
    c64_vic_render_rgba(&view, rgba);
    im_hw_stage_audio();
    c64_sid_render(&host_sid, host_sid_regs, pcm, 800);
    {
        /* Verify ESS phrase 0 ("Another visitor") synthesis via shared c64_ess.h */
        unsigned ess_samples = 0u;
        int ess_peak = 0;
        const char *ppm_out = NULL;
        if (argc >= 4 && (strcmp(argv[2], "--title") == 0 || strcmp(argv[2], "--elvin") == 0)) {
            ppm_out = argv[3];
        } else if (argc >= 5 && strcmp(argv[2], "--room") == 0) {
            ppm_out = argv[4];
        } else if (argc >= 3 && strcmp(argv[2], "--room") != 0 && strcmp(argv[2], "--test-cheats") != 0) {
            ppm_out = argv[2];
        } else if (argc >= 4 && strcmp(argv[2], "--test-cheats") == 0) {
            ppm_out = argv[3];
        }
        c64_ess_start(&host_ess, C64_ESS_FMT_IM, ess_tables, 0xe000u,
                      (uint16_t)sizeof(ess_tables), 0xe000u, 0u);
        while (host_ess.active && ess_samples < 60000u) {
            int8_t s = c64_ess_step(&host_ess);
            int a = s < 0 ? -s : s;
            if (a > ess_peak) ess_peak = a;
            ess_samples++;
        }
        if (host_ess.active || ess_samples < 1000u || ess_peak == 0) {
            fprintf(stderr, "ESS smoke test failed: active=%u samples=%u peak=%d\n",
                    (unsigned)host_ess.active, ess_samples, ess_peak);
            return 1;
        }
        if (ppm_out) {
            if (!write_ppm(ppm_out, rgba)) {
                fprintf(stderr, "Failed to write %s\n", ppm_out);
                return 1;
            }
            printf("Rendered 320x200 frame to %s (SID=%d, ESS phrase0=%u samples peak=%d)\n",
                   ppm_out, (int)pcm[0], ess_samples, ess_peak);
        } else {
            printf("Host shim smoke test passed (VIC-II 320x200 + SID 800 + ESS %u samples peak=%d)\n",
                   ess_samples, ess_peak);
        }
    }
#endif
    return 0;
}
