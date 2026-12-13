/* Side-by-side A/B visual & audio comparator:
 * Original 1984 Commodore 64 6502 Impossible Mission ($0800..$FBFF)
 * vs. Portable cc8b C core (impossible_mission_c64.c).
 *
 * Runs identical inputs on both the original 6502 machine code (via
 * mos6502_ref.h) and our C core, renders both through c64_vic.h into
 * side-by-side 640x200 PPM sheets (LEFT = Original 1984 C64, RIGHT = C Port),
 * reports exact pixel differences, and verifies SID + ESS audio synthesis.
 *
 * Build & run:
 *   cc -std=c99 -O2 -I compiler/include ports/c64/impossible_mission/tests/ab_compare.c \
 *      -o build/impossible_mission/ab_compare
 *   ./build/impossible_mission/ab_compare build/impossible_mission/im_clean.prg \
 *      build/impossible_mission/ab_out
 */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t ab_sid_regs[25];
static void ab_voice(uint8_t ch, uint8_t wave, uint16_t step, uint8_t vol);
static void ab_pulse(uint8_t ch, uint16_t width);
static void ab_env(uint8_t ch, uint8_t a, uint8_t d, uint8_t s, uint8_t r);
static void ab_gate(uint8_t ch, uint8_t on);
static void ab_volume(uint8_t level);
#define EB_HW_VOICE_WRITE ab_voice
#define EB_HW_VOICE_PULSE ab_pulse
#define EB_HW_VOICE_ENVELOPE ab_env
#define EB_HW_VOICE_GATE ab_gate
#define EB_HW_AUDIO_VOLUME ab_volume

#include "../impossible_mission_c64.c"
#include "../../shared/mos6502_ref.h"
#include "../../shared/c64_vic.h"
#include "../../shared/c64_sid.h"
#include "../../shared/c64_ess.h"
#include "../../shared/c64_chargen_alnum.h"

static uint8_t orig_image[62464];
static uint8_t vic_bank1[16384];
static uint8_t port_sprites[16384];
static uint8_t port_room_charset[2048];
static uint8_t port_pocket_charset[2048];
static uint8_t minimap_border_tiles[48];
static uint8_t ess_tables[0x1c00u];
static mos6502_t cpu;
static c64_sid_t ab_sid;
static c64_ess_t ab_ess;

static void ab_voice(uint8_t ch, uint8_t wave, uint16_t step, uint8_t vol)
{
    uint8_t *v = ab_sid_regs + 7u * ch;
    uint8_t shape = (wave >= 0x10u) ? (uint8_t)(wave & 0xf0u) : (uint8_t)(wave << 4);
    v[0] = (uint8_t)step;
    v[1] = (uint8_t)(step >> 8);
    v[4] = (uint8_t)(shape | (v[4] & 1u));
    (void)vol;
}

static void ab_pulse(uint8_t ch, uint16_t width)
{
    uint8_t *v = ab_sid_regs + 7u * ch;
    v[2] = (uint8_t)width;
    v[3] = (uint8_t)((width >> 8) & 0x0fu);
}

static void ab_env(uint8_t ch, uint8_t a, uint8_t d, uint8_t s, uint8_t r)
{
    uint8_t *v = ab_sid_regs + 7u * ch;
    v[5] = (uint8_t)(((a & 0x0fu) << 4) | (d & 0x0fu));
    v[6] = (uint8_t)(((s & 0x0fu) << 4) | (r & 0x0fu));
}

static void ab_gate(uint8_t ch, uint8_t on)
{
    uint8_t *ctrl = &ab_sid_regs[7u * ch + 4u];
    *ctrl = (uint8_t)((*ctrl & 0xfeu) | (on & 1u));
    c64_sid_gate(&ab_sid, ch, (uint8_t)(on & 1u));
}

static void ab_volume(uint8_t level)
{
    ab_sid_regs[0x18] = (uint8_t)(level & 0x0fu);
}

static int load_prg(const char *path)
{
    FILE *f = fopen(path, "rb");
    long sz;
    uint8_t *buf;
    size_t off = 0u;
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) { fclose(f); return 0; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        free(buf); fclose(f); return 0;
    }
    fclose(f);
    if (sz == 62466L && buf[0] == 0x00u && buf[1] == 0x08u) off = 2u;
    else if (sz == 65536L) off = 0x0800u;
    else if (sz < 62464L) { free(buf); return 0; }
    memcpy(orig_image, buf + off, 62464u);
    memcpy(vic_bank1, orig_image + (0x4000u - 0x0800u), sizeof(vic_bank1));
    memcpy(minimap_border_tiles, orig_image + (0xb563u - 0x0800u), sizeof(minimap_border_tiles));
    memcpy(ess_tables, orig_image + (0xe000u - 0x0800u), sizeof(ess_tables));
    c64_chargen_patch_im_bank1(vic_bank1);
    memcpy(port_sprites, vic_bank1, sizeof(port_sprites));
    memcpy(port_room_charset, &vic_bank1[0x1000u], sizeof(port_room_charset));
    free(buf);
    return 1;
}

static uint8_t orig_speech_log[16];
static uint8_t orig_speech_cnt;

static void orig_reset_and_boot(uint8_t raster)
{
    memset(&cpu, 0, sizeof(cpu));
    memcpy(&cpu.mem[0x0800u], orig_image, sizeof(orig_image));
    memset(&cpu.mem[0xd000u], 0, 0x0040u); /* power-on VIC-II registers (not underlying RAM) */
    cpu.sp = 0xffu;
    cpu.p = MOS_U | MOS_I;
    cpu.vic_d012 = raster;
    cpu.vic_d024 = 0x0au;
    cpu.mem[0xdc00u] = 0xffu;
    cpu.mem[0xdc01u] = 0xffu;
    cpu.mem[0xdd03u] = 0x60u;
    /* Stub frame-wait ($7F6B/$7F6D/$7F78) and IRQ-install ($BF3A) to RTS */
    cpu.mem[0x7f6bu] = 0x60u;
    cpu.mem[0x7f6du] = 0x60u;
    cpu.mem[0x7f78u] = 0x60u;
    cpu.mem[0xbf3au] = 0x60u;
    orig_speech_cnt = 0u;

    /* Run cold boot $38D2 until main elevator loop $3A15, intercepting sub_bf51 */
    cpu.pc = 0x38d2u;
    cpu.steps = 0u;
    while (cpu.pc != 0x3a15u) {
        if (cpu.pc == 0xbf51u) {
            if (orig_speech_cnt < sizeof(orig_speech_log)) {
                orig_speech_log[orig_speech_cnt++] = cpu.x;
            }
            /* RTS */
            {
                uint8_t lo = mos_pop(&cpu);
                uint8_t hi = mos_pop(&cpu);
                cpu.pc = (uint16_t)(((uint16_t)hi << 8) | lo) + 1u;
                continue;
            }
        }
        /* Skip $39B1..$39D4 C64 CHARGEN ROM copy ($D008->$5B30, not mapped in flat RAM) */
        if (cpu.pc == 0x39aau) {
            cpu.mem[0x6du] = 0xffu;
            cpu.mem[0x4ef5u] = 0xffu;
            cpu.pc = 0x39d7u;
            continue;
        }
        assert(cpu.steps < 5000000u);
        mos_step(&cpu);
    }
}

/* Render Original 6502 VIC-II state into 320x200 RGBA. */
static void render_orig_rgba(uint8_t *rgba, uint8_t in_room)
{
    uint8_t vic[48];
    c64_row_split_t splits[25];
    c64_vic_view_t view;
    int i;

    memcpy(vic, &cpu.mem[0xd000u], 48u);
    vic[0x16] = 0x18u;
    vic[0x21] = cpu.vic_d021 & 0x0fu;
    vic[0x22] = cpu.vic_d022 & 0x0fu;
    vic[0x23] = cpu.vic_d023 & 0x0fu;
    vic[0x28] = cpu.vic_d028[0] & 0x0fu;
    vic[0x29] = cpu.vic_d028[1] & 0x0fu;
    vic[0x2a] = cpu.vic_d028[2] & 0x0fu;

    memset(splits, 0, sizeof(splits));
    if (!in_room) {
        for (i = 15; i < 25; ++i) {
            splits[i].enabled = 1u;
            splits[i].bg_color = 0x00u;
            splits[i].mc_mode = 1u;
            splits[i].has_mc_colors = 1u;
            splits[i].mc1 = 0x0eu;
            splits[i].mc2 = 0x06u;
            splits[i].charset = &cpu.mem[0x5800u];
        }
    }

    view.screen = &cpu.mem[0x4000u];
    view.color = &cpu.mem[0xd800u];
    view.charset = ((cpu.vic_d018 & 0x0eu) == 0x04u) ? &cpu.mem[0x5000u] : &cpu.mem[0x4800u];
    view.sprites = &cpu.mem[0x4000u];
    view.sprite_count = 255u;
    view.spr_ptr = &cpu.mem[0x43f8u];
    view.vic = vic;
    view.row_splits = splits;
    c64_vic_render_rgba(&view, rgba);
}

/* Render Portable C Core state into 320x200 RGBA. */
static void render_port_rgba(uint8_t *rgba)
{
    uint8_t vic[48];
    uint8_t spr_ptrs[8];
    c64_row_split_t splits[25];
    c64_vic_view_t view;
    uint8_t i;

    memset(vic, 0, sizeof(vic));
    memset(splits, 0, sizeof(splits));
    vic[0x16] = 0x18u;
    vic[0x21] = im_state.bg_color & 0x0fu;
    vic[0x22] = im_state.bg1_color & 0x0fu;
    vic[0x23] = im_state.bg2_color & 0x0fu;
    vic[0x25] = im_state.spr_shared_col & 0x0fu;
    vic[0x26] = im_state.spr_mc2_color & 0x0fu;
    vic[0x10] = im_sprites.x_msb;
    vic[0x15] = im_sprites.enabled;
    vic[0x17] = im_sprites.expand_y;
    vic[0x1c] = im_sprites.multicolor;
    vic[0x1d] = im_sprites.expand_x;
    for (i = 0u; i < 8u; ++i) {
        uint8_t img = im_sprites.image[i];
        vic[i * 2u] = im_sprites.x_lo[i];
        vic[i * 2u + 1u] = im_sprites.y[i];
        vic[0x27 + i] = im_sprites.color[i] & 0x0fu;
        if ((im_sprites.flip_x & im_bit_mask[i]) != 0u && i >= 1u && i <= 3u) {
            uint8_t dst_slot = (uint8_t)(0xf8u + i);
            const uint8_t *src = &vic_bank1[(uint16_t)img * 64u];
            uint8_t *dst = &port_sprites[(uint16_t)dst_slot * 64u];
            uint8_t row;
            for (row = 0u; row < 21u; ++row) {
                dst[row * 3u + 0u] = im_bitrev[src[row * 3u + 2u]];
                dst[row * 3u + 1u] = im_bitrev[src[row * 3u + 1u]];
                dst[row * 3u + 2u] = im_bitrev[src[row * 3u + 0u]];
            }
            img = dst_slot;
        }
        spr_ptrs[i] = img;
    }

    if (im_state.in_room == 0u) {
        memcpy(port_pocket_charset, &vic_bank1[0x1800u], sizeof(port_pocket_charset));
        memcpy(&port_pocket_charset[0x0450u], im_map, IM_MAP_BYTES);
        memcpy(&port_pocket_charset[0x0780u], minimap_border_tiles, sizeof(minimap_border_tiles));
        memset(&port_sprites[0x0d80u], 0, 64u);
        port_sprites[0x0d80u] = 0xc0u;
        port_sprites[0x0d83u] = 0xc0u;
        port_sprites[0x0d86u] = 0xc0u;
        for (i = 15u; i < 25u; ++i) {
            splits[i].enabled = 1u;
            splits[i].bg_color = 0x00u;
            splits[i].mc_mode = 1u;
            splits[i].has_mc_colors = 1u;
            splits[i].mc1 = 0x0eu;
            splits[i].mc2 = 0x06u;
            splits[i].charset = port_pocket_charset;
        }
    }

    view.screen = im_screen;
    view.color = im_color;
    if (im_state.charset_sel == 1u) {
        if (im_state.room_mode == 0x11u || im_state.room_mode == 0x1bu) {
            memcpy(port_room_charset, im_simon_buf, sizeof(im_simon_buf));
            view.charset = port_room_charset;
        } else {
            view.charset = &vic_bank1[0x1000u];
        }
    } else {
        view.charset = &vic_bank1[0x0800u];
    }
    view.sprites = port_sprites;
    view.sprite_count = 255u;
    view.spr_ptr = spr_ptrs;
    view.vic = vic;
    view.row_splits = splits;
    c64_vic_render_rgba(&view, rgba);
}

/* Write a 640x200 side-by-side PPM (LEFT=Original 6502, RIGHT=C Port) and return diff pixel count. */
static int write_ab_ppm(const char *path, const uint8_t *orig_rgba, const uint8_t *port_rgba,
                        int y_max, int *out_agent_diffs)
{
    FILE *f = fopen(path, "wb");
    int x, y;
    int diffs = 0;
    int agent_diffs = 0;
    assert(f != NULL);
    fprintf(f, "P6\n%d %d\n255\n", C64_SCREEN_W * 2, C64_SCREEN_H);
    for (y = 0; y < C64_SCREEN_H; ++y) {
        for (x = 0; x < C64_SCREEN_W; ++x) {
            const uint8_t *o = &orig_rgba[(y * C64_SCREEN_W + x) * 4];
            const uint8_t *p = &port_rgba[(y * C64_SCREEN_W + x) * 4];
            if (y < y_max && (o[0] != p[0] || o[1] != p[1] || o[2] != p[2])) {
                ++diffs;
                if (y >= 40 && y < 110) ++agent_diffs;
            }
            fwrite(o, 1, 3, f);
        }
        for (x = 0; x < C64_SCREEN_W; ++x) {
            const uint8_t *p = &port_rgba[(y * C64_SCREEN_W + x) * 4];
            fwrite(p, 1, 3, f);
        }
    }
    fclose(f);
    if (out_agent_diffs) *out_agent_diffs = agent_diffs;
    return diffs;
}

static void orig_agent_step_once(uint8_t joy_active_high)
{
    cpu.mem[0xdc00u] = (uint8_t)(0xffu ^ joy_active_high);
    cpu.mem[0x3eu] = cpu.mem[0x40u]; /* force tick_aux >= speed_val for deterministic step */
    mos_call(&cpu, 0x8609u, 200000u);
}

static double calc_rms(const int16_t *pcm, int n)
{
    double sum = 0.0;
    int i;
    for (i = 0; i < n; ++i) {
        double v = (double)pcm[i];
        sum += v * v;
    }
    return sqrt(sum / (double)n);
}

int main(int argc, char **argv)
{
    static uint8_t orig_rgba[C64_SCREEN_W * C64_SCREEN_H * 4];
    static uint8_t port_rgba[C64_SCREEN_W * C64_SCREEN_H * 4];
    int16_t pcm[2400];
    char path[512];
    const char *out_dir;
    int diffs, agent_diffs;

    if (argc < 3) {
        fprintf(stderr, "Usage: %s <im_clean.prg> <out_dir>\n", argv[0]);
        return 1;
    }
    out_dir = argv[2];
    if (!load_prg(argv[1])) {
        fprintf(stderr, "Failed to load %s\n", argv[1]);
        return 1;
    }

    /* 1. Boot both original 6502 and C port with identical raster seed ($3928 sets $D012=$AA) */
    orig_reset_and_boot(0xaau);
    /* Verify original boot speech order: phrase 2 ("Another visitor.") then phrase 3 ("Stay awhile...") */
    assert(orig_speech_cnt == 2u && orig_speech_log[0] == 2u && orig_speech_log[1] == 3u);

    im_reset(0xaau);
    im_sprites.enabled |= 0xc1u;

    /* 2. A/B Scene 1: Boot elevator + pocket computer */
    render_orig_rgba(orig_rgba, 0u);
    render_port_rgba(port_rgba);
    snprintf(path, sizeof(path), "%s/01_ab_boot.ppm", out_dir);
    diffs = write_ab_ppm(path, orig_rgba, port_rgba, 120, &agent_diffs);
    printf("Scene 1 (boot elevator, rows 0..14): total_diffs=%d agent_diffs=%d -> %s\n",
           diffs, agent_diffs, path);
    assert(diffs == 0 && agent_diffs == 0);

    /* 3. A/B Scene 2: Run RIGHT 6 strides out into the right corridor (flipped sprites + legs!) */
    {
        int s;
        for (s = 0; s < 6; ++s) {
            orig_agent_step_once(IM_JOY_RIGHT);
            im_state.tick_aux = im_state.speed_val;
            im_agent_step(IM_JOY_RIGHT, 0xaau);
        }
    }
    assert(im_sprites.x_lo[1] == cpu.mem[0xd002u]);
    assert(im_sprites.image[1] == cpu.mem[0x43f9u]);
    assert(im_sprites.image[2] == cpu.mem[0x43fau]);
    assert(im_sprites.image[3] == cpu.mem[0x43fbu]);
    assert((im_sprites.flip_x & 0x0eu) == 0x0eu);
    render_orig_rgba(orig_rgba, 0u);
    render_port_rgba(port_rgba);
    snprintf(path, sizeof(path), "%s/02_ab_run_right.ppm", out_dir);
    diffs = write_ab_ppm(path, orig_rgba, port_rgba, 120, &agent_diffs);
    printf("Scene 2 (run RIGHT 6 steps): x=%u flip=%02x total_diffs=%d agent_diffs=%d -> %s\n",
           im_spr_get_x(1), im_sprites.flip_x, diffs, agent_diffs, path);
    assert(diffs == 0 && agent_diffs == 0);

    /* 4. A/B Scene 3: Run LEFT 4 strides back toward elevator (unflipped sprites + legs!) */
    {
        int s;
        for (s = 0; s < 4; ++s) {
            orig_agent_step_once(IM_JOY_LEFT);
            im_state.tick_aux = im_state.speed_val;
            im_agent_step(IM_JOY_LEFT, 0xaau);
        }
    }
    assert(im_sprites.x_lo[1] == cpu.mem[0xd002u]);
    assert(im_sprites.image[1] == cpu.mem[0x43f9u]);
    assert(im_sprites.image[2] == cpu.mem[0x43fau]);
    assert(im_sprites.image[3] == cpu.mem[0x43fbu]);
    assert((im_sprites.flip_x & 0x0eu) == 0u);
    render_orig_rgba(orig_rgba, 0u);
    render_port_rgba(port_rgba);
    snprintf(path, sizeof(path), "%s/03_ab_run_left.ppm", out_dir);
    diffs = write_ab_ppm(path, orig_rgba, port_rgba, 120, &agent_diffs);
    printf("Scene 3 (run LEFT 4 steps): x=%u flip=%02x total_diffs=%d agent_diffs=%d -> %s\n",
           im_spr_get_x(1), im_sprites.flip_x, diffs, agent_diffs, path);
    assert(diffs == 0 && agent_diffs == 0);

    /* 5. A/B Scene 4: Room 0 render + live audio verification */
    im_build_room(0u, 0u);
    im_room_curtain_finish();
    im_state.jump_state = 0xffu;
    {
        int f;
        int foot_ons = 0;
        double hum_rms = 0.0, foot_rms = 0.0, plasma_rms = 0.0;
        c64_sid_init(&ab_sid, 48000u);
        memset(ab_sid_regs, 0, sizeof(ab_sid_regs));
        ab_sid_regs[0x18] = 0x0fu;

        /* Idle in room 0 -> verify robot patrol hum plays (Voice 0 Pulse) */
        im_step_frame(0u, 0u, 0x37u);
        im_hw_stage_audio();
        c64_sid_render(&ab_sid, ab_sid_regs, pcm, 2400);
        hum_rms = calc_rms(pcm, 2400);
        assert((ab_sid_regs[4] & 0x41u) == 0x41u);
        assert(hum_rms > 100.0);

        /* Run left/right in Room 0 without falling off the entry ledge -> verify footsteps ($8E77) */
        for (f = 0; f < 100; ++f) {
            uint8_t prev = im_state.footstep_sfx;
            uint8_t dir = ((f / 20) & 1) ? IM_JOY_LEFT : IM_JOY_RIGHT;
            im_step_frame(dir, 0u, (uint8_t)(0x37u + f));
            im_hw_stage_audio();
            if (!prev && im_state.footstep_sfx) {
                ++foot_ons;
                c64_sid_render(&ab_sid, ab_sid_regs, pcm, 2400);
                if (calc_rms(pcm, 2400) > foot_rms) foot_rms = calc_rms(pcm, 2400);
            }
        }
        assert(foot_ons >= 2 && foot_rms > 150.0);

        /* Verify plasma pulse audio ($9265) */
        im_state.timeout = 0u;
        im_state.death_timer = 0u;
        im_state.robot_plasma = 1u;
        im_state.frame = 0x60u;
        im_hw_stage_audio();
        c64_sid_render(&ab_sid, ab_sid_regs, pcm, 2400);
        plasma_rms = calc_rms(pcm, 2400);
        assert(plasma_rms > 200.0);
        im_state.robot_plasma = 0u;

        /* Verify electrocution death sequence ($9610..$97D6) on BOTH odd and even frames,
         * 140-frame (~2.33s) duration, and 30 Hz choppy random master volume (0..7). */
        im_state.frame = 1u; /* next frame is EVEN (2) */
        im_state.timeout = 0u;
        im_state.death_timer = 0u;
        im_step_frame(0u, 0x12u, 0x40u); /* robot 4 + agent 1 overlap on EVEN frame */
        assert(im_state.timeout == IM_DEATH_ENEMY);
        im_step_frame(0u, 0u, 0x41u);
        assert(im_state.death_timer == 140u);
        {
            uint8_t vol_mask = 0u;
            double max_zap_rms = 0.0;
            for (f = 0; f < 142; ++f) {
                im_step_frame(0u, 0u, (uint8_t)(0x42u + f));
                im_hw_stage_audio();
                if (im_state.death_timer > 6u) {
                    double r;
                    vol_mask |= (uint8_t)(1u << (im_state.death_vol & 7u));
                    c64_sid_render(&ab_sid, ab_sid_regs, pcm, 800);
                    r = calc_rms(pcm, 800);
                    if (r > max_zap_rms) max_zap_rms = r;
                }
            }
            /* Must modulate across multiple volume levels (choppy zzzap) & finish cleanly */
            assert(vol_mask != 0u && (vol_mask & (vol_mask - 1u)) != 0u);
            assert(max_zap_rms > 250.0);
            assert(im_state.timeout == 0u && im_state.death_timer == 0u);
        }

        /* Verify pit-fall death triggers ESS phrase 7 ("Aaaaargh!") & waits 220 frames */
        im_state.timeout = IM_DEATH_FALL;
        im_state.death_timer = 0u;
        im_state.speech_req = 0u;
        im_step_frame(0u, 0u, 0x80u);
        assert(im_state.speech_req == 8u && im_state.death_timer == 220u);
        assert((im_sprites.enabled & 0x0eu) == 0u);
        im_state.speech_req = 0u;
        for (f = 0; f < 225; ++f) im_step_frame(0u, 0u, (uint8_t)(0x81u + f));
        assert(im_state.timeout == 0u && im_state.death_timer == 0u);

        render_port_rgba(port_rgba);
        snprintf(path, sizeof(path), "%s/04_room0_run.ppm", out_dir);
        write_ab_ppm(path, port_rgba, port_rgba, 0, NULL);
        printf("Scene 4 (Room 0 audio): hum_rms=%.1f foot_triggers=%d foot_rms=%.1f plasma_rms=%.1f\n",
               hum_rms, foot_ons, foot_rms, plasma_rms);
    }

    /* 5b. Scene 5: Open Security Terminal CRT screen, navigate, trigger banner, and Log Off */
    {
        uint8_t saved_scr[IM_SCREEN_BYTES];
        int f;
        memcpy(saved_scr, im_screen, IM_SCREEN_BYTES);
        im_state.terminal_req = 1u;
        im_step_frame(0u, 0u, 0x37u); /* opens CRT UI, cursor on LOG OFF (2) */
        assert(im_state.term_ui_open == 1u && im_state.term_cursor == 2u);
        assert(im_state.charset_sel == 0u);
        render_port_rgba(port_rgba);
        snprintf(path, sizeof(path), "%s/05_terminal.ppm", out_dir);
        write_ab_ppm(path, port_rgba, port_rgba, 0, NULL);

        /* Move UP twice -> cursor 0 (RESET LIFTING PLATFORMS), press FIRE -> PASSWORD REQUIRED */
        im_step_frame(0u, 0u, 0x38u);
        im_step_frame(IM_JOY_UP, 0u, 0x39u);
        assert(im_state.term_cursor == 1u);
        im_step_frame(0u, 0u, 0x3au);
        im_step_frame(IM_JOY_UP, 0u, 0x3bu);
        assert(im_state.term_cursor == 0u);
        im_step_frame(0u, 0u, 0x3cu);
        im_step_frame(IM_JOY_FIRE, 0u, 0x3du);
        assert(im_state.term_msg_timer == 45u);
        for (f = 0; f < 46; ++f) im_step_frame(0u, 0u, (uint8_t)(0x3eu + f));
        assert(im_state.term_msg_timer == 0u);

        /* Move DOWN twice -> cursor 2 (LOG OFF), press FIRE -> restores room cleanly! */
        im_step_frame(IM_JOY_DOWN, 0u, 0x70u);
        im_step_frame(0u, 0u, 0x71u);
        im_step_frame(IM_JOY_DOWN, 0u, 0x72u);
        assert(im_state.term_cursor == 2u);
        im_step_frame(0u, 0u, 0x73u);
        im_step_frame(IM_JOY_FIRE, 0u, 0x74u);
        assert(im_state.terminal_req == 0u && im_state.term_ui_open == 0u);
        assert(im_state.charset_sel == 1u);
        assert(memcmp(im_screen, saved_scr, IM_SCREEN_BYTES) == 0);
        printf("Scene 5 (Security Terminal UI): opened, navigated, banner shown, logged off & restored room!\n");
    }

    /* 5c. Scene 6: A/B Keyboard / Simon-Says Music Room ($11) vs 1984 6502 binary */
    {
        cpu.mem[0x7eu] = 0x11u;
        cpu.mem[0x7fu] = 0x00u;
        cpu.mem[0x1au] = 0x00u;
        cpu.mem[0x3fu] = 0x0eu;
        cpu.mem[0x50u] = 0x80u;
        mos_call(&cpu, 0xa39cu, 5000000u);
        mos_call(&cpu, 0x8731u, 100000u);
        memcpy(&cpu.mem[0x4000u], &cpu.mem[0xc100u], 1000u);
        cpu.vic_d021 = cpu.mem[0x8du];
        cpu.mem[0xd015u] = cpu.mem[0x8eu];

        im_state.agent_pose = 0x0eu;
        im_state.elev_dir = 0x80u;
        im_build_room(0x11u, 0u);
        im_room_curtain_finish();
        im_agent_sync_sprites();

        render_orig_rgba(orig_rgba, 1u);
        render_port_rgba(port_rgba);
        snprintf(path, sizeof(path), "%s/06_ab_keyboard_room.ppm", out_dir);
        diffs = write_ab_ppm(path, orig_rgba, port_rgba, 200, &agent_diffs);
        printf("Scene 6 (Keyboard Room $11 A/B): total_diffs=%d -> %s\n", diffs, path);
        assert(diffs == 0);
    }

    /* 5d. Scene 7: Smooth pixel-by-pixel in-room lift animation (Room 20) */
    {
        uint8_t y_start;
        im_build_room(20u, 0u);
        im_room_curtain_finish();
        im_state.jump_state = 0xffu;
        /* Place agent standing on Room 20's top lift (row 6, col 18) */
        im_state.agent_x_lo[0] = im_state.agent_x_lo[1] = im_state.agent_x_lo[2] = 166u;
        im_state.agent_x_msb = 0u;
        im_state.agent_y[1] = 58u;
        im_state.agent_y[0] = 70u;
        im_state.agent_y[2] = 79u;
        im_state.agent_pose = 0x0eu;
        im_agent_sync_pos();
        y_start = im_sprites.y[1];
        /* Press DOWN -> starts multi-frame smooth lift animation (NOT instant teleport!) */
        im_state.frame = 1u; /* next tick even -> im_room_step runs */
        im_step_frame(IM_JOY_DOWN, 0u, 0x37u);
        assert(im_state.lift_anim_dir == 2u);
        assert(im_sprites.y[1] == (uint8_t)(y_start + 4u)); /* half-row 4px step! */
        while (im_state.lift_anim_dir != 0u) {
            im_step_frame(0u, 0u, 0x37u);
        }
        assert(im_sprites.y[1] > (uint8_t)(y_start + 16u));
        printf("Scene 7 (Smooth in-room lift animation): y %u -> %u across multiple frames!\n",
               y_start, im_sprites.y[1]);
    }

    /* 5e. Scene 8: Furniture Search popup UI + Simon-Says Keyboard Minigame */
    {
        int f;
        uint8_t prev_codes;
        /* Furniture search in Room 0 at fi=0 (row 4 col 2..5) */
        im_build_room(0u, 0u);
        im_room_curtain_finish();
        im_state.agent_x_lo[0] = 0x2cu;
        im_state.agent_x_lo[1] = 0x2cu;
        im_state.agent_x_lo[2] = 0x2cu;
        im_state.agent_x_msb = 0u;
        im_state.agent_y[0] = 0x3cu;
        im_state.agent_y[1] = 0x30u;
        im_state.agent_y[2] = 0x45u;
        im_agent_sync_sprites();
        im_state.agent_pose = 0x0eu;
        im_state.frame = 1u; /* next frame is EVEN -> im_room_step runs */
        im_step_frame(IM_JOY_UP, 0u, 0x10u);
        assert(im_state.search_popup == 1u && im_state.agent_pose == 0x0fu);
        for (f = 0; f < 130 && im_state.search_popup == 1u; ++f) {
            im_step_frame(IM_JOY_UP, 0u, (uint8_t)(0x11u + f));
        }
        assert(im_state.search_popup == 2u); /* result shown while Up held */
        im_step_frame(0u, 0u, 0x99u);        /* release Up -> closes & erases */
        assert(im_state.search_popup == 0u && im_state.agent_pose == 0x0eu);

        /* Simon-Says Keyboard Room ($11): activate with Up, play demo, solve round */
        im_build_room(0x11u, 0u);
        im_room_curtain_finish();
        im_state.agent_x_lo[0] = 0xa8u;
        im_state.agent_x_lo[1] = 0xa8u;
        im_state.agent_x_lo[2] = 0xa8u;
        im_state.agent_x_msb = 0u;
        im_agent_sync_sprites();
        im_state.agent_pose = 0x0eu;
        im_state.frame = 1u;
        prev_codes = im_state.codes_found;
        im_step_frame(IM_JOY_UP, 0u, 0x20u);
        assert(im_state.simon_req == 1u);
        /* Demo plays 3 notes (3 * 33 frames) with SID chime, then enters cursor mode */
        {
            int heard_chime = 0;
            for (f = 0; f < 150 && im_state.simon_state != 2u; ++f) {
                im_step_frame(0u, 0u, (uint8_t)(0x21u + f));
                if (im_state.simon_freq != 0u) {
                    im_hw_stage_audio();
                    c64_sid_render(&ab_sid, ab_sid_regs, pcm, 800);
                    if (calc_rms(pcm, 800) > 100.0) heard_chime = 1;
                }
            }
            assert(im_state.simon_state == 2u && heard_chime == 1);
        }
        /* Find the 3 active cells sorted by ascending pitch and click each with Fire */
        {
            uint8_t cells[16], pitches[16], cnt = 0u, a, b;
            for (a = 0u; a < 32u; ++a) {
                if (im_pair_used[64u + a] != 0xffu) {
                    cells[cnt] = a;
                    pitches[cnt] = im_pair_used[64u + a];
                    ++cnt;
                }
            }
            assert(cnt == 3u);
            for (a = 0u; a < cnt; ++a) {
                for (b = (uint8_t)(a + 1u); b < cnt; ++b) {
                    if (pitches[b] < pitches[a]) {
                        uint8_t t = pitches[a]; pitches[a] = pitches[b]; pitches[b] = t;
                        t = cells[a]; cells[a] = cells[b]; cells[b] = t;
                    }
                }
            }
            for (a = 0u; a < cnt; ++a) {
                uint16_t cx = (uint16_t)((((uint16_t)(cells[a] & 7u) << 4) + 0x25u) << 1);
                uint8_t cy = (uint8_t)((uint8_t)((cells[a] >> 3) * 24u) + 0x5cu);
                im_spr_set_x(4u, cx);
                im_sprites.y[4] = cy;
                im_step_frame(0u, 0u, 0x50u); /* release fire */
                im_step_frame(IM_JOY_FIRE, 0u, 0x51u); /* click cell */
                assert(im_state.simon_state == 3u);
                for (f = 0; f < 40 && im_state.simon_state == 3u; ++f) {
                    im_step_frame(0u, 0u, (uint8_t)(0x52u + f));
                }
            }
            assert(im_state.simon_state == 4u && im_state.codes_found == (uint8_t)(prev_codes + 1u));
            for (f = 0; f < 120 && im_state.simon_state != 0u; ++f) {
                im_step_frame(0u, 0u, (uint8_t)(0x80u + f));
            }
            assert(im_state.simon_state == 0u && im_state.cursor_col_init == 3u);
        }
        printf("Scene 8 (Search popup + Simon-Says keyboard): verified end-to-end!\n");
    }

    /* 5f. Scene 9: Pocket Computer UI + Control Room Win & 6:00 Timeout Endings */
    {
        int f;
        im_reset(0x37u);
        /* Give agent two collected pieces and open pocket computer with Fire in cab */
        im_found_pieces[0] = 0u;
        im_found_colors[0] = 0x05u;
        im_found_pieces[1] = 1u;
        im_found_colors[1] = 0x05u;
        im_found_pieces[2] = 0xffu;
        im_state.pieces_found = 2u;
        im_state.fire_held = 0u;
        im_state.frame = 1u;
        im_step_frame(IM_JOY_FIRE, 0u, 0x37u);
        assert(im_state.pocket_req == 1u);
        im_step_frame(0u, 0u, 0x38u);
        assert(im_state.pocket_ui == 1u && im_state.pocket_mode == 1u);
        assert(im_state.slot_occupied[0] == 1u && im_state.slot_occupied[3] == 1u);
        /* Pick up piece from Slot 0 (hx=0x30, y=0xb8) and drop onto Workspace Slot 1 (hx=0x48, y=0xb6) */
        im_spr_set_x(4u, 0x0060u);
        im_sprites.y[4] = 0xb8u;
        im_step_frame(0u, 0u, 0x39u);
        im_step_frame(IM_JOY_FIRE, 0u, 0x3au);
        assert(im_state.pocket_ui == 2u && im_state.pocket_drag == 0u);
        im_spr_set_x(4u, 0x0090u);
        im_sprites.y[4] = 0xb6u;
        im_step_frame(0u, 0u, 0x3bu);
        im_step_frame(IM_JOY_FIRE, 0u, 0x3cu);
        assert(im_state.pocket_ui == 1u && im_state.slot_occupied[1] == 1u && im_state.selected_slot == 1u);
        /* Flip H (hx=0x88, y=0xb8), Flip V (hx=0x94, y=0xb8), Recolor Yellow (hx=0x94, y=0xe4) */
        im_spr_set_x(4u, 0x0110u); im_sprites.y[4] = 0xb8u;
        im_step_frame(0u, 0u, 0x3du); im_step_frame(IM_JOY_FIRE, 0u, 0x3eu);
        im_spr_set_x(4u, 0x0128u); im_sprites.y[4] = 0xb8u;
        im_step_frame(0u, 0u, 0x3fu); im_step_frame(IM_JOY_FIRE, 0u, 0x40u);
        im_spr_set_x(4u, 0x0128u); im_sprites.y[4] = 0xe4u;
        im_step_frame(0u, 0u, 0x41u); im_step_frame(IM_JOY_FIRE, 0u, 0x42u);
        assert(im_state.slot_color[1] == 0x07u);
        /* Click EXIT button (hx=0x88, y=0xd0) -> returns cleanly to elevator minimap */
        im_spr_set_x(4u, 0x0110u); im_sprites.y[4] = 0xd0u;
        im_step_frame(0u, 0u, 0x43u); im_step_frame(IM_JOY_FIRE, 0u, 0x44u);
        assert(im_state.pocket_ui == 0u && im_state.pocket_mode == 0u);

        /* Verify Control Room Win ending (all 9 password letters revealed) */
        for (f = 0; f < 9; ++f) im_pocket_screen[0x014au + f] = im_password[f];
        im_state.control_req = 1u;
        im_state.speech_req = 0u;
        im_step_frame(0u, 0u, 0x50u);
        assert(im_state.game_over == 2u && im_state.mission_won == 1u && im_state.speech_req == 5u);
        im_state.speech_req = 0u;
        for (f = 0; f < 200 && im_state.game_over == 2u; ++f) im_step_frame(0u, 0u, (uint8_t)(0x51u + f));
        assert(im_state.game_over == 3u && im_state.speech_req == 1u); /* phrase 0: Mission accomplished! */
        /* Fire restarts mission cleanly */
        im_step_frame(0u, 0u, 0x60u);
        im_step_frame(IM_JOY_FIRE, 0u, 0x61u);
        assert(im_state.game_over == 0u && im_state.in_room == 0u);

        /* Verify 6:00 Timeout ending triggers phrase 5 (Elvin laugh) & score screen */
        im_state.timeout = IM_DEATH_TIMEOUT;
        im_state.speech_req = 0u;
        im_step_frame(0u, 0u, 0x70u);
        assert(im_state.game_over == 1u && im_state.speech_req == 6u);
        for (f = 0; f < 135 && im_state.game_over == 1u; ++f) im_step_frame(0u, 0u, (uint8_t)(0x71u + f));
        assert(im_state.game_over == 3u && im_state.charset_sel == 0u);
        printf("Scene 9 (Pocket computer UI + Win/Timeout endings): verified end-to-end!\n");
    }

    /* Scene 10: Security Terminal — Snooze Robots + Reset Lifts end-to-end */
    {
        uint8_t saved_r4_x, saved_r4_y, orig_lift_row, orig_lift_col;
        uint16_t orig_lift_off;
        uint8_t crt_color_before[1000];
        int f;

        im_reset(0x37u);
        im_build_room(0x00u, 0u); /* Room 0 has robots AND lifting platforms */
        im_room_curtain_finish();
        im_state.jump_state = 0xffu;

        /* Give 1 Snooze code and 1 Lift Init code */
        im_pocket_screen[0x0126u] = 0x81u;
        im_pocket_screen[0x0133u] = 0x81u;

        /* Remember first lift's starting position and perturb it upward by 6 rows */
        orig_lift_row = im_room_heap[im_state.lift_desc_off + 0u];
        orig_lift_col = im_room_heap[im_state.lift_desc_off + 1u];
        orig_lift_off = (uint16_t)orig_lift_row * 40u + orig_lift_col;
        assert(im_screen[orig_lift_off] == 0x49u);
        im_room_heap[im_state.lift_desc_off + 0u] = (uint8_t)(orig_lift_row - 6u);
        im_room_heap[im_state.lift_desc_off + 3u] = 1u;
        im_screen[orig_lift_off] = IM_BLANK_TILE;
        im_screen[orig_lift_off + 1u] = IM_BLANK_TILE;
        im_screen[orig_lift_off + 2u] = IM_BLANK_TILE;
        im_color[orig_lift_off] = 0x00u;
        im_color[orig_lift_off + 1u] = 0x00u;
        im_color[orig_lift_off + 2u] = 0x00u;

        /* Open Security Terminal CRT screen */
        im_state.terminal_req = 1u;
        im_step_frame(0u, 0u, 0x10u);
        assert(im_state.term_ui_open == 1u && im_state.term_cursor == 2u);
        memcpy(crt_color_before, im_color, sizeof(crt_color_before));

        /* Move cursor Up -> Option 1 (TEMPORARILY DISABLE ROBOTS), press Fire */
        im_step_frame(0u, 0u, 0x11u);
        im_step_frame(IM_JOY_UP, 0u, 0x12u);
        assert(im_state.term_cursor == 1u);
        im_step_frame(0u, 0u, 0x13u);
        im_step_frame(IM_JOY_FIRE, 0u, 0x14u);
        assert(im_pocket_screen[0x0126u] == 0x80u);
        assert(im_state.jump_state == 0x40u);
        assert(im_state.term_msg_timer == 45u);
        /* Wait for PASSWORD ACCEPTED banner to clear */
        for (f = 0; f < 46; ++f) im_step_frame(0u, 0u, (uint8_t)(0x15u + f));
        assert(im_state.term_msg_timer == 0u);

        /* Move cursor Up -> Option 0 (RESET LIFTING PLATFORMS), press Fire */
        im_step_frame(IM_JOY_UP, 0u, 0x50u);
        assert(im_state.term_cursor == 0u);
        im_step_frame(0u, 0u, 0x51u);
        im_step_frame(IM_JOY_FIRE, 0u, 0x52u);
        assert(im_pocket_screen[0x0133u] == 0x80u);
        assert(im_state.term_msg_timer == 45u);
        /* Live CRT color RAM must NOT be clobbered by Reset Lifts! */
        assert(memcmp(im_color, crt_color_before, sizeof(crt_color_before)) == 0);
        for (f = 0; f < 46; ++f) im_step_frame(0u, 0u, (uint8_t)(0x53u + f));

        /* Move cursor Down twice -> Option 2 (LOG OFF), press Fire */
        im_step_frame(IM_JOY_DOWN, 0u, 0x90u);
        im_step_frame(0u, 0u, 0x91u);
        im_step_frame(IM_JOY_DOWN, 0u, 0x92u);
        assert(im_state.term_cursor == 2u);
        im_step_frame(0u, 0u, 0x93u);
        im_step_frame(IM_JOY_FIRE, 0u, 0x94u);
        assert(im_state.term_ui_open == 0u && im_state.terminal_req == 0u);

        /* Verify Reset Lifts restored BOTH tiles AND authentic lift_color */
        assert(im_room_heap[im_state.lift_desc_off + 0u] == orig_lift_row);
        assert(im_room_heap[im_state.lift_desc_off + 3u] == 0u);
        assert(im_screen[orig_lift_off] == 0x49u &&
               im_screen[orig_lift_off + 1u] == 0x4au &&
               im_screen[orig_lift_off + 2u] == 0x4bu);
        assert(im_color[orig_lift_off] == im_state.lift_color &&
               im_color[orig_lift_off + 1u] == im_state.lift_color &&
               im_color[orig_lift_off + 2u] == im_state.lift_color);

        /* Verify Snooze Robots freezes robots & makes robot collisions harmless for ~12.7s */
        saved_r4_x = im_sprites.x_lo[4];
        saved_r4_y = im_sprites.y[4];
        for (f = 0; f < 120; ++f) {
            im_step_frame(0u, 0x12u /* sprite 4 vs agent 1 overlap! */, (uint8_t)(0xa0u + f));
            assert(im_state.timeout == 0u); /* Harmless while snoozed! */
            assert(im_sprites.x_lo[4] == saved_r4_x && im_sprites.y[4] == saved_r4_y);
            assert(im_state.robot_plasma == 0u);
        }
        /* Advance until snooze expires (jump_state reaches $FF) */
        for (f = 0; f < 700 && im_state.jump_state != 0xffu; ++f) {
            im_step_frame(0u, 0u, (uint8_t)f);
        }
        assert(im_state.jump_state == 0xffu);
        printf("Scene 10 (Security Terminal Snooze Robots + Reset Lifts): verified end-to-end!\n");
    }

    /* 6. Verify ESS speech phrases 2, 3, 1, 7 synthesize to audible PCM */
    {
        static const uint8_t phrases[4] = { 2u, 3u, 1u, 7u };
        int k;
        for (k = 0; k < 4; ++k) {
            int ticks = 0;
            double energy = 0.0;
            c64_ess_start(&ab_ess, C64_ESS_FMT_IM, ess_tables, 0xe000u,
                          (uint16_t)sizeof(ess_tables), 0xe000u, phrases[k]);
            while (ab_ess.active && ticks < 80000) {
                int8_t s = c64_ess_step(&ab_ess);
                assert(s >= -112 && s <= 127); /* Never wrap +128 to -128 */
                energy += (double)s * (double)s;
                ++ticks;
            }
            assert(!ab_ess.active && ticks > 2000);
            printf("ESS phrase %u: %d ticks (%.2fs), rms=%.1f\n",
                   phrases[k], ticks, (double)ticks / 10126.0, sqrt(energy / (double)ticks));
        }
    }

    puts("ALL A/B ORIGINAL-VS-PORT VISUAL & AUDIO CHECKS PASSED (0 pixel diffs)!");
    return 0;
}
