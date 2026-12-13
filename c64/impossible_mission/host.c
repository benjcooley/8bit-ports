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

#ifdef IM_SDL
#include <SDL.h>
#endif

/* C64 VIC Bank 1 ($4000..$7FFF), minimap border tiles ($B563..$B592),
 * and ESS speech ROM ($E000..$FBFF). */
static uint8_t vic_bank1[16384];
static uint8_t host_sprites[16384];
static uint8_t room_charset[2048];
static uint8_t pocket_charset[2048];
static uint8_t minimap_border_tiles[48];
static uint8_t ess_tables[0x1c00u];
static uint8_t host_vic_regs[48];
static uint8_t host_spr_ptrs[8];
static uint8_t host_sid_regs[25];
static c64_row_split_t host_splits[25];
static c64_sid_t host_sid;
static c64_ess_t host_ess;
static uint8_t host_intro_active;
static uint8_t host_death_stage_timer;
static uint32_t host_erode_rng = 0x12345678u;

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
        uint8_t electro = (uint8_t)(im_state.death_timer > 6u && im_state.timeout != IM_DEATH_FALL);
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
            host_death_stage_timer = im_state.death_timer;
        } else if (electro != 0u && im_state.death_timer != host_death_stage_timer) {
            /* $961D..$964A: during final 33 steps (death_timer <= 72, even ticks),
             * clear 49 random bits per sprite in $F9..$FB so agent dissolves into static. */
            if (im_state.death_timer <= 72u && (im_state.death_timer & 1u) == 0u) {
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
            host_death_stage_timer = im_state.death_timer;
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

    /* Row 15..24 raster split for the pocket computer when in elevator mode
     * (suppressed during the $39F1..$3A07 rock-backdrop intro speech). */
    if (im_state.in_room == 0u && host_intro_active == 0u) {
        memcpy(pocket_charset, &vic_bank1[0x1800u], sizeof(pocket_charset));
        if (im_state.pocket_mode == 0u) {
            /* $B646..$B68D: map live corridor map + frame tiles into $5C50..$5FAF */
            memcpy(&pocket_charset[0x0450u], im_map, IM_MAP_BYTES);
            memcpy(&pocket_charset[0x0780u], minimap_border_tiles, sizeof(minimap_border_tiles));
        } else {
            memcpy(&pocket_charset[0x0450u], im_piece_work, IM_WORK_BYTES);
        }
        /* $B716..$B725: sprite $36 ($4D80) = 2x3 pixel minimap cursor */
        memset(&host_sprites[0x0d80u], 0, 64u);
        host_sprites[0x0d80u] = 0xc0u;
        host_sprites[0x0d83u] = 0xc0u;
        host_sprites[0x0d86u] = 0xc0u;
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
    if (im_state.charset_sel == 1u) {
        if (im_state.room_mode == 0x11u || im_state.room_mode == 0x1bu ||
            im_state.search_popup != 0u) {
            /* $5000..$508F: Simon-Says rooms AND search popup box overlay tiles $00..$11. */
            memcpy(room_charset, im_simon_buf, sizeof(im_simon_buf));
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
    } else {
        /* $39F1..$3A07: Show full-height rock/shaft intro backdrop while
         * speaking phrase 2 ("Another visitor."), 32-frame pause, then
         * phrase 3 ("Stay awhile... stay forever!"), then reveal pocket UI. */
        host_intro_active = 1u;
        intro_stage = 1u;
        im_draw_intro_backdrop(0x37u);
        im_sprites.enabled &= (uint8_t)~0x40u;
        c64_ess_start(&host_ess, C64_ESS_FMT_IM, ess_tables, 0xe000u,
                      (uint16_t)sizeof(ess_tables), 0xe000u, 2u);
    }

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
                        host_intro_active = 0u;
                        intro_stage = 0u;
                        host_ess.active = 0u;
                        im_reset((uint8_t)(SDL_GetTicks() & 0xffu));
                        im_sprites.enabled |= 0xc1u;
                    }
                    if (intro_stage != 0u &&
                        (ev.key.keysym.sym == SDLK_SPACE || ev.key.keysym.sym == SDLK_RETURN)) {
                        intro_stage = 4u;
                        host_ess.active = 0u;
                    }
                }
            }
            ks = SDL_GetKeyboardState(NULL);
            if (ks[SDL_SCANCODE_UP] || ks[SDL_SCANCODE_W]) joy |= IM_JOY_UP;
            if (ks[SDL_SCANCODE_DOWN] || ks[SDL_SCANCODE_S]) joy |= IM_JOY_DOWN;
            if (ks[SDL_SCANCODE_LEFT] || ks[SDL_SCANCODE_A]) joy |= IM_JOY_LEFT;
            if (ks[SDL_SCANCODE_RIGHT] || ks[SDL_SCANCODE_D]) joy |= IM_JOY_RIGHT;
            if (ks[SDL_SCANCODE_SPACE]) joy |= IM_JOY_FIRE;

            if (intro_stage != 0u) {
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
                if (im_state.terminal_req != 0u) {
                    if (ks[SDL_SCANCODE_1]) (void)im_terminal_exec(IM_TERM_RESET_LIFTS);
                    if (ks[SDL_SCANCODE_2]) (void)im_terminal_exec(IM_TERM_SNOOZE_ROBOTS);
                    if (ks[SDL_SCANCODE_3] || ks[SDL_SCANCODE_RETURN]) (void)im_terminal_exec(IM_TERM_LOG_OFF);
                }
                im_step_frame(joy, im_host_sprite_overlap(), im_state.frame);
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
    if (argc >= 4 && strcmp(argv[2], "--room") == 0) {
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
        if (argc >= 5 && strcmp(argv[2], "--room") == 0) {
            ppm_out = argv[4];
        } else if (argc >= 3 && strcmp(argv[2], "--room") != 0) {
            ppm_out = argv[2];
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
