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

#include "impossible_mission_c64.c"
#include "../shared/c64_vic.h"
#include "../shared/c64_sid.h"
#include "../shared/c64_ess.h"

#ifdef IM_SDL
#include <SDL.h>
#endif

/* C64 VIC Bank 1 ($4000..$7FFF), minimap border tiles ($B563..$B592),
 * and ESS speech ROM ($E000..$FBFF). */
static uint8_t vic_bank1[16384];
static uint8_t pocket_charset[2048];
static uint8_t minimap_border_tiles[48];
static uint8_t ess_tables[0x1c00u];
static uint8_t host_vic_regs[48];
static uint8_t host_spr_ptrs[8];
static uint8_t host_sid_regs[25];
static c64_row_split_t host_splits[25];
static c64_sid_t host_sid;
static c64_ess_t host_ess;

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
    memcpy(pocket_charset, &vic_bank1[0x1800u], sizeof(pocket_charset));
    free(buf);
    return 1;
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

    for (i = 0u; i < IM_SPRITE_COUNT; ++i) {
        const im_sprite_t *sp = &im_sprites[i];
        uint8_t bit = (uint8_t)(1u << i);
        host_vic_regs[i * 2u] = (uint8_t)sp->x;
        host_vic_regs[i * 2u + 1u] = sp->y;
        if ((sp->x & 0x0100u) != 0u) host_vic_regs[0x10] |= bit;
        if ((sp->flags & IM_SPR_ENABLED) != 0u) host_vic_regs[0x15] |= bit;
        if ((sp->flags & IM_SPR_EXPAND_Y) != 0u) host_vic_regs[0x17] |= bit;
        if ((sp->flags & IM_SPR_MULTICOLOR) != 0u) host_vic_regs[0x1c] |= bit;
        if ((sp->flags & IM_SPR_EXPAND_X) != 0u) host_vic_regs[0x1d] |= bit;
        host_vic_regs[0x27 + i] = sp->color & 0x0fu;
        host_spr_ptrs[i] = sp->image;
    }

    /* Row 15..24 raster split for the pocket computer when in elevator mode. */
    if (im_state.in_room == 0u) {
        memcpy(pocket_charset, &vic_bank1[0x1800u], sizeof(pocket_charset));
        if (im_state.pocket_mode == 0u) {
            /* $B646..$B68D: map live corridor map + frame tiles into $5C50..$5FAF */
            memcpy(&pocket_charset[0x0450u], im_map, IM_MAP_BYTES);
            memcpy(&pocket_charset[0x0780u], minimap_border_tiles, sizeof(minimap_border_tiles));
        } else {
            memcpy(&pocket_charset[0x0450u], im_piece_work, IM_WORK_BYTES);
        }
        /* $B716..$B725: sprite $36 ($4D80) = 2x3 pixel minimap cursor */
        memset(&vic_bank1[0x0d80u], 0, 64u);
        vic_bank1[0x0d80u] = 0xc0u;
        vic_bank1[0x0d83u] = 0xc0u;
        vic_bank1[0x0d86u] = 0xc0u;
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
    view->charset = (im_state.charset_sel == 1u) ? &vic_bank1[0x1000u] : &vic_bank1[0x0800u];
    view->sprites = vic_bank1;           /* $4000 + ptr * 64 */
    view->sprite_count = 255u;
    view->spr_ptr = host_spr_ptrs;
    view->vic = host_vic_regs;
    view->row_splits = host_splits;
}

/* Translate logical elevator motor state into shared C64 SID registers ($85B3). */
static void im_host_sync_sid(void)
{
    host_sid_regs[0x18] = 0x0fu;
    if (im_state.elev_motor_on != 0u) {
        uint8_t jitter = (uint8_t)(im_state.lfsr_a >> 2);
        uint8_t lo = (uint8_t)((im_state.lfsr_a & 1u) ? 0x80u : 0x00u);
        host_sid_regs[0x00] = lo;
        host_sid_regs[0x01] = (uint8_t)(im_state.elev_pitch_a ^ jitter);
        host_sid_regs[0x04] = 0x21u; /* Voice 1 sawtooth gate */
        host_sid_regs[0x05] = 0x00u;
        host_sid_regs[0x06] = 0x8fu;
        host_sid_regs[0x07] = lo;
        host_sid_regs[0x08] = (uint8_t)(im_state.elev_pitch_b ^ jitter);
        host_sid_regs[0x0b] = 0x81u; /* Voice 2 noise gate */
        host_sid_regs[0x0c] = 0x00u;
        host_sid_regs[0x0d] = 0x8fu;
    } else {
        host_sid_regs[0x04] = 0x00u;
        host_sid_regs[0x0b] = 0x00u;
    }
}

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
    im_reset(0x37u);
    /* Enable cab (sprite 0), minimap cursor (sprite 6), cable (sprite 7). */
    im_sprites[0].flags |= IM_SPR_ENABLED;
    im_sprites[6].flags |= IM_SPR_ENABLED;
    im_sprites[7].flags |= IM_SPR_ENABLED;

#ifdef IM_SDL
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window *win = SDL_CreateWindow("Impossible Mission (cc8b C64/X16 core)",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        C64_SCREEN_W * 3, C64_SCREEN_H * 3, SDL_WINDOW_SHOWN);
    SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_PRESENTVSYNC);
    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ABGR8888,
        SDL_TEXTUREACCESS_STREAMING, C64_SCREEN_W, C64_SCREEN_H);
    int running = 1;
    while (running) {
        SDL_Event ev;
        uint8_t joy = 0u;
        const uint8_t *ks;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) running = 0;
            if (ev.type == SDL_KEYDOWN && ev.key.keysym.sym == SDLK_ESCAPE) running = 0;
        }
        ks = SDL_GetKeyboardState(NULL);
        if (ks[SDL_SCANCODE_UP] || ks[SDL_SCANCODE_W]) joy |= IM_JOY_UP;
        if (ks[SDL_SCANCODE_DOWN] || ks[SDL_SCANCODE_S]) joy |= IM_JOY_DOWN;
        if (ks[SDL_SCANCODE_LEFT] || ks[SDL_SCANCODE_A]) joy |= IM_JOY_LEFT;
        if (ks[SDL_SCANCODE_RIGHT] || ks[SDL_SCANCODE_D]) joy |= IM_JOY_RIGHT;
        if (ks[SDL_SCANCODE_SPACE]) joy |= IM_JOY_FIRE;

        im_tick();
        if ((im_state.frame & 1u) == 0u) {
            im_elevator_step(joy, im_state.frame);
        }
        im_host_sync_vic(&view);
        c64_vic_render_rgba(&view, rgba);
        SDL_UpdateTexture(tex, NULL, rgba, C64_SCREEN_W * 4);
        SDL_RenderClear(ren);
        SDL_RenderCopy(ren, tex, NULL, NULL);
        SDL_RenderPresent(ren);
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
    } else {
        im_elevator_step(IM_JOY_DOWN, 0x37u);
        im_tick();
    }
    im_host_sync_vic(&view);
    c64_vic_render_rgba(&view, rgba);
    im_host_sync_sid();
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
