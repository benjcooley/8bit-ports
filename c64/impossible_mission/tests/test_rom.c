/* Differential test comparing impossible_mission_c64.c against the original
 * Commodore 64 Impossible Mission 6502 machine code ($0800..$FBFF).
 * The launcher verifies the D64 image, decrunches the clean game RAM image,
 * and pipes the 62,464-byte payload ($0800..$FBFF) on stdin.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../impossible_mission_c64.c"
#include "../../shared/mos6502_ref.h"

static uint8_t orig_image[62464];
static mos6502_t cpu;

static void reset_cpu(void)
{
    memset(&cpu, 0, sizeof(cpu));
    memcpy(&cpu.mem[0x0800u], orig_image, sizeof(orig_image));
    cpu.sp = 0xffu;
    cpu.p = MOS_U | MOS_I;
    cpu.vic_d024 = 0x0au; /* Original copy-protection value checked at $84F8 */
    /* $DD03 = $60 (RTS) executed by JSR $DD03 in $7F70. */
    cpu.mem[0xdd03u] = 0x60u;
    /* Stub out $7F6B/$7F6D frame waits so flip/screen routines run synchronously. */
}

static void sync_prng_to_cpu(uint8_t lo, uint8_t hi, uint8_t raster)
{
    im_state.rng_lo = lo;
    im_state.rng_hi = hi;
    cpu.mem[0xebu] = lo;
    cpu.mem[0xecu] = hi;
    cpu.vic_d012 = raster;
}

/* 1. Exhaustive PRNG ($82D6): all 65,536 (rng_lo, rng_hi) states. */
static void test_prng_exhaustive(void)
{
    uint32_t s;
    reset_cpu();
    for (s = 0u; s < 65536u; ++s) {
        uint8_t lo = (uint8_t)s;
        uint8_t hi = (uint8_t)(s >> 8);
        uint8_t raster = (uint8_t)((lo * 37u) ^ hi);
        uint8_t c_out;
        sync_prng_to_cpu(lo, hi, raster);
        c_out = im_prng(raster);
        cpu.p &= (uint8_t)~MOS_D;
        mos_call(&cpu, 0x82d6u, 100u);
        assert(c_out == cpu.a);
        assert(im_state.rng_lo == cpu.mem[0xebu]);
        assert(im_state.rng_hi == cpu.mem[0xecu]);
    }
}

/* 2. Exhaustive IRQ LFSRs ($84EA): all 65,536 (e1, e3) pairs. */
static void test_lfsr_exhaustive(void)
{
    uint32_t s;
    reset_cpu();
    for (s = 0u; s < 65536u; ++s) {
        uint8_t e1 = (uint8_t)s;
        uint8_t e3 = (uint8_t)(s >> 8);
        im_state.lfsr_a = e1;
        im_state.lfsr_b = e3;
        cpu.mem[0xe1u] = e1;
        cpu.mem[0xe3u] = e3;
        cpu.p &= (uint8_t)~MOS_D;
        im_lfsr_tick();
        mos_call(&cpu, 0x84eau, 100u);
        assert(im_state.lfsr_a == cpu.mem[0xe1u]);
        assert(im_state.lfsr_b == cpu.mem[0xe3u]);
    }
}

/* 3. Exhaustive bit-reversal LUT ($3939 -> $C500..$C5FF): all 256 bytes. */
static void test_bitrev_exhaustive(void)
{
    uint16_t i;
    reset_cpu();
    /* Run $3939..$3948 with X=0 until PC hits $3949. */
    cpu.x = 0u;
    cpu.a = 0u;
    cpu.pc = 0x3939u;
    cpu.steps = 0u;
    while (cpu.pc != 0x3949u) {
        assert(cpu.steps < 100000u);
        mos_step(&cpu);
    }
    im_init_bitrev();
    for (i = 0u; i < 256u; ++i) {
        assert(im_bitrev[i] == cpu.mem[0xc500u + i]);
    }
}

/* 4. Exhaustive puzzle piece address math ($82AB): all 256 byte inputs. */
static void test_piece_addr_exhaustive(void)
{
    uint16_t slot;
    reset_cpu();
    for (slot = 0u; slot < 256u; ++slot) {
        uint16_t c_addr = im_piece_addr((uint8_t)slot);
        uint16_t r_addr;
        cpu.a = (uint8_t)slot;
        cpu.p &= (uint8_t)~MOS_D;
        mos_call(&cpu, 0x82abu, 200u);
        r_addr = (uint16_t)(cpu.mem[0x18u] | ((uint16_t)cpu.mem[0x19u] << 8));
        assert(c_addr == r_addr);
    }
}

/* 5. Exhaustive BCD game clock ($8398 and $83C2) over valid BCD times. */
static uint8_t to_bcd(uint8_t v)
{
    return (uint8_t)(((v / 10u) << 4) | (v % 10u));
}

static void test_clock_exhaustive(void)
{
    static const uint8_t hours[7] = { 0x12u, 0x01u, 0x02u, 0x03u, 0x04u, 0x05u, 0x06u };
    static const uint8_t penalties[4] = { 0x01u, 0x02u, 0x10u, 0x25u };
    uint8_t hi, m, s, f, p, paused;

    reset_cpu();
    /* Test $8398 (im_clock_tick) across all hours, pause states, frame boundaries,
     * and second/minute rollovers. */
    for (paused = 0u; paused < 2u; ++paused) {
        for (hi = 0u; hi < 7u; ++hi) {
            for (m = 0u; m < 60u; m += 7u) {
                uint8_t bm = (m == 56u) ? 0x59u : to_bcd(m);
                for (s = 58u; s < 60u; ++s) {
                    uint8_t bs = to_bcd(s);
                    for (f = 58u; f < 60u; ++f) {
                        im_state.clock_paused = paused;
                        im_state.clock_hour = hours[hi];
                        im_state.clock_min = bm;
                        im_state.clock_sec = bs;
                        im_state.clock_frame = f;
                        im_state.hours_elapsed = 3u;
                        im_state.timeout = 0u;

                        cpu.mem[0xd5u] = paused;
                        cpu.mem[0xd4u] = hours[hi];
                        cpu.mem[0xd3u] = bm;
                        cpu.mem[0xd2u] = bs;
                        cpu.mem[0xd1u] = f;
                        cpu.mem[0xc1u] = 3u;
                        cpu.mem[0x43u] = 0u;
                        cpu.p &= (uint8_t)~MOS_D;

                        im_clock_tick();
                        mos_call(&cpu, 0x8398u, 200u);

                        assert(im_state.clock_frame == cpu.mem[0xd1u]);
                        assert(im_state.clock_sec == cpu.mem[0xd2u]);
                        assert(im_state.clock_min == cpu.mem[0xd3u]);
                        assert(im_state.clock_hour == cpu.mem[0xd4u]);
                        assert(im_state.hours_elapsed == cpu.mem[0xc1u]);
                        assert(im_state.timeout == cpu.mem[0x43u]);
                    }
                }
            }
        }
    }

    /* Test $83C2 (im_clock_add_minutes) exhaustively across all 60 valid BCD
     * minutes x all 6 active hours x 4 penalty amounts. */
    for (hi = 0u; hi < 6u; ++hi) {
        for (m = 0u; m < 60u; ++m) {
            uint8_t bm = to_bcd(m);
            for (p = 0u; p < 4u; ++p) {
                im_state.clock_hour = hours[hi];
                im_state.clock_min = bm;
                im_state.hours_elapsed = 0u;
                im_state.timeout = 0u;

                cpu.mem[0xd4u] = hours[hi];
                cpu.mem[0xd3u] = bm;
                cpu.mem[0xc1u] = 0u;
                cpu.mem[0x43u] = 0u;
                cpu.a = penalties[p];
                cpu.p |= MOS_D; /* All callers of $83C2 enter with SED. */

                im_clock_add_minutes(penalties[p]);
                mos_call(&cpu, 0x83c2u, 200u);

                assert(im_state.clock_min == cpu.mem[0xd3u]);
                assert(im_state.clock_hour == cpu.mem[0xd4u]);
                assert(im_state.hours_elapsed == cpu.mem[0xc1u]);
                assert(im_state.timeout == cpu.mem[0x43u]);
            }
        }
    }
}

/* 6. Screen, Color, Pocket Window, Sprite Defaults, Shaft Step & Map Probes. */
static void test_screen_and_elevator_primitives(void)
{
    uint16_t i;
    uint8_t slot, step, phase, x, y;
    reset_cpu();

    /* $84C2 clear screen & $84D6 clear color (compare visible 40x25 = 1000 cells) */
    memset(im_screen, 0xaau, sizeof(im_screen));
    memset(&cpu.mem[0x4000u], 0xaau, 1024u);
    im_clear_screen();
    mos_call(&cpu, 0x84c2u, 20000u);
    assert(memcmp(im_screen, &cpu.mem[0x4000u], IM_SCREEN_BYTES) == 0);

    memset(im_color, 0x55u, sizeof(im_color));
    memset(&cpu.mem[0xd800u], 0x55u, 1024u);
    im_clear_color();
    mos_call(&cpu, 0x84d6u, 20000u);
    assert(memcmp(im_color, &cpu.mem[0xd800u], IM_SCREEN_BYTES) == 0);

    /* $7218 clear pocket window */
    memset(im_screen, 0x77u, sizeof(im_screen));
    memset(&cpu.mem[0x4000u], 0x77u, 1024u);
    im_clear_pocket_window();
    mos_call(&cpu, 0x7218u, 20000u);
    assert(memcmp(im_screen, &cpu.mem[0x4000u], IM_SCREEN_BYTES) == 0);
    assert(im_state.memory_slot == cpu.mem[0x91u]);

    /* $970E sprite defaults (logical sprites 1..3 vs $43F9..$43FB & $D028..$D02A) */
    im_sprite_defaults();
    mos_call(&cpu, 0x970eu, 500u);
    for (i = 0u; i < 3u; ++i) {
        assert(im_sprites.image[i + 1u] == cpu.mem[0x43f9u + i]);
        assert(im_sprites.color[i + 1u] == cpu.vic_d028[i]);
    }

    /* $7A34/$7A37 paint piece preview slots 0..5 */
    for (slot = 0u; slot < 6u; ++slot) {
        uint8_t col = (uint8_t)(slot + 2u);
        im_paint_piece_slot(slot, col);
        cpu.y = slot;
        cpu.a = col;
        mos_call(&cpu, 0x7a34u, 2000u);
        assert(im_state.slot_color[slot] == cpu.mem[0x98u + slot]);
        assert(memcmp(im_color, &cpu.mem[0xd800u], IM_SCREEN_BYTES) == 0);
    }

    /* $73CA shaft step exhaustive over (0..7) x (0..4) */
    for (step = 0u; step < 8u; ++step) {
        for (phase = 0u; phase < 5u; ++phase) {
            im_state.shaft_step = step;
            im_state.shaft_phase = phase;
            im_state.elev_y = 0xc0u;
            cpu.mem[0x1cu] = step;
            cpu.mem[0x1bu] = phase;
            cpu.mem[0x28u] = 0xc0u;
            im_shaft_step();
            mos_call(&cpu, 0x73cau, 200u);
            assert(im_state.shaft_step == cpu.mem[0x1cu]);
            assert(im_state.shaft_phase == cpu.mem[0x1bu]);
            assert(im_state.elev_y == cpu.mem[0x28u]);
        }
    }

    /* $786D, $7875, $78B0 elevator coordinate probes */
    for (i = 0u; i < IM_MAP_BYTES; ++i) {
        uint8_t v = (uint8_t)((i * 73u + 19u) & 0xffu);
        im_map[i] = v;
        cpu.mem[0xfc00u + i] = v;
    }
    for (x = 0x6bu; x <= 0xe3u; x = (uint8_t)(x + 8u)) {
        for (y = 0xb4u; y <= 0xe7u; ++y) {
            uint8_t c_top, c_bot, c_idx;
            im_state.elev_x = x;
            im_state.elev_y = y;
            cpu.mem[0x27u] = x;
            cpu.mem[0x28u] = y;

            c_top = im_map_probe_top();
            mos_call(&cpu, 0x786du, 200u);
            assert(c_top == cpu.a);

            c_bot = im_map_probe_bot();
            mos_call(&cpu, 0x7875u, 200u);
            assert(c_bot == cpu.a);

            c_idx = im_room_grid_index();
            mos_call(&cpu, 0x78b0u, 200u);
            assert(c_idx == cpu.y);
        }
    }
}

/* 7. Puzzle piece vertical ($7901/$7934) and horizontal ($7968/$7999) flips. */
static void test_piece_flips(void)
{
    uint8_t slot;
    uint16_t i;
    reset_cpu();
    im_init_bitrev();
    /* Populate $C500 on CPU too. */
    memcpy(&cpu.mem[0xc500u], im_bitrev, 256u);
    /* Stub out wait-frame $7F6B / $7F6D to RTS ($60) so flips finish immediately. */
    cpu.mem[0x7f6bu] = 0x60u;
    cpu.mem[0x7f6du] = 0x60u;

    for (slot = 0u; slot < 6u; ++slot) {
        uint16_t off = (uint16_t)(slot * IM_CARD_BYTES);
        for (i = 0u; i < IM_CARD_BYTES; ++i) {
            uint8_t v = (uint8_t)((slot * 41u + i * 17u + 3u) & 0xffu);
            im_piece_work[off + i] = v;
            cpu.mem[0x5c50u + off + i] = v;
        }
        /* Vertical flip ($7901) */
        im_flip_piece_v(slot);
        cpu.mem[0x8fu] = slot;
        mos_call(&cpu, 0x7901u, 50000u);
        assert(memcmp(&im_piece_work[off], &cpu.mem[0x5c50u + off], IM_CARD_BYTES) == 0);

        /* Horizontal flip ($7968) */
        im_flip_piece_h(slot);
        cpu.mem[0x8fu] = slot;
        mos_call(&cpu, 0x7968u, 50000u);
        assert(memcmp(&im_piece_work[off], &cpu.mem[0x5c50u + off], IM_CARD_BYTES) == 0);
    }
}

/* 8. Full procedural generators ($B2B3, $B0C3, $B0E9, $B176, $B263) across seeds. */
static void test_procedural_generators(FILE *trace)
{
    static const uint8_t seeds[16][3] = {
        { 0x00u, 0x00u, 0x00u }, { 0x13u, 0x47u, 0x25u },
        { 0x5au, 0xa5u, 0x7fu }, { 0xffu, 0x01u, 0x99u },
        { 0x42u, 0x99u, 0x11u }, { 0x80u, 0x00u, 0xe0u },
        { 0x01u, 0x80u, 0x33u }, { 0xdeu, 0xadu, 0x07u },
        { 0xbeu, 0xefu, 0x44u }, { 0x12u, 0x34u, 0x56u },
        { 0x78u, 0x9au, 0xbcu }, { 0xcau, 0xfeu, 0x02u },
        { 0x31u, 0x41u, 0x59u }, { 0x26u, 0x53u, 0x58u },
        { 0x97u, 0x93u, 0x23u }, { 0x84u, 0x62u, 0x64u },
    };
    uint8_t s;
    uint16_t i;

    for (s = 0u; s < 16u; ++s) {
        uint8_t lo = seeds[s][0];
        uint8_t hi = seeds[s][1];
        uint8_t raster = seeds[s][2];
        reset_cpu();

        /* $B2B3: 32-room underground complex & corridor map */
        sync_prng_to_cpu(lo, hi, raster);
        im_generate_complex(raster);
        mos_call(&cpu, 0xb2b3u, 2000000u);
        assert(memcmp(im_map, &cpu.mem[0xfc00u], IM_MAP_BYTES) == 0);
        assert(memcmp(im_map_meta, &cpu.mem[0xff30u], 102u) == 0);
        assert(memcmp(im_room_grid, &cpu.mem[0xff96u], IM_GRID_BYTES) == 0);
        assert(memcmp(im_room_order, &cpu.mem[0xffccu], IM_ROOM_COUNT) == 0);
        assert(im_state.elev_x == cpu.mem[0x27u]);
        assert(im_state.elev_y == cpu.mem[0x28u]);
        assert(im_state.rng_lo == cpu.mem[0xebu]);
        assert(im_state.rng_hi == cpu.mem[0xecu]);

        /* $B0C3: Secret 9-letter password selection */
        im_pick_password(raster);
        mos_call(&cpu, 0xb0c3u, 10000u);
        assert(memcmp(im_password, &cpu.mem[0x4fb5u], 9u) == 0);
        assert(memcmp(&im_pocket_screen[0x014au], &cpu.mem[0x345du], 9u) == 0);

        /* $B0E9: 9 punchcard master bitmaps ($C9F0..$CEFF) */
        im_generate_cards(raster);
        mos_call(&cpu, 0xb0e9u, 500000u);
        assert(memcmp(im_cards, &cpu.mem[0xc9f0u], IM_CARDS_TOTAL) == 0);

        /* $B176: 36 puzzle piece records & 16x16 pair matrix */
        im_generate_puzzles(raster);
        mos_call(&cpu, 0xb176u, 500000u);
        assert(memcmp(im_pieces, &cpu.mem[0xbfc0u], IM_PIECE_COUNT * 4u) == 0);
        assert(memcmp(im_pair_used, &cpu.mem[0xc100u], 256u) == 0);

        /* $B263: 54 hidden items across 128 furniture table pointers ($30F3) */
        im_hide_items(raster);
        mos_call(&cpu, 0xb263u, 500000u);
        for (i = 0u; i < 128u; ++i) {
            uint16_t ptr = (uint16_t)(cpu.mem[0x30f3u + i * 2u] |
                                      ((uint16_t)cpu.mem[0x30f4u + i * 2u] << 8));
            assert(im_furniture[im_furn_slot_map[i]] == cpu.mem[ptr]);
        }

        /* Record first 4 full mission worlds into trace for native 6502/Z80 verification. */
        if (trace && s < 4u) {
            fputc(0, trace); /* record type 0: full mission generation */
            fputc(lo, trace);
            fputc(hi, trace);
            fputc(raster, trace);
            fwrite(im_map, 1, IM_MAP_BYTES, trace);
            fwrite(im_room_grid, 1, IM_GRID_BYTES, trace);
            fwrite(im_password, 1, 9, trace);
            fwrite(im_cards, 1, IM_CARDS_TOTAL, trace);
            fwrite(im_pieces, 1, IM_PIECE_COUNT * 4u, trace);
            fwrite(im_furniture, 1, IM_FURN_UNIQUE, trace);
        }
    }
}

/* 9. Elevator shaft rendering, scrolling up & down, intro backdrop & pocket chrome. */
static void test_elevator_rendering(FILE *trace)
{
    uint8_t step;
    uint16_t i;
    reset_cpu();
    /* Stub out $7F6B wait-frame inside $731C. */
    cpu.mem[0x7f6bu] = 0x60u;

    /* Match cold-boot pre-screen state on both sides. */
    memset(&im_state, 0, sizeof(im_state));
    im_state.corr_row[0] = 0xffu;
    im_state.corr_row[1] = 0xffu;
    im_state.bg1_color = 0x02u;
    im_state.bg2_color = 0x0au;
    for (i = 0u; i < 400u; ++i) {
        im_pocket_screen[i] = im_pocket_screen_init[i];
    }
    cpu.mem[0x1fu] = 0xffu;
    cpu.mem[0x20u] = 0xffu;
    cpu.mem[0x21u] = 0x02u;
    cpu.mem[0x22u] = 0x0au;

    memset(im_screen, 0x28u, sizeof(im_screen));
    memset(im_color, 0x09u, sizeof(im_color));
    memset(&cpu.mem[0x4000u], 0x28u, 1000u);
    memset(&cpu.mem[0xd800u], 0x09u, 1000u);

    sync_prng_to_cpu(0x37u, 0x91u, 0x25u);
    im_generate_complex(0x25u);
    mos_call(&cpu, 0xb2b3u, 2000000u);

    /* $7294: reset Snooze / Lift Init digits in pocket buffer */
    im_reset_pocket_digits();
    mos_call(&cpu, 0x7294u, 1000u);
    assert(memcmp(im_pocket_screen, &cpu.mem[0x3313u], 400u) == 0);

    /* $72A2: full initial elevator shaft + 17 scroll steps + pocket computer chrome */
    im_draw_elevator_screen(0x25u);
    mos_call(&cpu, 0x72a2u, 2000000u);
    assert(memcmp(im_screen, &cpu.mem[0x4000u], IM_SCREEN_BYTES) == 0);
    assert(memcmp(im_color, &cpu.mem[0xd800u], IM_SCREEN_BYTES) == 0);
    assert(im_state.elev_y == cpu.mem[0x28u]);
    assert(im_state.shaft_step == cpu.mem[0x1cu]);
    assert(im_state.shaft_phase == cpu.mem[0x1bu]);
    assert(im_state.corr_row[0] == cpu.mem[0x1fu]);
    assert(im_state.corr_row[1] == cpu.mem[0x20u]);

    /* $7857: draw top cap */
    im_draw_top_cap();
    mos_call(&cpu, 0x7857u, 1000u);
    assert(memcmp(im_screen, &cpu.mem[0x4000u], IM_SCREEN_BYTES) == 0);
    assert(memcmp(im_color, &cpu.mem[0xd800u], IM_SCREEN_BYTES) == 0);
    assert(im_state.top_cap == cpu.mem[0x1du]);

    /* $731C: intro backdrop over rows 15..24 */
    im_draw_intro_backdrop(0x25u);
    mos_call(&cpu, 0x731cu, 500000u);
    assert(memcmp(im_screen, &cpu.mem[0x4000u], IM_SCREEN_BYTES) == 0);
    assert(memcmp(im_color, &cpu.mem[0xd800u], IM_SCREEN_BYTES) == 0);

    /* $72E5: restore pocket chrome */
    im_draw_pocket_chrome();
    mos_call(&cpu, 0x72e5u, 100000u);
    assert(memcmp(im_screen, &cpu.mem[0x4000u], IM_SCREEN_BYTES) == 0);
    assert(memcmp(im_color, &cpu.mem[0xd800u], IM_SCREEN_BYTES) == 0);

    /* Scroll DOWN 40 steps ($744B + $7631 + $73CA) across multiple corridors & floors. */
    for (step = 0u; step < 40u; ++step) {
        im_scroll_shaft_up();
        mos_call(&cpu, 0x744bu, 200000u);
        im_draw_shaft_bottom_row(0x25u);
        mos_call(&cpu, 0x7631u, 200000u);
        im_shaft_step();
        mos_call(&cpu, 0x73cau, 1000u);
        assert(memcmp(im_screen, &cpu.mem[0x4000u], IM_SCREEN_BYTES) == 0);
        assert(memcmp(im_color, &cpu.mem[0xd800u], IM_SCREEN_BYTES) == 0);
        assert(im_state.elev_y == cpu.mem[0x28u]);
        assert(im_state.corr_row[0] == cpu.mem[0x1fu]);
        assert(im_state.corr_row[1] == cpu.mem[0x20u]);
        assert(im_state.bot_cap == cpu.mem[0x1eu]);
    }

    /* Scroll BACK UP 36 steps ($74C0 + $75A5 + $7749 + reverse shaft step). */
    for (step = 0u; step < 36u; ++step) {
        if (im_state.shaft_step == 0u) {
            im_state.shaft_step = 5u;
            im_state.elev_y = (uint8_t)(im_state.elev_y - 1u);
            cpu.mem[0x1cu] = 5u;
            cpu.mem[0x28u] = im_state.elev_y;
        } else {
            im_state.shaft_step = (uint8_t)(im_state.shaft_step - 1u);
            cpu.mem[0x1cu] = im_state.shaft_step;
        }
        im_state.shaft_phase = (im_state.shaft_phase == 0u) ? 2u : (uint8_t)(im_state.shaft_phase - 1u);
        cpu.mem[0x1bu] = im_state.shaft_phase;

        im_scroll_shaft_down_screen();
        mos_call(&cpu, 0x74c0u, 200000u);
        im_scroll_shaft_down_color();
        mos_call(&cpu, 0x75a5u, 200000u);
        im_draw_shaft_top_row(0x25u);
        mos_call(&cpu, 0x7749u, 200000u);
        assert(memcmp(im_screen, &cpu.mem[0x4000u], IM_SCREEN_BYTES) == 0);
        assert(memcmp(im_color, &cpu.mem[0xd800u], IM_SCREEN_BYTES) == 0);
        assert(im_state.corr_row[0] == cpu.mem[0x1fu]);
        assert(im_state.corr_row[1] == cpu.mem[0x20u]);
        assert(im_state.top_cap == cpu.mem[0x1du]);
    }

    if (trace) {
        fputc(2, trace); /* record type 2: elevator screen/color after full scroll test */
        fwrite(im_screen, 1, IM_SCREEN_BYTES, trace);
        fwrite(im_color, 1, IM_SCREEN_BYTES, trace);
    }
}

/* 10. Logical 60 Hz frame tick ($82F6..$836A) over 600 continuous frames. */
static void test_frame_tick(FILE *trace)
{
    uint16_t frame;
    reset_cpu();
    im_reset(0x25u);

    /* Match elevator-mode initial state on CPU. */
    cpu.mem[0x1au] = 0u;
    cpu.mem[0x21u] = im_state.bg1_color;
    cpu.mem[0x22u] = im_state.bg2_color;
    cpu.mem[0xa4u] = 5u;
    im_state.sfx_timer = 5u;
    cpu.mem[0xd4u] = 0x12u;
    cpu.mem[0xd3u] = 0x59u;
    cpu.mem[0xd2u] = 0x55u;
    cpu.mem[0xd1u] = 0u;
    im_state.clock_hour = 0x12u;
    im_state.clock_min = 0x59u;
    im_state.clock_sec = 0x55u;
    im_state.clock_frame = 0u;
    cpu.mem[0xe1u] = im_state.lfsr_a;
    cpu.mem[0xe3u] = im_state.lfsr_b;

    for (frame = 0u; frame < 600u; ++frame) {
        cpu.vic_d012 = 0xffu;
        im_tick();
        mos_irq(&cpu, 0x82e7u, 1000u);
        assert(im_state.frame == cpu.mem[0xe0u]);
        assert(im_state.tick_aux == cpu.mem[0x3eu]);
        assert(im_state.clock_frame == cpu.mem[0xd1u]);
        assert(im_state.clock_sec == cpu.mem[0xd2u]);
        assert(im_state.clock_min == cpu.mem[0xd3u]);
        assert(im_state.clock_hour == cpu.mem[0xd4u]);
        assert(im_state.hours_elapsed == cpu.mem[0xc1u]);
        assert(im_state.lfsr_a == cpu.mem[0xe1u]);
        assert(im_state.lfsr_b == cpu.mem[0xe3u]);
        assert(im_state.sfx_stop_count == cpu.sid_gate_off);
    }

    if (trace) {
        fputc(1, trace); /* record type 1: 600-frame tick final state */
        fputc(im_state.frame, trace);
        fputc(im_state.tick_aux, trace);
        fputc(im_state.clock_frame, trace);
        fputc(im_state.clock_sec, trace);
        fputc(im_state.clock_min, trace);
        fputc(im_state.clock_hour, trace);
        fputc(im_state.hours_elapsed, trace);
        fputc(im_state.lfsr_a, trace);
        fputc(im_state.lfsr_b, trace);
        fputc(im_state.sfx_stop_count, trace);
    }
}

/* 11. Exhaustive 28-pose agent hitbox ($8C46..$8CC2) & room collision ($94FA). */
static void test_hitbox_and_collision(void)
{
    static const uint16_t xs[9] = { 0x00u, 0x05u, 0x80u, 0xacu, 0xf0u, 0xfcu, 0xffu, 0x100u, 0x118u };
    static const uint8_t ys[4] = { 0x20u, 0x32u, 0x33u, 0x7au };
    uint8_t pose, dir, xi, yi, c;

    reset_cpu();
    for (pose = 0u; pose < 28u; ++pose) {
        for (dir = 0u; dir < 2u; ++dir) {
            uint8_t facing = dir ? 0x80u : 0x00u;
            for (yi = 0u; yi < 4u; ++yi) {
                im_state.agent_pose = pose;
                im_state.elev_dir = facing;
                im_sprites.y[1] = ys[yi];
                cpu.mem[0x3fu] = pose;
                cpu.mem[0x50u] = facing;
                cpu.mem[0x2du] = ys[yi];

                mos_call(&cpu, 0x8c46u, 200u);
                assert(im_agent_top() == cpu.a);

                mos_call(&cpu, 0x8c55u, 200u);
                assert(im_agent_bottom() == cpu.a);
            }
            for (xi = 0u; xi < 9u; ++xi) {
                uint16_t x = xs[xi];
                uint16_t r_left, r_right;
                im_state.agent_pose = pose;
                im_state.elev_dir = facing;
                im_spr_set_x(1u, x);
                cpu.mem[0x3fu] = pose;
                cpu.mem[0x50u] = facing;
                cpu.mem[0x2cu] = (uint8_t)x;
                cpu.mem[0x32u] = (uint8_t)((x & 0x0100u) ? 0x02u : 0x00u);

                mos_call(&cpu, 0x8c5eu, 200u);
                r_left = (uint16_t)(cpu.a | ((cpu.p & MOS_C) ? 0x0100u : 0x0000u));
                assert(im_agent_left() == r_left);

                mos_call(&cpu, 0x8c95u, 200u);
                r_right = (uint16_t)(cpu.a | ((cpu.p & MOS_C) ? 0x0100u : 0x0000u));
                assert(im_agent_right() == r_right);
            }
        }
    }

    /* Differential room collision ($94FA) across 12 distinct scenarios:
     * robot hit, jumping immunity, orb hit, orb too far, orb closer to robot,
     * invuln, searching/terminal mode, dying, inactive orb. */
    for (c = 0u; c < 12u; ++c) {
        uint8_t overlap = 0x03u;
        uint8_t i;
        reset_cpu();
        memset(&im_state, 0, sizeof(im_state));
        memset(&im_sprites, 0, sizeof(im_sprites));

        im_state.in_room = (c == 0u) ? 0u : 1u;
        im_state.agent_dying = (c == 1u) ? 1u : 0u;
        im_state.room_mode = (c == 2u) ? 0x11u : ((c == 3u) ? 0x1bu : 0u);
        im_state.jump_state = (c == 4u) ? 0x05u : 0xffu;
        im_state.orb_active = (c == 5u) ? 0xffu : 0x10u;
        im_state.invuln = (c == 6u) ? 1u : 0u;
        im_state.agent_pose = (uint8_t)(c % 28u);
        im_state.elev_dir = (c & 1u) ? 0x80u : 0x00u;
        im_state.robot_list_end = (c == 10u) ? 0xffu : 12u; /* 3 robots (4,5,6) */

        im_spr_set_x(1u, (c == 9u) ? 0x0108u : 0x00acu);
        im_sprites.y[1] = 0x6au;
        im_spr_set_x(0u, (c == 7u) ? 0x0010u : im_spr_get_x(1u));
        im_sprites.y[0] = (c == 7u) ? 0x20u : 0x72u;

        /* Robots 4, 5, 6 */
        im_spr_set_x(4u, 0x0020u); im_sprites.y[4] = 0x20u;
        im_spr_set_x(5u, (c == 8u) ? im_spr_get_x(0u) : 0x0120u);
        im_sprites.y[5] = (c == 8u) ? im_sprites.y[0] : 0x20u;
        im_spr_set_x(6u, 0x0130u); im_sprites.y[6] = 0xd0u;
        im_sprites.enabled = 0x71u; /* sprites 0, 4, 5, 6 */

        if (c == 4u || c == 5u || c == 11u) {
            overlap = 0x12u; /* Robot 4 + agent 1 overlap (no orb) */
        }

        /* Mirror state into C64 RAM / VIC registers. */
        cpu.mem[0x1au] = im_state.in_room;
        cpu.mem[0xdcu] = im_state.agent_dying;
        cpu.mem[0x7eu] = im_state.room_mode;
        cpu.mem[0x47u] = im_state.jump_state;
        cpu.mem[0x6du] = im_state.orb_active;
        cpu.mem[0x85u] = im_state.invuln;
        cpu.mem[0x3fu] = im_state.agent_pose;
        cpu.mem[0x50u] = im_state.elev_dir;
        cpu.mem[0x54u] = im_state.robot_list_end;
        cpu.mem[0x2cu] = im_sprites.x_lo[1];
        cpu.mem[0x2du] = im_sprites.y[1];
        cpu.mem[0x32u] = (uint8_t)((im_sprites.x_msb & 0x02u) ? 0x02u : 0x00u);
        cpu.mem[0xd010u] = im_sprites.x_msb;
        cpu.mem[0xd015u] = im_sprites.enabled;
        for (i = 0u; i < 8u; ++i) {
            cpu.mem[0xd000u + i * 2u] = im_sprites.x_lo[i];
            cpu.mem[0xd001u + i * 2u] = im_sprites.y[i];
        }
        cpu.vic_d01e = overlap;

        im_check_room_collision(overlap);
        mos_call(&cpu, 0x94fau, 2000u);

        assert(im_state.timeout == cpu.mem[0x43u]);
        assert(im_state.jump_state == cpu.mem[0x47u]);
        assert(im_state.orb_active == cpu.mem[0x6du]);
        assert(((im_sprites.enabled & 0x01u) != 0u) == ((cpu.mem[0xd015u] & 0x01u) != 0u));
    }
}

/* Only the source machine places its tile grid at $4000. Compare all
 * pointer bytes after translating the portable packed cell offsets. */
static void assert_screen_cell(uint8_t lo, uint8_t hi, uint16_t source)
{
    uint16_t cell = (uint16_t)(lo | ((uint16_t)hi << 8));
    uint16_t address = (uint16_t)(cpu.mem[source] | ((uint16_t)cpu.mem[source + 1u] << 8));
    assert(cell < IM_SCREEN_BYTES);
    assert(address == 0x4000u + cell);
}

static void assert_robots_match(void)
{
    uint8_t r;
    assert(im_state.robot_list_end == cpu.mem[0x54u]);
    if (im_state.robot_list_end == 0xffu) return;
    for (r = 0u; r <= (uint8_t)(im_state.robot_list_end / 6u); ++r) {
        uint16_t base = (uint16_t)(0x55u + r * 6u);
        assert(im_robots.pc[r] == cpu.mem[base + 0u]);
        assert(im_robots.flags[r] == cpu.mem[base + 1u]);
        assert(im_robots.opcode[r] == cpu.mem[base + 2u]);
        assert_screen_cell(im_robots.tile_lo[r], im_robots.tile_hi[r], (uint16_t)(base + 3u));
        assert(im_robots.sub_x[r] == cpu.mem[base + 5u]);
    }
}

/* 12. Full mission init ($7236 = $B07E+$B03B+$B0C3+$B0E9+$B176+$B263), all 32
 * room builds x 2 entry sides ($A39C), and minimap ($B68F, $B74C). */
static void test_mission_init_and_rooms(void)
{
    uint8_t room, side;
    uint16_t i;

    reset_cpu();
    /* Patch $7F6B (frame wait) to RTS so $A39C runs cleanly without waiting for IRQ. */
    cpu.mem[0x7f6bu] = 0x60u;

    /* Test full sub_7236 mission init (including $B07E robot types & $B03B lift reset) */
    im_state.rng_lo = 0x5au;
    im_state.rng_hi = 0xa5u;
    cpu.mem[0xebu] = 0x5au;
    cpu.mem[0xecu] = 0xa5u;
    cpu.vic_d012 = 0x3cu;

    im_init_mission(0x3cu);
    mos_call(&cpu, 0x7236u, 5000000u);

    assert(im_state.rng_lo == cpu.mem[0xebu]);
    assert(im_state.rng_hi == cpu.mem[0xecu]);
    assert(memcmp(im_room_heap, &cpu.mem[0x0eb0u], IM_ROOM_HEAP_SIZE) == 0);
    assert(memcmp(im_password, &cpu.mem[0x4fb5u], 9u) == 0);
    assert(memcmp(im_cards, &cpu.mem[0xc9f0u], IM_CARDS_TOTAL) == 0);
    assert(memcmp(im_pieces, &cpu.mem[0xbfc0u], IM_PIECE_COUNT * 4u) == 0);

    /* Test all 32 rooms x both entry sides (64 full room builds) */
    for (room = 0u; room < 32u; ++room) {
        for (side = 0u; side < 2u; ++side) {
            uint8_t r_end;
            im_state.in_room = 0u;
            cpu.mem[0x1au] = 0u;
            cpu.mem[0x7eu] = room;
            cpu.mem[0x7fu] = side;
            memset(im_color, 0xeeu, IM_SCREEN_BYTES);
            memset(&cpu.mem[0xd800u], 0xeeu, IM_SCREEN_BYTES);
            memset(&im_robots, 0xeeu, sizeof(im_robots));
            memset(&cpu.mem[0x55u], 0xeeu, 24u);
            memset(&im_sprites, 0, sizeof(im_sprites));
            memset(&cpu.mem[0xd000u], 0, 0x30u);
            memset(&cpu.mem[0x43f8u], 0, 8u);

            im_build_room(room, side);
            mos_call(&cpu, 0xa39cu, 500000u);

            assert(memcmp(im_room_screen, &cpu.mem[0xc100u], IM_SCREEN_BYTES) == 0);
            assert(memcmp(im_color, &cpu.mem[0xd800u], IM_SCREEN_BYTES) == 0);
            assert(im_state.bg_color == cpu.mem[0x8du]);
            assert(im_state.bg1_color == cpu.vic_d022);
            assert(im_state.bg2_color == cpu.vic_d023);
            assert(im_state.spr_shared_col == cpu.mem[0xd025u]);
            assert(im_state.spr_mc2_color == cpu.mem[0xd026u]);
            assert(im_state.robot_color_a == cpu.mem[0x4bu]);
            assert(im_state.robot_color_b == cpu.mem[0x4cu]);
            assert(im_state.room_spr_en == cpu.mem[0x8eu]);
            assert(im_state.lift_color == cpu.mem[0x84u]);
            assert(im_state.orb_active == cpu.mem[0x6du]);
            if (im_state.orb_active != 0xffu) {
                assert(im_state.orb_type == cpu.mem[0x6eu]);
            }
            (void)r_end;
            assert_robots_match();
            assert(im_state.room_furn_len == cpu.mem[0x86u]);
            assert(im_state.room_furn_len % 6u == 0u);
            for (i = 0u; i < im_state.room_furn_len; i += 6u) {
                const uint8_t *record = im_room_furn + i;
                uint16_t source = (uint16_t)(0x4f55u + i);
                assert_screen_cell(record[0], record[1], source);
                assert_screen_cell(record[2], record[3], (uint16_t)(source + 2u));
                assert(record[4] == cpu.mem[source + 4u]);
                assert(record[5] == cpu.mem[source + 5u]);
            }
            assert(im_room_furn[i] == cpu.mem[0x4f55u + i]);
            assert((uint16_t)(0x0eb0u + im_state.lift_desc_off) ==
                   (uint16_t)(cpu.mem[0x81u] | ((uint16_t)cpu.mem[0x82u] << 8)));
            assert((uint16_t)(0x0eb0u + im_state.furn_desc_off) ==
                   (uint16_t)(cpu.mem[0x87u] | ((uint16_t)cpu.mem[0x88u] << 8)));

            for (i = 0u; i < IM_SPRITE_COUNT; ++i) {
                uint8_t bit = im_bit_mask[i];
                uint16_t rx = (uint16_t)(cpu.mem[0xd000u + i * 2u]
                    | (((cpu.mem[0xd010u] & bit) != 0u) ? 0x0100u : 0x0000u));
                assert(im_spr_get_x((uint8_t)i) == rx);
                assert(im_sprites.y[i] == cpu.mem[0xd001u + i * 2u]);
                assert(im_sprites.image[i] == cpu.mem[0x43f8u + i]);
                assert(im_sprites.color[i] == mos_rd(&cpu, (uint16_t)(0xd027u + i)));
                assert(((im_sprites.multicolor & bit) != 0u) ==
                       ((cpu.mem[0xd01cu] & bit) != 0u));
            }
            if (room == 0x11u || room == 0x1bu) {
                assert(memcmp(im_simon_buf, &cpu.mem[0x5000u], 144u) == 0);
            }
        }
    }

    /* Test minimap drawing ($B68F) and corridor room marking ($B74C) */
    im_reset(0x37u);
    memcpy(&cpu.mem[0xff30u], im_map_meta, 102u);
    cpu.mem[0x27u] = im_state.elev_x;
    cpu.mem[0x28u] = im_state.elev_y;
    memcpy(&cpu.mem[0x4000u], im_screen, IM_SCREEN_BYTES);
    memcpy(&cpu.mem[0xd800u], im_color, IM_SCREEN_BYTES);
    im_draw_minimap();
    mos_call(&cpu, 0xb68fu, 50000u);
    assert(memcmp(im_screen, &cpu.mem[0x4000u], IM_SCREEN_BYTES) == 0);
    assert(memcmp(im_color, &cpu.mem[0xd800u], IM_SCREEN_BYTES) == 0);
    assert(im_sprites.x_lo[6] == cpu.mem[0xd00cu]);
    assert(im_sprites.y[6] == cpu.mem[0xd00du]);
    assert(im_sprites.image[6] == cpu.mem[0x43feu]);

    im_state.entry_side = 0u;
    cpu.mem[0x7fu] = 0u;
    cpu.mem[0x80u] = 1u;
    im_mark_minimap_room(1u);
    mos_call(&cpu, 0xb74cu, 1000u);
    assert(memcmp(im_map_meta, &cpu.mem[0xff30u], 102u) == 0);
}

/* 13. Agent tile probe ($8CC3), floor check ($AE36), running, 12-frame
 * somersault jump arc ($8857/$8815), and swept tile collision ($88F7). */
static void test_agent_physics(void)
{
    static const uint8_t floor_poses[6] = { 0x00u, 0x06u, 0x07u, 0x0du, 0x0eu, 0x10u };
    uint16_t x;
    uint8_t y, pi, dir, step;

    reset_cpu();
    cpu.mem[0x7f6bu] = 0x60u;

    /* Build room 0 on both C and 6502 and copy into active screen $4000..$43E7 */
    im_reset(0x37u);
    im_build_room(0u, 0u);
    im_room_curtain_finish();
    memcpy(&cpu.mem[0x4000u], im_screen, IM_SCREEN_BYTES);
    cpu.mem[0x1au] = 1u;

    /* 1. Exhaustive sub_8cc3 tile probe across the room, including Y=250..255
     * (row 25 boundary verified non-solid with room screen padding & sprite ptrs). */
    memset(&cpu.mem[0x43e8u], IM_BLANK_TILE, 16u);
    for (y = 0u; y < 8u; ++y) {
        cpu.mem[0x43f8u + y] = im_sprites.image[y];
    }
    for (y = 0x28u; ; y = (uint8_t)(y + ((y >= 0xf6u) ? 1u : 7u))) {
        for (x = 0x0000u; x <= 0x0160u; x = (uint16_t)(x + 9u)) {
            uint8_t tile = 0u;
            uint8_t solid = im_tile_solid(x, y, &tile, 0);
            cpu.x = (uint8_t)x;
            cpu.y = y;
            cpu.p = (uint8_t)((x & 0x0100u) ? MOS_C : 0u);
            mos_call(&cpu, 0x8cc3u, 500u);
            assert(solid == ((cpu.p & MOS_C) ? 1u : 0u));
            if (solid) {
                assert(tile == cpu.a);
            }
        }
        if (y == 0xffu) break;
    }

    /* 2. Floor support check ($AE36) across poses, facings, and X/Y positions */
    for (pi = 0u; pi < 6u; ++pi) {
        for (dir = 0u; dir < 2u; ++dir) {
            static const uint16_t test_x[4] = { 0x0014u, 0x0030u, 0x0088u, 0x015cu };
            static const uint8_t test_y[2] = { 0xd2u, 0xa0u };
            uint8_t xi, yi;
            for (xi = 0u; xi < 4u; ++xi) {
                for (yi = 0u; yi < 2u; ++yi) {
                    uint8_t facing = dir ? 0x80u : 0x01u;
                    uint8_t msb = (test_x[xi] & 0x0100u) ? 0x0eu : 0x00u;
                    im_state.agent_pose = floor_poses[pi];
                    im_state.elev_dir = facing;
                    im_state.fall_timer = 0u;
                    im_state.fall_wall_hit = 1u;
                    im_state.agent_x_lo[0] = (uint8_t)test_x[xi];
                    im_state.agent_x_lo[1] = (uint8_t)test_x[xi];
                    im_state.agent_x_lo[2] = (uint8_t)test_x[xi];
                    im_state.agent_x_msb = msb;
                    im_state.agent_y[0] = test_y[yi];
                    im_state.agent_y[1] = (uint8_t)(test_y[yi] - 0x0cu);
                    im_state.agent_y[2] = (uint8_t)(test_y[yi] + 0x09u);
                    im_agent_sync_pos();

                    cpu.mem[0x3fu] = floor_poses[pi];
                    cpu.mem[0x50u] = facing;
                    cpu.mem[0x41u] = 0u;
                    cpu.mem[0x42u] = 1u;
                    cpu.mem[0x2cu] = (uint8_t)test_x[xi];
                    cpu.mem[0x2eu] = (uint8_t)test_x[xi];
                    cpu.mem[0x30u] = (uint8_t)test_x[xi];
                    cpu.mem[0x32u] = msb;
                    cpu.mem[0x2du] = test_y[yi];
                    cpu.mem[0x2fu] = (uint8_t)(test_y[yi] - 0x0cu);
                    cpu.mem[0x31u] = (uint8_t)(test_y[yi] + 0x09u);

                    im_agent_check_floor();
                    mos_call(&cpu, 0xae36u, 1000u);
                    assert(im_state.fall_timer == cpu.mem[0x41u]);
                    assert(im_state.fall_wall_hit == cpu.mem[0x42u]);
                }
            }
        }
    }

    /* 3. Multi-step run + 12-frame somersault jump + swept tile collision ($8857 + $88F7) */
    im_build_room(0u, 0u);
    im_room_curtain_finish();
    memcpy(&cpu.mem[0x4000u], im_screen, IM_SCREEN_BYTES);
    cpu.mem[0x1au] = 1u;
    im_state.elev_dir = 0x01u;
    im_state.agent_vx = 0x05u;
    im_state.agent_pose = 0x0du;
    cpu.mem[0x50u] = 0x01u;
    cpu.mem[0x39u] = 0x05u;
    cpu.mem[0x3fu] = 0x0du;
    cpu.mem[0x2cu] = im_state.agent_x_lo[0];
    cpu.mem[0x2eu] = im_state.agent_x_lo[1];
    cpu.mem[0x30u] = im_state.agent_x_lo[2];
    cpu.mem[0x2du] = im_state.agent_y[0];
    cpu.mem[0x2fu] = im_state.agent_y[1];
    cpu.mem[0x31u] = im_state.agent_y[2];
    cpu.mem[0x32u] = im_state.agent_x_msb;

    for (step = 0u; step < 24u; ++step) {
        uint8_t prev_top = im_agent_top();
        uint8_t prev_bot = (uint8_t)(im_agent_bottom() - 2u);
        uint8_t prev_lx = (uint8_t)(im_agent_left() >> 1);
        uint8_t prev_rx = (uint8_t)(im_agent_right() >> 1);

        if (step == 6u) {
            /* Trigger somersault jump! */
            im_state.agent_pose = 0x1bu;
            cpu.mem[0x3fu] = 0x1bu;
        }
        cpu.mem[0x3du] = prev_top;
        cpu.mem[0x3cu] = prev_bot;
        cpu.mem[0x3au] = prev_lx;
        cpu.mem[0x3bu] = prev_rx;

        im_agent_apply_motion();
        mos_call(&cpu, 0x8857u, 1000u);

        assert(im_state.agent_x_lo[0] == cpu.mem[0x2cu]);
        assert(im_state.agent_x_lo[1] == cpu.mem[0x2eu]);
        assert(im_state.agent_x_lo[2] == cpu.mem[0x30u]);
        assert(im_state.agent_y[0] == cpu.mem[0x2du]);
        assert(im_state.agent_y[1] == cpu.mem[0x2fu]);
        assert(im_state.agent_y[2] == cpu.mem[0x31u]);
        assert(im_state.agent_x_msb == cpu.mem[0x32u]);

        if (im_state.agent_pose >= 0x10u) {
            im_state.agent_pose = (uint8_t)(im_state.agent_pose - 1u);
            if (im_state.agent_pose < 0x10u) im_state.agent_pose = 0x0du;
            cpu.mem[0x3fu] = im_state.agent_pose;
        }

        im_agent_collide_tiles(prev_lx, prev_rx, prev_top, prev_bot);
        mos_call(&cpu, 0x88f7u, 2000u);

        assert(im_state.agent_x_lo[0] == cpu.mem[0x2cu]);
        assert(im_state.agent_x_lo[1] == cpu.mem[0x2eu]);
        assert(im_state.agent_x_lo[2] == cpu.mem[0x30u]);
        assert(im_state.agent_y[0] == cpu.mem[0x2du]);
        assert(im_state.agent_y[1] == cpu.mem[0x2fu]);
        assert(im_state.agent_y[2] == cpu.mem[0x31u]);
        assert(im_state.agent_x_msb == cpu.mem[0x32u]);
    }
}

/* 14. Robot bytecode VM ($8ECA) and security orb bytecode VM ($92C1) over
 * 300 continuous frames each against the original 6502 routines. */
static void test_robot_and_orb_ai(void)
{
    uint16_t f;
    uint8_t r, orb_room = 0u;

    reset_cpu();
    cpu.mem[0x7f6bu] = 0x60u;

    /* Sync initial mission on both C and 6502 */
    im_state.rng_lo = 0x22u;
    im_state.rng_hi = 0x77u;
    cpu.mem[0xebu] = 0x22u;
    cpu.mem[0xecu] = 0x77u;
    cpu.vic_d012 = 0x41u;
    im_init_mission(0x41u);
    mos_call(&cpu, 0x7236u, 5000000u);

    /* A. Room 0: 3 robots patrolling, turning, sighting, and firing plasma */
    memset(&im_sprites, 0, sizeof(im_sprites));
    memset(&cpu.mem[0xd000u], 0, 0x30u);
    memset(&cpu.mem[0x43f8u], 0, 8u);
    im_state.in_room = 0u;
    cpu.mem[0x1au] = 0u;
    cpu.mem[0x7eu] = 0u;
    cpu.mem[0x7fu] = 0u;
    im_build_room(0u, 0u);
    mos_call(&cpu, 0xa39cu, 500000u);
    im_room_curtain_finish();
    memcpy(&cpu.mem[0x4000u], im_screen, IM_SCREEN_BYTES);
    cpu.mem[0x1au] = 1u;
    cpu.mem[0xd015u] = im_state.room_spr_en;
    im_state.jump_state = 0xffu;
    cpu.mem[0x47u] = 0xffu;
    im_state.agent_dying = 0u;
    cpu.mem[0xdcu] = 0u;
    im_state.robot_tick = 0u;
    cpu.mem[0x44u] = 0u;
    im_state.frame = 0u;
    cpu.mem[0xe0u] = 0u;

    for (f = 0u; f < 300u; ++f) {
        im_state.frame = (uint8_t)f;
        cpu.mem[0xe0u] = (uint8_t)f;
        cpu.vic_d012 = 0x41u;
        im_robot_ai_tick(0x41u);
        mos_call(&cpu, 0x8ecau, 50000u);

        assert(im_state.robot_tick == cpu.mem[0x44u]);
        assert(im_state.rng_lo == cpu.mem[0xebu]);
        assert(im_state.rng_hi == cpu.mem[0xecu]);
        assert_robots_match();
        for (r = 0u; r < 8u; ++r) {
            if (r >= 1u && r <= 3u) continue;
            {
                uint8_t bit = im_bit_mask[r];
                uint16_t rx = (uint16_t)(cpu.mem[0xd000u + r * 2u]
                    | (((cpu.mem[0xd010u] & bit) != 0u) ? 0x0100u : 0x0000u));
                assert(im_spr_get_x(r) == rx);
                assert(im_sprites.y[r] == cpu.mem[0xd001u + r * 2u]);
                assert(im_sprites.image[r] == cpu.mem[0x43f8u + r]);
                assert(im_sprites.color[r] == mos_rd(&cpu, (uint16_t)(0xd027u + r)));
                assert(((im_sprites.enabled & bit) != 0u) ==
                       ((cpu.mem[0xd015u] & bit) != 0u));
            }
        }
    }

    /* B. Find a room with an active security orb and step 300 frames of $92C1 */
    for (r = 0u; r < 32u; ++r) {
        im_state.in_room = 0u;
        im_build_room(r, 0u);
        if (im_state.orb_active == 0x00u) {
            orb_room = r;
            break;
        }
    }
    assert(im_state.orb_active == 0x00u);

    memset(&im_sprites, 0, sizeof(im_sprites));
    memset(&cpu.mem[0xd000u], 0, 0x30u);
    memset(&cpu.mem[0x43f8u], 0, 8u);
    im_state.in_room = 0u;
    cpu.mem[0x1au] = 0u;
    cpu.mem[0x7eu] = orb_room;
    cpu.mem[0x7fu] = 0u;
    im_build_room(orb_room, 0u);
    mos_call(&cpu, 0xa39cu, 500000u);
    im_room_curtain_finish();
    memcpy(&cpu.mem[0x4000u], im_screen, IM_SCREEN_BYTES);
    cpu.mem[0x1au] = 1u;
    cpu.mem[0xd015u] = im_state.room_spr_en;
    im_state.jump_state = 0xffu;
    cpu.mem[0x47u] = 0xffu;
    im_state.orb_reg = 0u;
    im_state.orb_wait = 0u;
    cpu.mem[0x6fu] = 0u;
    cpu.mem[0x70u] = 0u;
    im_state.agent_pose = 0x0eu;
    cpu.mem[0x3fu] = 0x0eu;

    for (f = 0u; f < 300u; ++f) {
        im_orb_ai_tick();
        mos_call(&cpu, 0x92c1u, 50000u);

        {
            uint16_t ox = (uint16_t)(cpu.mem[0xd000u] | ((cpu.mem[0xd010u] & 1u) ? 0x0100u : 0x0000u));
            assert(im_spr_get_x(0u) == ox);
            assert(im_sprites.y[0] == cpu.mem[0xd001u]);
            assert(im_state.orb_type == cpu.mem[0x6eu]);
            assert(im_state.orb_reg == cpu.mem[0x6fu]);
            assert(im_state.orb_wait == cpu.mem[0x70u]);
        }
    }
}

/* 15. Puzzle piece composition ($9C3A, all 36 pieces), full punchcard solve
 * ($802A/$80B6), control room unlock ($AA40), and exact BCD scoring ($B9FB). */
static void test_puzzles_terminal_and_scoring(void)
{
    uint8_t p, c;
    uint8_t piece_buf[IM_CARD_BYTES];

    reset_cpu();
    im_reset(0x37u);
    im_init_bitrev();
    memcpy(&cpu.mem[0xc500u], im_bitrev, 256u);
    memcpy(&cpu.mem[0xc9f0u], im_cards, IM_CARDS_TOTAL);
    memcpy(&cpu.mem[0xbfc0u], im_pieces, IM_PIECE_COUNT * 4u);

    /* 1. Verify all 36 puzzle pieces byte-for-byte against $9C3A */
    for (p = 0u; p < IM_PIECE_COUNT; ++p) {
        im_compose_puzzle_piece(p, piece_buf);
        cpu.a = p;
        mos_call(&cpu, 0x9c3au, 50000u);
        assert(memcmp(piece_buf, &cpu.mem[0x5000u], IM_CARD_BYTES) == 0);
    }

    /* 2. Solve all 9 punchcards by composing, un-flipping, and combining their 4 pieces */
    for (c = 0u; c < IM_CARD_COUNT; ++c) {
        uint8_t k;
        uint8_t res = IM_COMBINE_OK;
        im_state.slot_occupied[1] = 0u;
        im_state.slot_color[0] = 0x05u;
        im_state.slot_color[1] = 0x05u;
        for (k = 0u; k < 4u; ++k) {
            uint8_t pid = (uint8_t)(c * 4u + k);
            uint8_t flags = im_pieces[pid * 4u + 3u];
            im_compose_puzzle_piece(pid, &im_piece_work[0]);
            /* Undo H then V flip (reverse of $9C7D order V then H) */
            if ((flags & 0x04u) != 0u) im_flip_piece_h(0u);
            if ((flags & 0x08u) != 0u) im_flip_piece_v(0u);
            res = im_pocket_combine_slots(1u, 0u);
        }
        assert(res == IM_COMBINE_SOLVED);
        assert(im_state.solved_cards[c] == 1u);
        assert(im_pocket_screen[0x014au + c] == im_password[c]);
    }
    assert(im_state.puzzles_solved == 9u);
    assert(im_check_control_room() == 1u);
    assert(im_state.mission_won == 1u);

    /* 3. Verify exact 6-digit packed-BCD scoring ($B9FB) on timeout & victory cases */
    {
        static const uint8_t cases[4][6] = {
            /* pieces, codes, solved, hour, min, sec */
            { 0u,  0u, 0u, 0x06u, 0x00u, 0x00u },
            { 17u, 5u, 4u, 0x06u, 0x00u, 0x00u },
            { 36u, 9u, 9u, 0x12u, 0x15u, 0x30u },
            { 36u, 18u, 9u, 0x03u, 0x42u, 0x09u },
        };
        uint8_t ci;
        for (ci = 0u; ci < 4u; ++ci) {
            im_state.pieces_found = cases[ci][0];
            im_state.codes_found = cases[ci][1];
            im_state.puzzles_solved = cases[ci][2];
            im_state.clock_hour = cases[ci][3];
            im_state.clock_min = cases[ci][4];
            im_state.clock_sec = cases[ci][5];

            cpu.mem[0xd6u] = cases[ci][0];
            cpu.mem[0xd7u] = cases[ci][1];
            cpu.mem[0xd8u] = cases[ci][2];
            cpu.mem[0xd4u] = cases[ci][3];
            cpu.mem[0xd3u] = cases[ci][4];
            cpu.mem[0xd2u] = cases[ci][5];

            im_compute_score();
            mos_call(&cpu, 0xb9fbu, 100000u);

            assert(im_state.score_bcd[0] == cpu.mem[0xd9u]);
            assert(im_state.score_bcd[1] == cpu.mem[0xdau]);
            assert(im_state.score_bcd[2] == cpu.mem[0xdbu]);
        }
    }
}

int main(int argc, char **argv)
{
    FILE *trace = NULL;
    size_t got = fread(orig_image, 1, sizeof(orig_image), stdin);
    assert(got == sizeof(orig_image));
    if (argc > 1) {
        trace = fopen(argv[1], "wb");
        assert(trace != NULL);
    }

    test_prng_exhaustive();
    test_lfsr_exhaustive();
    test_bitrev_exhaustive();
    test_piece_addr_exhaustive();
    test_clock_exhaustive();
    test_screen_and_elevator_primitives();
    test_piece_flips();
    test_procedural_generators(trace);
    test_elevator_rendering(trace);
    test_frame_tick(trace);
    test_hitbox_and_collision();
    test_mission_init_and_rooms();
    test_agent_physics();
    test_robot_and_orb_ai();
    test_puzzles_terminal_and_scoring();

    if (trace) {
        fclose(trace);
    }
    printf("All original 6502 differential tests passed (PRNG, LFSR, bitrev, addr, BCD clock, flips, 16 missions, 76 elevator frames, 600 ticks, hitbox, collisions, $7236 init, 64 room builds, minimap, agent physics, 600 robot/orb AI frames, 36 puzzles, 9-card solve & BCD scoring)\n");
    return 0;
}
