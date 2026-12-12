/*
 * Reusable Commodore 64 VIC-II presentation shim for desktop/host adapters.
 * Game-agnostic: renders 320x200 character mode (hi-res & multicolor) + 8
 * hardware sprites (hi-res & multicolor, 2x X/Y expansion, background priority)
 * with optional horizontal raster-split overrides.
 */
#ifndef C64_SHARED_VIC_H
#define C64_SHARED_VIC_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#define C64_SCREEN_W 320
#define C64_SCREEN_H 200

/* C64 Colodore RGB palette */
static const uint8_t c64_pal_colodore[16][3] = {
    {0x00,0x00,0x00}, {0xFF,0xFF,0xFF}, {0x81,0x33,0x38}, {0x75,0xCE,0xC8},
    {0x8E,0x3C,0x97}, {0x56,0xAC,0x4D}, {0x2E,0x2C,0x9B}, {0xED,0xF1,0x71},
    {0x8E,0x50,0x29}, {0x55,0x38,0x00}, {0xC4,0x6C,0x71}, {0x4A,0x4A,0x4A},
    {0x7B,0x7B,0x7B}, {0xA9,0xFF,0x9F}, {0x70,0x6D,0xEB}, {0xB2,0xB2,0xB2},
};

/* Optional per-row override for simple horizontal raster splits.
 * Zero-initialized fields keep the main view's charset and multicolor values. */
typedef struct {
    uint8_t bg_color;
    uint8_t xscroll;
    uint8_t mc_mode;
    uint8_t vscroll;
    uint8_t enabled;
    uint8_t has_mc_colors;
    uint8_t mc1;
    uint8_t mc2;
    const uint8_t *charset; /* Optional 2048-byte charset override (NULL = main) */
} c64_row_split_t;

typedef struct {
    const uint8_t *screen;      /* 1000 bytes (40x25 char codes) */
    const uint8_t *color;       /* 1000 bytes (40x25 color RAM, low 4 bits) */
    const uint8_t *charset;     /* 2048 bytes (256 x 8-byte char glyphs) */
    const uint8_t *sprites;     /* N * 64 bytes of C64 sprite bitmaps */
    uint8_t        sprite_count;/* Max valid sprite pointer index */
    const uint8_t *spr_ptr;     /* 8 active sprite shape pointers */
    const uint8_t *vic;         /* 48 VIC-II registers ($D000..$D02F) */
    const c64_row_split_t *row_splits; /* Optional array of 25 row overrides (or NULL) */
} c64_vic_view_t;

static void c64_vic_render_rgba(const c64_vic_view_t *v, uint8_t *rgba) {
    uint8_t fb[C64_SCREEN_H][C64_SCREEN_W];
    uint8_t bg_opaque[C64_SCREEN_H][C64_SCREEN_W];
    uint8_t main_bg  = v->vic[0x21] & 0x0Fu;
    uint8_t mc1      = v->vic[0x22] & 0x0Fu;
    uint8_t mc2      = v->vic[0x23] & 0x0Fu;
    uint8_t d016     = v->vic[0x16];
    uint8_t main_mc  = (d016 & 0x10u) ? 1u : 0u;
    uint8_t main_xs  = d016 & 7u;

    for (int y = 0; y < C64_SCREEN_H; y++) {
        int row = y >> 3;
        int py  = y & 7;
        uint8_t bg      = main_bg;
        uint8_t r_mc1   = mc1;
        uint8_t r_mc2   = mc2;
        uint8_t xscroll = main_xs;
        uint8_t mc_mode = main_mc;
        const uint8_t *r_charset = v->charset;

        if (v->row_splits && v->row_splits[row].enabled) {
            const c64_row_split_t *rs = &v->row_splits[row];
            bg      = rs->bg_color & 0x0Fu;
            xscroll = rs->xscroll & 7u;
            mc_mode = rs->mc_mode;
            if (rs->has_mc_colors) {
                r_mc1 = rs->mc1 & 0x0Fu;
                r_mc2 = rs->mc2 & 0x0Fu;
            }
            if (rs->charset) {
                r_charset = rs->charset;
            }
            if (rs->vscroll) {
                int sy = y + (int)(rs->vscroll & 7u);
                row = sy >> 3;
                py  = sy & 7;
                if (row > 24) row = 24;
            }
        }

        for (int x = 0; x < C64_SCREEN_W; x++) {
            fb[y][x] = bg;
            bg_opaque[y][x] = 0u;
        }
        for (int col = 0; col < 40; col++) {
            uint16_t cell = (uint16_t)(row * 40 + col);
            uint8_t ch = v->screen[cell];
            uint8_t cr = v->color[cell] & 0x0Fu;
            uint8_t bits = r_charset[(uint16_t)ch * 8u + (uint16_t)py];
            if (mc_mode && (cr & 8u)) {
                uint8_t fg = cr & 7u;
                for (int pair = 0; pair < 4; pair++) {
                    uint8_t pix = (uint8_t)((bits >> (6 - pair * 2)) & 3u);
                    uint8_t c = (pix == 0u) ? bg : (pix == 1u) ? r_mc1 : (pix == 2u) ? r_mc2 : fg;
                    uint8_t opq = (pix >= 2u) ? 1u : 0u;
                    for (int k = 0; k < 2; k++) {
                        int sx = col * 8 + pair * 2 + k + (int)xscroll;
                        if (sx >= 0 && sx < C64_SCREEN_W) {
                            fb[y][sx] = c;
                            bg_opaque[y][sx] = opq;
                        }
                    }
                }
            } else {
                for (int bit = 0; bit < 8; bit++) {
                    uint8_t on = (uint8_t)((bits >> (7 - bit)) & 1u);
                    int sx = col * 8 + bit + (int)xscroll;
                    if (sx >= 0 && sx < C64_SCREEN_W) {
                        fb[y][sx] = on ? cr : bg;
                        bg_opaque[y][sx] = on;
                    }
                }
            }
        }
    }

    uint8_t d015 = v->vic[0x15];
    uint8_t d010 = v->vic[0x10];
    uint8_t d017 = v->vic[0x17];
    uint8_t d01b = v->vic[0x1B];
    uint8_t d01c = v->vic[0x1C];
    uint8_t d01d = v->vic[0x1D];
    uint8_t smc1 = v->vic[0x25] & 0x0Fu;
    uint8_t smc2 = v->vic[0x26] & 0x0Fu;

    for (int sp = 7; sp >= 0; sp--) {
        if (!(d015 & (1u << sp))) continue;
        uint8_t ptr = v->spr_ptr[sp];
        if (ptr >= v->sprite_count) continue;
        int sx0 = ((int)v->vic[sp * 2] | ((d010 & (1u << sp)) ? 256 : 0)) - 24;
        int sy0 = (int)v->vic[sp * 2 + 1] - 50;
        int xexp = (d01d & (1u << sp)) != 0u;
        int yexp = (d017 & (1u << sp)) != 0u;
        int mc   = (d01c & (1u << sp)) != 0u;
        int beh  = (d01b & (1u << sp)) != 0u;
        uint8_t scol = v->vic[0x27 + sp] & 0x0Fu;
        int sh = yexp ? 42 : 21;
        for (int dy = 0; dy < sh; dy++) {
            int y = sy0 + dy;
            if (y < 0 || y >= C64_SCREEN_H) continue;
            int src_y = yexp ? (dy >> 1) : dy;
            const uint8_t *rowp = v->sprites + (uint16_t)ptr * 64u + (uint16_t)src_y * 3u;
            if (mc) {
                for (int b = 0; b < 3; b++) {
                    uint8_t byte = rowp[b];
                    for (int p = 0; p < 4; p++) {
                        uint8_t val = (uint8_t)((byte >> (6 - p * 2)) & 3u);
                        if (val == 0u) continue;
                        uint8_t c = (val == 1u) ? smc1 : (val == 2u) ? scol : smc2;
                        int w = xexp ? 4 : 2;
                        int px0 = sx0 + (b * 8 + p * 2) * (xexp ? 2 : 1);
                        for (int k = 0; k < w; k++) {
                            int x = px0 + k;
                            if (x >= 0 && x < C64_SCREEN_W && (!beh || !bg_opaque[y][x])) {
                                fb[y][x] = c;
                            }
                        }
                    }
                }
            } else {
                for (int b = 0; b < 3; b++) {
                    uint8_t byte = rowp[b];
                    for (int bit = 0; bit < 8; bit++) {
                        if (!(byte & (0x80u >> bit))) continue;
                        int w = xexp ? 2 : 1;
                        int px0 = sx0 + (b * 8 + bit) * (xexp ? 2 : 1);
                        for (int k = 0; k < w; k++) {
                            int x = px0 + k;
                            if (x >= 0 && x < C64_SCREEN_W && (!beh || !bg_opaque[y][x])) {
                                fb[y][x] = scol;
                            }
                        }
                    }
                }
            }
        }
    }

    for (int y = 0; y < C64_SCREEN_H; y++) {
        for (int x = 0; x < C64_SCREEN_W; x++) {
            const uint8_t *rgb = c64_pal_colodore[fb[y][x] & 15u];
            uint8_t *out = rgba + ((size_t)y * C64_SCREEN_W + (size_t)x) * 4u;
            out[0] = rgb[0]; out[1] = rgb[1]; out[2] = rgb[2]; out[3] = 255u;
        }
    }
}

#endif /* C64_SHARED_VIC_H */
