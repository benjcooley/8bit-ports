/* Wildbits K2 bare-metal 65816 adapter for Impossible Mission (C64).
 *
 * Uses TinyVicky 320x240 @ 60 Hz (320x200 C64 playfield centered at y=20..219):
 * - Layer 0: Bitmap 0 ($020000) for opaque black 20px top/bottom C64 matte + attract footer
 * - Layer 1: Hardware 8x8 Tile Map 0 ($033000, 40x28, scroll_y=4px) backed by pre-expanded
 *            64 KiB tileset banks in Window 1 ($20..$25 == Video $08..$0D) + 4 hardware CLUTs
 * - Sprites: 16 Hardware 24x24 sprites ($034000, Depth 1 -> clipped cleanly by Layer 0 matte)
 * - Audio:   Dual SN76489 PSG ($D608) for SID SFX + scanline-locked 31.5 kHz 1-bit delta-sigma
 *            PDM piezo speech ($D6A0) streaming all 8 authentic ESS phrases from Banks 4..6
 * - Input:   PS/2 Set-2 keyboard ($D642/$D644)
 */
#include <stdint.h>
#include <cc8b.h>
#include <cc8b_hw.h>

/* Set -DIM_CHEATS=0 to strip testing cheat hotkeys cleanly. */
#ifndef IM_CHEATS
#define IM_CHEATS 1
#endif

/* K2 I/O registers (bank 0, $C000..$DFFF when IO_PAGE = 0). */
enum {
    K2_IO_PAGE   = 0x0001u,
    K2_MASTER    = 0xd000u,
    K2_MODE      = 0xd001u,
    K2_LAYERS    = 0xd002u,
    K2_BG_COLOR  = 0xd00du,
    K2_COMPARE   = 0xd018u,
    K2_RASTER_LO = 0xd01au,
    K2_BM0       = 0xd100u,
    K2_MAP0      = 0xd200u,
    K2_TSET      = 0xd280u,
    K2_PSG       = 0xd608u,
    K2_PS2_DATA  = 0xd642u,
    K2_PS2_STAT  = 0xd644u,
    K2_PENDING   = 0xd660u,
    K2_PIEZO     = 0xd6a0u,
    K2_SPRITES   = 0xd900u,
    K2_DMA       = 0xdf00u,

    /* Window 0 SRAM layout (CPU bank == Video bank, < $08). */
    K2_B_BM0     = 2u,      /* $020000..$032BFF: Bitmap 0 (320x240) */
    K2_B_VRAM    = 3u,      /* $033000..$03D9FF: Map 0, HW sprites, vic_bank1, tables */

    K2_OFF_MAP0      = 0x3000u, /* Bank 3: 40x28 x 2B TinyVicky Tile Map 0 */
    K2_OFF_HW_SPR    = 0x4000u, /* Bank 3: 16 x 576 B TinyVicky 24x24 sprites */
    K2_OFF_SPR_SCRAT = 0x6800u, /* Bank 3: 512 B scratch C64 sprites ($F9..$FB, $36/$37) */
    K2_OFF_VIC       = 0x8000u, /* Bank 3: 16 KiB VIC Bank 1 (sprites + charsets) */
    K2_OFF_BORDER    = 0xc000u, /* Bank 3: 48 B minimap border tiles */
    K2_OFF_TITLE_SCR = 0xc100u, /* Bank 3: 1000 B Epyx title screen */
    K2_OFF_TITLE_COL = 0xc500u, /* Bank 3: 1000 B Epyx title color */
    K2_OFF_ELVIN_SCR = 0xc900u, /* Bank 3: 1000 B Elvin victory screen */
    K2_OFF_ELVIN_COL = 0xcd00u, /* Bank 3: 1000 B Elvin victory color */
    K2_OFF_ESS_DIR   = 0xd100u, /* Bank 3: 8 x 8 B ESS speech directory */
    K2_OFF_SID_LUT   = 0xd200u, /* Bank 3: 1024 x u16 SID->PSG divider LUT */

    /* Window 1 pre-expanded 64 KiB hardware tileset banks:
     * CPU banks $20..$25 map to TinyVicky 21-bit Video banks $08..$0D. */
    K2_VID_ELEV      = 0x08u,
    K2_VID_ROOM_UP   = 0x09u,
    K2_VID_ROOM_LO   = 0x0au,
    K2_VID_POCKET_LO = 0x0bu,
    K2_VID_TITLE     = 0x0cu,
    K2_VID_ELVIN     = 0x0du,

    K2_CPU_ROOM_UP   = 0x21u,
    K2_CPU_POCKET_LO = 0x23u
};

#define BYTE_AT(addr) (*(volatile uint8_t *)(addr))
#define WORD_AT(addr) (*(volatile uint16_t *)(addr))

/* Audio hooks bound before including the portable game core. */
static void k2_hw_voice(uint8_t ch, uint8_t wave, uint16_t step, uint8_t volume);
static void k2_hw_pulse(uint8_t ch, uint16_t width);
static void k2_hw_env(uint8_t ch, uint8_t a, uint8_t d, uint8_t s, uint8_t r);
static void k2_hw_gate(uint8_t ch, uint8_t on);
static void k2_hw_volume(uint8_t level);

#define EB_HW_VOICE_WRITE    k2_hw_voice
#define EB_HW_VOICE_PULSE    k2_hw_pulse
#define EB_HW_VOICE_ENVELOPE k2_hw_env
#define EB_HW_VOICE_GATE     k2_hw_gate
#define EB_HW_AUDIO_VOLUME   k2_hw_volume

#include "../impossible_mission_c64.c"

/* Exact C64 Pepto 16-color palette in TinyVicky BGRx byte order. */
static const uint8_t k2_c64_bgr[48] = {
    0x00u, 0x00u, 0x00u,  /* 0 black */
    0xffu, 0xffu, 0xffu,  /* 1 white */
    0x32u, 0x39u, 0x88u,  /* 2 red */
    0xbdu, 0xb6u, 0x67u,  /* 3 cyan */
    0x96u, 0x3fu, 0x8bu,  /* 4 purple */
    0x49u, 0xa0u, 0x55u,  /* 5 green */
    0x8du, 0x31u, 0x40u,  /* 6 blue */
    0x72u, 0xceu, 0xbfu,  /* 7 yellow */
    0x29u, 0x54u, 0x8bu,  /* 8 orange */
    0x00u, 0x42u, 0x57u,  /* 9 brown */
    0x62u, 0x69u, 0xb8u,  /* 10 light red */
    0x50u, 0x50u, 0x50u,  /* 11 dark grey */
    0x78u, 0x78u, 0x78u,  /* 12 med grey */
    0x89u, 0xe0u, 0x94u,  /* 13 light green */
    0xc4u, 0x69u, 0x78u,  /* 14 light blue */
    0x9fu, 0x9fu, 0x9fu   /* 15 light grey */
};

/* --- K2 DMA helpers --- */
static void k2_dma_copy(uint8_t sb, uint16_t so, uint8_t db, uint16_t doff, uint16_t len)
{
    BYTE_AT(K2_DMA) = 1u;
    WORD_AT(K2_DMA + 4u) = so;
    BYTE_AT(K2_DMA + 6u) = sb;
    WORD_AT(K2_DMA + 8u) = doff;
    BYTE_AT(K2_DMA + 10u) = db;
    WORD_AT(K2_DMA + 12u) = len;
    BYTE_AT(K2_DMA + 14u) = 0u;
    BYTE_AT(K2_DMA) = 0x81u;
    while (BYTE_AT(K2_DMA + 1u) & 0x80u) {}
    BYTE_AT(K2_DMA) = 0u;
}

static void k2_dma_fill(uint8_t db, uint16_t doff, uint16_t len, uint8_t val)
{
    BYTE_AT(K2_DMA) = 5u;
    BYTE_AT(K2_DMA + 1u) = val;
    WORD_AT(K2_DMA + 8u) = doff;
    BYTE_AT(K2_DMA + 10u) = db;
    WORD_AT(K2_DMA + 12u) = len;
    BYTE_AT(K2_DMA + 14u) = 0u;
    BYTE_AT(K2_DMA) = 0x85u;
    while (BYTE_AT(K2_DMA + 1u) & 0x80u) {}
    BYTE_AT(K2_DMA) = 0u;
}

/* --- Dual SN76489 PSG SFX synthesizer ($D608) --- */
static uint8_t k2_sid_wave[3];
static uint16_t k2_sid_step[3];
static uint8_t k2_sid_gate[3];
static uint8_t k2_sid_vol[3];
static uint8_t k2_master_vol = 5u;
static uint16_t k2_psg_div[3];
static uint8_t k2_psg_att[4];
static uint8_t k2_psg_noise_mode;

static void k2_psg_silence(void)
{
    BYTE_AT(K2_PSG) = 0x9fu;
    BYTE_AT(K2_PSG) = 0xbfu;
    BYTE_AT(K2_PSG) = 0xdfu;
    BYTE_AT(K2_PSG) = 0xffu;
    k2_psg_att[0] = 15u;
    k2_psg_att[1] = 15u;
    k2_psg_att[2] = 15u;
    k2_psg_att[3] = 15u;
    k2_psg_div[0] = 0u;
    k2_psg_div[1] = 0u;
    k2_psg_div[2] = 0u;
    k2_psg_noise_mode = 0xffu;
}

static void k2_hw_voice(uint8_t ch, uint8_t wave, uint16_t step, uint8_t volume)
{
    if (ch >= 3u) return;
    k2_sid_wave[ch] = (wave >= 0x10u) ? (uint8_t)(wave & 0xf0u) : (uint8_t)(wave << 4);
    k2_sid_step[ch] = step;
    if (volume != 0u) k2_sid_vol[ch] = volume;
}

static void k2_hw_pulse(uint8_t ch, uint16_t width) { (void)ch; (void)width; }

static void k2_hw_env(uint8_t ch, uint8_t a, uint8_t d, uint8_t s, uint8_t r)
{
    (void)a; (void)d; (void)r;
    if (ch < 3u) k2_sid_vol[ch] = (s != 0u) ? s : 12u;
}

static void k2_hw_gate(uint8_t ch, uint8_t on)
{
    if (ch < 3u) k2_sid_gate[ch] = (uint8_t)(on & 1u);
}

static void k2_hw_volume(uint8_t level)
{
    k2_master_vol = (uint8_t)(level & 0x0fu);
}

static void k2_psg_sync(void)
{
    uint8_t ch;
    uint8_t noise_att = 15u;
    uint8_t noise_mode = 0xe5u;

    for (ch = 0u; ch < 3u; ++ch) {
        uint8_t latch = (uint8_t)(0x80u | (ch << 5));
        uint8_t att = 15u;
        if (k2_sid_gate[ch] != 0u && k2_master_vol != 0u && k2_sid_step[ch] != 0u) {
            if ((k2_sid_wave[ch] & 0x80u) != 0u) {
                uint8_t na = (k2_master_vol >= 7u) ? 2u : (uint8_t)(10u - k2_master_vol);
                uint8_t nm = (k2_sid_step[ch] > 0x3000u) ? 0xe4u
                           : (k2_sid_step[ch] > 0x1000u) ? 0xe5u : 0xe6u;
                if (na < noise_att) {
                    noise_att = na;
                    noise_mode = nm;
                }
            } else {
                uint16_t idx = (uint16_t)(k2_sid_step[ch] >> 6);
                uint16_t lo_off = (uint16_t)(K2_OFF_SID_LUT + (idx << 1));
                uint16_t div = (uint16_t)eb_peek_far(K2_B_VRAM, lo_off)
                             | ((uint16_t)eb_peek_far(K2_B_VRAM, (uint16_t)(lo_off + 1u)) << 8);
                att = (k2_master_vol >= 7u) ? 4u : (uint8_t)(11u - k2_master_vol);
                if (div != k2_psg_div[ch]) {
                    BYTE_AT(K2_PSG) = (uint8_t)(latch | (div & 0x0fu));
                    BYTE_AT(K2_PSG) = (uint8_t)((div >> 4) & 0x3fu);
                    k2_psg_div[ch] = div;
                }
            }
        }
        if (att != k2_psg_att[ch]) {
            BYTE_AT(K2_PSG) = (uint8_t)(latch | 0x10u | att);
            k2_psg_att[ch] = att;
        }
    }

    if (noise_att < 15u && noise_mode != k2_psg_noise_mode) {
        BYTE_AT(K2_PSG) = noise_mode;
        k2_psg_noise_mode = noise_mode;
    }
    if (noise_att != k2_psg_att[3]) {
        BYTE_AT(K2_PSG) = (uint8_t)(0xf0u | noise_att);
        k2_psg_att[3] = noise_att;
    }
}

/* --- PS/2 Set-2 Keyboard ($D642 / $D644) --- */
static uint8_t k2_ps2_ext;
static uint8_t k2_ps2_rel;
static uint8_t k2_joy_held;
static uint8_t k2_key_fire_edge;
static uint8_t k2_key_reset;
#if IM_CHEATS
static uint8_t k2_cheat_key;
static uint8_t k2_cheat_immune;
static uint8_t k2_cheat_special_idx;
#endif

static void k2_poll_keys(void)
{
    while (!(BYTE_AT(K2_PS2_STAT) & 1u)) {
        uint8_t sc = BYTE_AT(K2_PS2_DATA);
        uint8_t bit = 0u;
        if (sc == 0xe0u) { k2_ps2_ext = 1u; continue; }
        if (sc == 0xf0u) { k2_ps2_rel = 1u; continue; }
        if (k2_ps2_ext != 0u) {
            if (sc == 0x75u) bit = IM_JOY_UP;
            else if (sc == 0x72u) bit = IM_JOY_DOWN;
            else if (sc == 0x6bu) bit = IM_JOY_LEFT;
            else if (sc == 0x74u) bit = IM_JOY_RIGHT;
        } else {
            if (sc == 0x1du) bit = IM_JOY_UP;         /* W */
            else if (sc == 0x1bu) bit = IM_JOY_DOWN;  /* S */
            else if (sc == 0x1cu) bit = IM_JOY_LEFT;  /* A */
            else if (sc == 0x23u) bit = IM_JOY_RIGHT; /* D */
            else if (sc == 0x29u || sc == 0x5au) {    /* Space / Enter */
                bit = IM_JOY_FIRE;
                if (k2_ps2_rel == 0u) k2_key_fire_edge = 1u;
            } else if (sc == 0x2du && k2_ps2_rel == 0u) {
                k2_key_reset = 1u;                    /* R */
            }
#if IM_CHEATS
            else if (k2_ps2_rel == 0u) {
                if (sc == 0x54u || sc == 0x5bu || sc == 0x34u ||
                    sc == 0x4du || sc == 0x44u || sc == 0x42u) {
                    k2_cheat_key = sc;
                }
            }
#endif
        }
        if (bit != 0u) {
            if (k2_ps2_rel != 0u) k2_joy_held &= (uint8_t)~bit;
            else k2_joy_held |= bit;
        }
        k2_ps2_ext = 0u;
        k2_ps2_rel = 0u;
    }
}

/* --- Scanline-locked 31.5 kHz 1-bit Delta-Sigma PDM ESS Speech ($D6A0) ---
 * Pre-rendered 7,875 Hz (31,500 / 4) 8-bit centered PCM lives in Banks 4..6. */
static void k2_play_speech(uint8_t phrase, uint8_t skippable)
{
    uint16_t doff;
    uint8_t bank;
    uint16_t off;
    uint16_t len_lo;
    uint8_t len_hi;
    uint8_t prev_ln;
    int16_t pdm_err = 0;

    if (phrase >= 8u) return;
    k2_psg_silence();
    doff = (uint16_t)(K2_OFF_ESS_DIR + ((uint16_t)phrase << 3));
    off = (uint16_t)eb_peek_far(K2_B_VRAM, doff)
        | ((uint16_t)eb_peek_far(K2_B_VRAM, (uint16_t)(doff + 1u)) << 8);
    bank = eb_peek_far(K2_B_VRAM, (uint16_t)(doff + 2u));
    len_lo = (uint16_t)eb_peek_far(K2_B_VRAM, (uint16_t)(doff + 3u))
           | ((uint16_t)eb_peek_far(K2_B_VRAM, (uint16_t)(doff + 4u)) << 8);
    len_hi = eb_peek_far(K2_B_VRAM, (uint16_t)(doff + 5u));
    prev_ln = BYTE_AT(K2_RASTER_LO);

    while (len_lo != 0u || len_hi != 0u) {
        int16_t samp = (int16_t)eb_peek_far(bank, off) - 128;
        uint8_t sub;
        for (sub = 0u; sub < 4u; ++sub) {
            uint8_t ln;
            do { ln = BYTE_AT(K2_RASTER_LO); } while (ln == prev_ln);
            prev_ln = ln;
            pdm_err += samp;
            if (pdm_err >= 0) {
                BYTE_AT(K2_PIEZO) = 0x10u;
                pdm_err -= 128;
            } else {
                BYTE_AT(K2_PIEZO) = 0x00u;
                pdm_err += 128;
            }
        }
        ++off;
        if (off == 0u) ++bank;
        if (len_lo == 0u) --len_hi;
        --len_lo;
        if (skippable != 0u && (len_lo & 0x3fu) == 0u) {
            k2_poll_keys();
            if (k2_key_fire_edge != 0u || k2_key_reset != 0u) break;
        }
    }
    BYTE_AT(K2_PIEZO) = 0x00u;
    BYTE_AT(K2_PENDING) = 2u;
}

/* --- TinyVicky Hardware Tilemap, CLUTs, Dynamic Tile Patches & Matte --- */
static uint8_t k2_title_active;
static uint8_t k2_intro_active;
static uint8_t k2_elvin_active;
static uint8_t k2_score_decorated;
static uint8_t k2_death_stage_timer;
static uint32_t k2_erode_rng = 0x12345678u;

/* Bank-0 dirty caches (~3.6 KiB BSS -> zero far-memory overhead on idle frames). */
static uint8_t k2_shad_scr[1000];
static uint8_t k2_shad_col[1000];
static uint8_t k2_pocket_prev[IM_WORK_BYTES];
static uint8_t k2_simon_prev[144];
static uint8_t k2_spr_tmp[576];
static uint8_t k2_tile_tmp[64];

static uint8_t k2_clut_bg[6]; /* 0..2 = upper bg0..2, 3..5 = lower bg0..2 */
static uint8_t k2_tset_up_cur;
static uint8_t k2_tset_lo_cur;
static uint8_t k2_last_split;
static uint8_t k2_footer_drawn;
static uint8_t k2_footer_blink_c;
static uint8_t k2_pocket_mode_c;
static uint8_t k2_simon_patched;
static uint8_t k2_static_clean;
static uint8_t k2_prev_elev_x;
static uint8_t k2_prev_elev_y;
static uint8_t k2_prev_in_room;
static uint8_t k2_pocket_dirty;
static uint8_t k2_room_scan_row;

/* Precomputed TinyVicky tile attr byte for C64 color RAM (0..15), upper/lower zone. */
static const uint8_t k2_attr_up[16] = {
    0x00u, 0x08u, 0x10u, 0x18u, 0x01u, 0x09u, 0x11u, 0x19u,
    0x02u, 0x0au, 0x12u, 0x1au, 0x03u, 0x0bu, 0x13u, 0x1bu
};
static const uint8_t k2_attr_lo[16] = {
    0x04u, 0x0cu, 0x14u, 0x1cu, 0x05u, 0x0du, 0x15u, 0x1du,
    0x06u, 0x0eu, 0x16u, 0x1eu, 0x07u, 0x0fu, 0x17u, 0x1fu
};

static void k2_set_clut_entry(uint8_t clut, uint8_t idx, uint8_t c64_col)
{
    uint16_t dst = (uint16_t)(0xd000u + ((uint16_t)clut << 10) + ((uint16_t)idx << 2));
    uint8_t p = (uint8_t)((c64_col & 0x0fu) * 3u);
    BYTE_AT(K2_IO_PAGE) = 1u;
    BYTE_AT(dst) = k2_c64_bgr[p];
    BYTE_AT((uint16_t)(dst + 1u)) = k2_c64_bgr[p + 1u];
    BYTE_AT((uint16_t)(dst + 2u)) = k2_c64_bgr[p + 2u];
    BYTE_AT((uint16_t)(dst + 3u)) = 0xffu;
    BYTE_AT(K2_IO_PAGE) = 0u;
}

static void k2_sync_bg_clut(uint8_t slot, uint8_t c64_col)
{
    uint8_t pen = (slot < 3u) ? (uint8_t)(1u + slot) : (uint8_t)(11u + (slot - 3u));
    c64_col &= 0x0fu;
    if (k2_clut_bg[slot] != c64_col) {
        uint8_t c;
        k2_clut_bg[slot] = c64_col;
        for (c = 0u; c < 4u; ++c) {
            k2_set_clut_entry(c, pen, c64_col);
        }
    }
}

static void k2_bind_tilesets(uint8_t up_vid_bank, uint8_t lo_vid_bank)
{
    if (up_vid_bank != k2_tset_up_cur) {
        uint8_t i;
        k2_tset_up_cur = up_vid_bank;
        for (i = 0u; i < 4u; ++i) {
            uint16_t r = (uint16_t)(K2_TSET + ((uint16_t)i << 2));
            WORD_AT(r) = (uint16_t)((uint16_t)i << 14);
            BYTE_AT((uint16_t)(r + 2u)) = up_vid_bank;
            BYTE_AT((uint16_t)(r + 3u)) = 0u;
        }
    }
    if (lo_vid_bank != k2_tset_lo_cur) {
        uint8_t i;
        k2_tset_lo_cur = lo_vid_bank;
        for (i = 0u; i < 4u; ++i) {
            uint16_t r = (uint16_t)(K2_TSET + ((uint16_t)(4u + i) << 2));
            WORD_AT(r) = (uint16_t)((uint16_t)i << 14);
            BYTE_AT((uint16_t)(r + 2u)) = lo_vid_bank;
            BYTE_AT((uint16_t)(r + 3u)) = 0u;
        }
    }
}

static void k2_invalidate_screen(void)
{
    k2_dma_fill(0u, (uint16_t)k2_shad_scr, 1000u, 0xffu);
    k2_dma_fill(0u, (uint16_t)k2_shad_col, 1000u, 0xffu);
    k2_static_clean = 0u;
    k2_pocket_dirty = 1u;
}

/* Expand one 8-byte C64 glyph into a 64-byte linear TinyVicky 8x8 tile and DMA to Window 1. */
static void k2_upload_tile_hr(uint8_t dst_cpu_bank, uint8_t tile, const uint8_t *glyph, uint8_t bg_pen)
{
    uint16_t t_off = (uint16_t)((uint16_t)tile << 6);
    uint8_t y, b, i = 0u;

    /* Hi-Res Low (fg = pen 5) */
    for (y = 0u; y < 8u; ++y) {
        uint8_t bits = glyph[y];
        for (b = 0u; b < 8u; ++b) {
            k2_tile_tmp[i++] = (bits & 0x80u) ? 5u : bg_pen;
            bits <<= 1;
        }
    }
    k2_dma_copy(0u, (uint16_t)k2_tile_tmp, dst_cpu_bank, t_off, 64u);

    /* Hi-Res High (fg = pen 6) */
    for (i = 0u; i < 64u; ++i) {
        if (k2_tile_tmp[i] == 5u) k2_tile_tmp[i] = 6u;
    }
    k2_dma_copy(0u, (uint16_t)k2_tile_tmp, dst_cpu_bank, (uint16_t)(0x4000u + t_off), 64u);
}

static void k2_upload_tile_all4(uint8_t dst_cpu_bank, uint8_t tile, const uint8_t *glyph,
                                uint8_t bg0, uint8_t bg1, uint8_t bg2)
{
    uint16_t t_off = (uint16_t)((uint16_t)tile << 6);
    uint8_t y, p, i = 0u;
    uint8_t pens[4];

    k2_upload_tile_hr(dst_cpu_bank, tile, glyph, bg0);

    pens[0] = bg0; pens[1] = bg1; pens[2] = bg2; pens[3] = 5u;
    for (y = 0u; y < 8u; ++y) {
        uint8_t bits = glyph[y];
        for (p = 0u; p < 4u; ++p) {
            uint8_t c = pens[bits >> 6];
            k2_tile_tmp[i++] = c;
            k2_tile_tmp[i++] = c;
            bits <<= 2;
        }
    }
    k2_dma_copy(0u, (uint16_t)k2_tile_tmp, dst_cpu_bank, (uint16_t)(0x8000u + t_off), 64u);
    for (i = 0u; i < 64u; ++i) {
        if (k2_tile_tmp[i] == 5u) k2_tile_tmp[i] = 6u;
    }
    k2_dma_copy(0u, (uint16_t)k2_tile_tmp, dst_cpu_bank, (uint16_t)(0xc000u + t_off), 64u);
}

/* Draw or clear the 1-row attract-mode credits footer on Bitmap 0 (y = 212..219). */
static void k2_footer_clear(void)
{
    if (k2_footer_drawn != 0u) {
        /* y = 212..219 spans $03:0900..$03:12FF (2,560 bytes in Bank 3). */
        k2_dma_fill(K2_B_VRAM, 0x0900u, 2560u, 0u);
        k2_footer_drawn = 0u;
    }
}

static void k2_footer_draw(void)
{
    uint8_t col, py, px;
    uint16_t dst_base = 0x0900u; /* (212 * 320) - 65536 = 2304 = 0x0900 in Bank 3 */
    if (k2_footer_drawn != 0u) return;
    k2_dma_fill(K2_B_VRAM, dst_base, 2560u, 33u); /* solid blue bar */
    for (col = 0u; col < 40u; ++col) {
        uint8_t tile = im_screen[960u + col];
        uint8_t pen = (col >= 29u) ? 35u : 34u;
        uint16_t goff = (uint16_t)(K2_OFF_VIC + 0x0800u + ((uint16_t)tile << 3));
        if (tile == IM_BLANK_TILE) continue;
        for (py = 0u; py < 8u; ++py) {
            uint8_t bits = eb_peek_far(K2_B_VRAM, (uint16_t)(goff + py));
            uint16_t d = (uint16_t)(dst_base + (uint16_t)py * 320u + ((uint16_t)col << 3));
            for (px = 0u; px < 8u; ++px) {
                if (bits & 0x80u) eb_poke_far(K2_B_VRAM, (uint16_t)(d + px), pen);
                bits <<= 1;
            }
        }
    }
    k2_footer_drawn = 1u;
    k2_footer_blink_c = 0xffu;
}

static void k2_setup_display(void)
{
    uint8_t c, i;

    /* Populate CLUTs 0..3:
     *   0 = transparent, 1..3 = upper bg0..2, 5 = fg 0..3, 6 = fg 4..7,
     *   11..13 = lower bg0..2. CLUT 0 also carries fixed C64 colors 17..32 for sprites,
     *   16 = black matte, 33..35 = attract footer (blue, cyan, blink). */
    for (c = 0u; c < 4u; ++c) {
        k2_set_clut_entry(c, 0u, 0u);
        k2_set_clut_entry(c, 5u, c);
        k2_set_clut_entry(c, 6u, (uint8_t)(4u + c));
    }
    k2_set_clut_entry(0u, 16u, 0u);
    for (i = 0u; i < 16u; ++i) {
        k2_set_clut_entry(0u, (uint8_t)(17u + i), i);
    }
    k2_set_clut_entry(0u, 33u, 6u);
    k2_set_clut_entry(0u, 34u, 3u);
    k2_set_clut_entry(0u, 35u, 7u);
    for (i = 0u; i < 6u; ++i) k2_clut_bg[i] = 0xffu;

    /* Build Layer 0 Bitmap 0 matte ($020000..$032BFF):
     *   y =   0.. 19 (6,400 B): opaque black (16)
     *   y =  20..219 (64,000 B): transparent (0)
     *   y = 220..239 (6,400 B): opaque black (16) */
    k2_dma_fill(K2_B_BM0, 0x0000u, 6400u, 16u);
    k2_dma_fill(K2_B_BM0, 6400u, 59136u, 0u);
    k2_dma_fill(K2_B_VRAM, 0x0000u, 4864u, 0u);
    k2_dma_fill(K2_B_VRAM, 4864u, 6400u, 16u);

    /* Clear Tile Map 0 ($033000, 40x28 x 2B = 2,240 B) and Bank-0 shadow caches. */
    k2_dma_fill(K2_B_VRAM, K2_OFF_MAP0, 2240u, 0u);
    k2_invalidate_screen();
    k2_dma_copy(K2_B_VRAM, (uint16_t)(K2_OFF_VIC + 0x1000u), 0u, (uint16_t)k2_simon_prev, 144u);
    {
        uint16_t k;
        for (k = 0u; k < IM_WORK_BYTES; ++k) k2_pocket_prev[k] = 0u;
    }
    k2_tset_up_cur = 0xffu;
    k2_tset_lo_cur = 0xffu;
    k2_last_split = 0xffu;
    k2_footer_drawn = 0u;
    k2_pocket_mode_c = 0u;
    k2_simon_patched = 0u;
    k2_static_clean = 0u;
    k2_prev_elev_x = 0xffu;
    k2_prev_elev_y = 0xffu;
    k2_prev_in_room = 0xffu;
    k2_pocket_dirty = 1u;
    k2_room_scan_row = 0u;

    /* Initialize $36 minimap cursor sprite (2x3 dot) in Bank 3 scratch once. */
    k2_dma_fill(K2_B_VRAM, (uint16_t)(K2_OFF_SPR_SCRAT + 192u), 64u, 0u);
    eb_poke_far(K2_B_VRAM, (uint16_t)(K2_OFF_SPR_SCRAT + 192u + 0u), 0xc0u);
    eb_poke_far(K2_B_VRAM, (uint16_t)(K2_OFF_SPR_SCRAT + 192u + 3u), 0xc0u);
    eb_poke_far(K2_B_VRAM, (uint16_t)(K2_OFF_SPR_SCRAT + 192u + 6u), 0xc0u);

    /* Disable all 64 hardware sprites. */
    for (i = 0u; i < 64u; ++i) {
        BYTE_AT(K2_SPRITES + ((uint16_t)i << 3)) = 0u;
    }

    /* Configure Bitmap 0 (Layer 0) and Tile Map 0 (Layer 1, 8x8, 40x28, scroll_y = 4px). */
    BYTE_AT(K2_MODE) = 0x00u;
    BYTE_AT(K2_BG_COLOR) = 0x00u;
    BYTE_AT(K2_BG_COLOR + 1u) = 0x00u;
    BYTE_AT(K2_BG_COLOR + 2u) = 0x00u;

    WORD_AT(K2_BM0 + 1u) = 0x0000u;
    BYTE_AT(K2_BM0 + 3u) = K2_B_BM0;
    BYTE_AT(K2_BM0) = 0x01u;

    WORD_AT(K2_MAP0 + 1u) = K2_OFF_MAP0;
    BYTE_AT(K2_MAP0 + 3u) = K2_B_VRAM;
    WORD_AT(K2_MAP0 + 4u) = 40u;
    WORD_AT(K2_MAP0 + 6u) = 28u;
    WORD_AT(K2_MAP0 + 8u) = 0u;
    WORD_AT(K2_MAP0 + 10u) = 8u; /* 8 >> 1 = 4px -> map row 3 starts at y = 20 */
    BYTE_AT(K2_MAP0) = 0x11u;    /* Enable + 8x8 tiles */

    WORD_AT(K2_LAYERS) = 0x0740u; /* Layer 0 = Bitmap 0, Layer 1 = Map 0, Layer 2 = Off */
    BYTE_AT(K2_MASTER) = 0x3cu;   /* Graphics + Bitmap + Tiles + Sprites */
    BYTE_AT(K2_COMPARE) = 1u;     /* Enable line-0 SOF pending flag */
}

/* --- Compact 1984 US Epyx Title + Blended 3-Hallway Attract Mode --- */
typedef struct {
    uint8_t bg0, bg1, bg2, plat_col, rob_a, rob_b;
} k2_attract_pal_t;

static const k2_attract_pal_t k2_attract_pals[4] = {
    { 0x07u, 0x01u, 0x0eu, 0x0eu, 0x02u, 0x07u },
    { 0x03u, 0x01u, 0x0eu, 0x0fu, 0x04u, 0x02u },
    { 0x05u, 0x01u, 0x0eu, 0x0bu, 0x02u, 0x0au },
    { 0x07u, 0x0fu, 0x02u, 0x0cu, 0x06u, 0x0eu }
};

enum {
    K2_CREDITS_SCENE = 3u,
    KA_END = 0u, KA_RUN_TO = 1u, KA_PAUSE = 2u, KA_FACE = 3u,
    KA_SEARCH = 4u, KA_JUMP_ROB = 5u, KA_ZAP = 6u, KA_EXIT = 7u
};

typedef struct { uint8_t op, arg, param; } k2_act_t;

static const k2_act_t k2_script_0[] = {
    { KA_RUN_TO, 44u, 0u }, { KA_PAUSE, 36u, 0u },
    { KA_RUN_TO, 52u, 0u }, { KA_PAUSE, 16u, 0u }, { KA_SEARCH, 50u, 0u }, { KA_PAUSE, 20u, 0u },
    { KA_RUN_TO, 95u, 0u }, { KA_PAUSE, 22u, 0u },
    { KA_RUN_TO, 82u, 0u }, { KA_PAUSE, 16u, 0u }, { KA_SEARCH, 120u, 1u },
    { KA_FACE, 0u, 0u }, { KA_PAUSE, 24u, 0u }, { KA_EXIT, 0u, 0u }, { KA_END, 0u, 0u }
};

static const k2_act_t k2_script_1[] = {
    { KA_RUN_TO, 36u, 0u }, { KA_PAUSE, 40u, 0u },
    { KA_RUN_TO, 58u, 0u }, { KA_PAUSE, 22u, 0u },
    { KA_RUN_TO, 44u, 0u }, { KA_FACE, 0u, 0u }, { KA_PAUSE, 28u, 0u },
    { KA_JUMP_ROB, 0u, 0u }, { KA_PAUSE, 36u, 0u },
    { KA_FACE, 1u, 0u }, { KA_PAUSE, 24u, 0u },
    { KA_RUN_TO, 114u, 0u }, { KA_PAUSE, 16u, 0u }, { KA_SEARCH, 60u, 0u },
    { KA_FACE, 0u, 0u }, { KA_PAUSE, 20u, 0u }, { KA_EXIT, 0u, 0u }, { KA_END, 0u, 0u }
};

static const k2_act_t k2_script_2[] = {
    { KA_RUN_TO, 32u, 0u }, { KA_PAUSE, 40u, 0u },
    { KA_RUN_TO, 46u, 0u }, { KA_PAUSE, 22u, 0u },
    { KA_RUN_TO, 35u, 0u }, { KA_FACE, 0u, 0u }, { KA_PAUSE, 26u, 0u },
    { KA_JUMP_ROB, 0u, 0u }, { KA_PAUSE, 40u, 0u },
    { KA_RUN_TO, 96u, 0u }, { KA_PAUSE, 24u, 0u },
    { KA_ZAP, 105u, 0u }, { KA_END, 0u, 0u }
};

static const k2_act_t *const k2_scripts[3] = { k2_script_0, k2_script_1, k2_script_2 };

static uint16_t k2_title_tick, k2_title_scene_tick;
static uint8_t k2_title_scene, k2_title_loop, k2_title_cmd, k2_title_phase, k2_title_wait, k2_title_div;
static uint16_t k2_title_ax[3];
static uint8_t k2_title_ay[3];
static uint8_t k2_title_dir, k2_title_pose, k2_title_death_timer;
static uint8_t k2_title_bg0, k2_title_bg1, k2_title_bg2;
static uint16_t k2_title_rob_x[2];
static uint8_t k2_title_rob_img[2], k2_title_rob_dir[2], k2_title_rob_en;
static uint8_t k2_title_rob_a, k2_title_rob_b, k2_title_plasma;

static void k2_title_set_standing(uint16_t x)
{
    k2_title_ax[0] = x;
    k2_title_ax[1] = x;
    k2_title_ax[2] = x;
    k2_title_ay[1] = 0xc2u;
    k2_title_ay[0] = 0xceu;
    k2_title_ay[2] = 0xd7u;
}

static void k2_title_stamp_prop(uint8_t fcol, uint8_t fid)
{
    uint8_t w = (uint8_t)(im_furn_w[fid] + 1u);
    uint8_t h = (uint8_t)((im_furn_cnt[fid] + 1u) / w);
    (void)im_stamp_furniture(im_screen, (uint8_t)(23u - h), fcol, fid, 0u, 1u);
}

static void k2_title_sync_sprites(void)
{
    uint8_t i, img;
    if (k2_title_scene >= K2_CREDITS_SCENE) {
        im_sprites.enabled = 0u;
        return;
    }
    im_sprites.enabled = 0u;
    im_sprites.multicolor = 0xf0u;
    im_sprites.expand_x = 0x00u;
    im_sprites.expand_y = 0x00u;
    im_sprites.x_msb = 0x00u;
    im_sprites.flip_x = (k2_title_dir == 0u) ? 0x0eu : 0x00u;
    im_state.spr_shared_col = 0x01u;
    im_state.spr_mc2_color = 0x00u;

    if (!(k2_title_scene == 2u && k2_title_phase == 3u)) {
        img = im_pose_spr_img[k2_title_pose];
        im_sprites.enabled |= 0x0eu;
        if (k2_title_death_timer > 6u) {
            uint8_t fl = ((k2_title_tick & 2u) != 0u) ? 0x01u
                       : ((k2_title_tick & 4u) != 0u) ? 0x03u : 0x00u;
            im_sprites.color[1] = 0x01u;
            im_sprites.color[2] = fl;
            im_sprites.color[3] = fl;
        } else {
            im_sprites.color[1] = 0x01u;
            im_sprites.color[2] = 0x00u;
            im_sprites.color[3] = 0x00u;
        }
        if (k2_title_pose >= 0x14u && k2_title_pose < 0x1au) {
            im_sprites.enabled &= 0xfbu;
        } else {
            im_sprites.image[2] = img;
            ++img;
        }
        im_sprites.image[3] = img;
        ++img;
        if (k2_title_pose >= 0x07u && k2_title_pose < 0x0eu) ++img;
        im_sprites.image[1] = img;
        for (i = 0u; i < 3u; ++i) {
            uint8_t s = (uint8_t)(1u + i);
            im_sprites.x_lo[s] = (uint8_t)k2_title_ax[i];
            if ((k2_title_ax[i] & 0x0100u) != 0u) im_sprites.x_msb |= im_bit_mask[s];
            im_sprites.y[s] = k2_title_ay[i];
        }
    }

    for (i = 0u; i < 2u; ++i) {
        if ((k2_title_rob_en & (uint8_t)(1u << i)) != 0u) {
            uint8_t s = (uint8_t)(4u + i);
            uint16_t rx = k2_title_rob_x[i];
            im_sprites.enabled |= im_bit_mask[s];
            im_sprites.x_lo[s] = (uint8_t)rx;
            if ((rx & 0x0100u) != 0u) im_sprites.x_msb |= im_bit_mask[s];
            im_sprites.y[s] = 0xd5u;
            im_sprites.image[s] = k2_title_rob_img[i];
            im_sprites.color[s] = ((k2_title_tick & 8u) != 0u) ? k2_title_rob_a : k2_title_rob_b;
        }
    }

    if (k2_title_plasma != 0u) {
        uint16_t bx = (uint16_t)(k2_title_rob_x[1] - 44u);
        im_sprites.enabled |= 0x01u;
        im_sprites.expand_x |= 0x01u;
        im_sprites.multicolor &= 0xfeu;
        im_sprites.x_lo[0] = (uint8_t)bx;
        if ((bx & 0x0100u) != 0u) im_sprites.x_msb |= 0x01u;
        im_sprites.y[0] = 0xd5u;
        im_sprites.image[0] = (uint8_t)(0x14u + ((k2_title_tick >> 1) & 3u));
        im_sprites.color[0] = ((k2_title_tick & 4u) != 0u) ? 0x01u : 0x06u;
    }
}

static void k2_title_generate_scene(uint8_t scene)
{
    uint8_t r, c;
    const k2_attract_pal_t *pal = &k2_attract_pals[(scene + k2_title_loop) & 3u];

    k2_title_scene = scene;
    k2_title_scene_tick = 0u;
    k2_title_cmd = 0u;
    k2_title_phase = 0u;
    k2_title_wait = 0u;
    k2_title_death_timer = 0u;
    k2_death_stage_timer = 0u;
    k2_title_rob_en = 0u;
    k2_title_plasma = 0u;
    k2_title_rob_dir[0] = 0u;
    k2_title_rob_dir[1] = 0u;

    k2_dma_copy(K2_B_VRAM, K2_OFF_TITLE_SCR, 0u, (uint16_t)im_screen, 1000u);
    k2_dma_copy(K2_B_VRAM, K2_OFF_TITLE_COL, 0u, (uint16_t)im_color, 1000u);
    im_state.in_room = 1u;
    im_state.charset_sel = 0u;
    im_state.bg_color = 0x06u;
    im_state.bg1_color = 0x0cu;
    im_state.bg2_color = 0x0fu;
    k2_invalidate_screen();

    if (scene >= K2_CREDITS_SCENE) {
        im_sprites.enabled = 0u;
        k2_footer_clear();
        return;
    }

    k2_title_bg0 = pal->bg0;
    k2_title_bg1 = pal->bg1;
    k2_title_bg2 = pal->bg2;
    k2_title_rob_a = pal->rob_a;
    k2_title_rob_b = pal->rob_b;

    for (r = 17u; r < 23u; ++r) {
        uint16_t o = im_rowcol_off(r, 0u);
        for (c = 0u; c < 40u; ++c) {
            im_screen[o + c] = IM_BLANK_TILE;
            im_color[o + c] = pal->plat_col;
        }
        if (r == 17u) { im_screen[o] = 0x47u; im_screen[o + 39u] = 0x48u; }
        else if (scene == 2u) { im_screen[o + 39u] = 0x48u; }
    }
    for (c = 0u; c < 40u; ++c) {
        im_screen[920u + c] = ((c & 1u) == 0u) ? 0x45u : 0x46u;
        im_color[920u + c] = pal->plat_col;
        im_screen[960u + c] = IM_BLANK_TILE;
        im_color[960u + c] = 0x03u;
    }
    im_screen[920u] = 0x47u;
    im_screen[959u] = 0x48u;
    im_end_puts(961u, "DENNIS CASWELL  1984 EPYX", 0x03u);
    im_end_puts(989u, "PRESS FIRE", 0x07u);
    k2_footer_drawn = 0u;

    k2_title_set_standing(0x18u);
    k2_title_dir = 0u;
    k2_title_pose = 0x0du;
    if (scene == 0u) {
        k2_title_stamp_prop(4u, 0u);
        k2_title_stamp_prop(10u, 5u);
        k2_title_stamp_prop(18u, 1u);
        k2_title_stamp_prop(26u, 8u);
        k2_title_stamp_prop(35u, 16u);
    } else if (scene == 1u) {
        k2_title_stamp_prop(3u, 20u);
        k2_title_stamp_prop(9u, 7u);
        k2_title_stamp_prop(22u, 2u);
        k2_title_stamp_prop(29u, 17u);
        k2_title_stamp_prop(36u, 9u);
        k2_title_rob_en = 0x01u;
        k2_title_rob_x[0] = 224u;
        k2_title_rob_img[0] = 0xc6u;
    } else {
        k2_title_stamp_prop(3u, 11u);
        k2_title_stamp_prop(10u, 10u);
        k2_title_stamp_prop(21u, 6u);
        k2_title_stamp_prop(28u, 22u);
        k2_title_stamp_prop(35u, 23u);
        k2_title_rob_en = 0x03u;
        k2_title_rob_x[0] = 156u;
        k2_title_rob_img[0] = 0xc6u;
        k2_title_rob_x[1] = 264u;
        k2_title_rob_img[1] = 0xc6u;
    }
    k2_title_sync_sprites();
}

static void k2_title_open(void)
{
    k2_title_active = 1u;
    k2_title_tick = 0u;
    k2_title_loop = 0u;
    k2_title_generate_scene(K2_CREDITS_SCENE);
}

static void k2_title_next_cmd(void)
{
    ++k2_title_cmd;
    k2_title_phase = 0u;
    k2_title_wait = 0u;
}

static void k2_title_step(void)
{
    uint8_t anim_step;
    const k2_act_t *cmd;

    ++k2_title_tick;
    ++k2_title_scene_tick;
    if (k2_title_scene >= K2_CREDITS_SCENE) {
        if (k2_title_scene_tick >= 480u) {
            k2_title_generate_scene(0u);
        }
        return;
    }

    /* Blink PRESS FIRE via single CLUT 0 entry 35 (zero cell redraws). */
    {
        uint8_t blink = ((k2_title_tick & 0x10u) == 0u) ? 0x07u : 0x01u;
        if (blink != k2_footer_blink_c) {
            k2_footer_blink_c = blink;
            k2_set_clut_entry(0u, 35u, blink);
        }
    }

    anim_step = 0u;
    if (++k2_title_div >= 3u) {
        k2_title_div = 0u;
        anim_step = 1u;
    }
    cmd = &k2_scripts[k2_title_scene][k2_title_cmd];

    if ((k2_title_rob_en & 0x01u) != 0u && (k2_title_tick & 1u) == 0u) {
        if (cmd->op == KA_JUMP_ROB) {
            if (k2_title_ax[0] < k2_title_rob_x[0] + 20u) {
                if (k2_title_rob_img[0] < 0xc6u) {
                    if ((k2_title_tick & 3u) == 0u) ++k2_title_rob_img[0];
                } else if (k2_title_rob_x[0] > 88u) {
                    --k2_title_rob_x[0];
                }
            } else if ((k2_title_tick & 7u) == 0u && k2_title_rob_img[0] > 0xc0u) {
                --k2_title_rob_img[0];
            }
        } else if (k2_title_ax[0] > k2_title_rob_x[0] + 30u) {
            if ((k2_title_tick & 7u) == 0u && k2_title_rob_img[0] > 0xc0u) --k2_title_rob_img[0];
        } else if (k2_title_rob_dir[0] == 0u) {
            if (k2_title_rob_img[0] < 0xc6u) {
                if ((k2_title_tick & 7u) == 0u) ++k2_title_rob_img[0];
            } else if (k2_title_rob_x[0] > 140u) {
                --k2_title_rob_x[0];
            } else {
                k2_title_rob_dir[0] = 1u;
            }
        } else {
            if (k2_title_rob_img[0] > 0xc0u) {
                if ((k2_title_tick & 7u) == 0u) --k2_title_rob_img[0];
            } else if (k2_title_rob_x[0] < 236u) {
                ++k2_title_rob_x[0];
            } else {
                k2_title_rob_dir[0] = 0u;
            }
        }
    }

    if (cmd->op == KA_RUN_TO) {
        uint16_t target = (uint16_t)cmd->arg << 1;
        if (k2_title_ax[0] == target) {
            k2_title_pose = 0x0eu;
            k2_title_next_cmd();
        } else if (anim_step != 0u) {
            uint8_t want = (target < k2_title_ax[0]) ? 1u : 0u;
            if (k2_title_dir != want) { k2_title_dir = want; k2_title_pose = 0x0du; }
            else k2_title_pose = (k2_title_pose == 0u || k2_title_pose >= 0x0eu) ? 0x0du : (uint8_t)(k2_title_pose - 1u);
            if (want == 0u) {
                uint16_t nx = (uint16_t)(k2_title_ax[0] + 5u);
                if (nx >= target) { k2_title_set_standing(target); k2_title_pose = 0x0eu; k2_title_next_cmd(); }
                else k2_title_set_standing(nx);
            } else {
                if (k2_title_ax[0] <= (uint16_t)(target + 5u)) { k2_title_set_standing(target); k2_title_pose = 0x0eu; k2_title_next_cmd(); }
                else k2_title_set_standing((uint16_t)(k2_title_ax[0] - 5u));
            }
        }
    } else if (cmd->op == KA_PAUSE || cmd->op == KA_FACE) {
        if (cmd->op == KA_FACE) k2_title_dir = cmd->arg;
        k2_title_pose = 0x0eu;
        if (k2_title_phase == 0u) { k2_title_phase = 1u; k2_title_wait = (cmd->op == KA_FACE) ? 12u : cmd->arg; }
        else if (k2_title_wait > 0u) --k2_title_wait;
        else k2_title_next_cmd();
    } else if (cmd->op == KA_SEARCH) {
        k2_title_pose = 0x0fu;
        if (cmd->param != 0u) {
            uint8_t cc = ((k2_title_tick & 8u) != 0u) ? 0x0du : ((k2_title_tick & 4u) != 0u) ? 0x0bu : 0x09u;
            im_color[818u] = cc;
            im_color[819u] = cc;
        }
        if (k2_title_phase == 0u) { k2_title_phase = 1u; k2_title_wait = cmd->arg; }
        else if (k2_title_wait > 0u) --k2_title_wait;
        else { k2_title_pose = 0x0eu; k2_title_next_cmd(); }
    } else if (cmd->op == KA_JUMP_ROB) {
        k2_title_dir = 0u;
        if (anim_step != 0u) {
            if (k2_title_pose >= 0x10u) {
                uint8_t idx = (uint8_t)(k2_title_pose - 0x10u);
                int16_t dx12 = (int16_t)(int8_t)im_jump_dx12[idx];
                int16_t dx3 = (int16_t)(int8_t)im_jump_dx3[idx];
                k2_title_ay[0] = (uint8_t)(k2_title_ay[0] + im_jump_dy1[idx]);
                k2_title_ay[1] = (uint8_t)(k2_title_ay[1] + im_jump_dy2[idx]);
                k2_title_ay[2] = (uint8_t)(k2_title_ay[2] + im_jump_dy3[idx]);
                k2_title_ax[0] = (uint16_t)((int16_t)k2_title_ax[0] + dx12);
                k2_title_ax[1] = (uint16_t)((int16_t)k2_title_ax[1] + dx12);
                k2_title_ax[2] = (uint16_t)((int16_t)k2_title_ax[2] + dx3);
                --k2_title_pose;
                if (k2_title_pose < 0x10u) {
                    k2_title_pose = 0x0eu;
                    k2_title_set_standing(k2_title_ax[0]);
                    k2_title_next_cmd();
                }
            } else {
                k2_title_pose = (k2_title_pose == 0u || k2_title_pose >= 0x0eu) ? 0x0du : (uint8_t)(k2_title_pose - 1u);
                k2_title_set_standing((uint16_t)(k2_title_ax[0] + 5u));
                if (k2_title_rob_x[0] > k2_title_ax[0] && (k2_title_rob_x[0] - k2_title_ax[0]) <= 54u) {
                    k2_title_pose = 0x1bu;
                    k2_title_phase = 1u;
                } else if (k2_title_ax[0] >= 310u) {
                    k2_title_pose = 0x0eu;
                    k2_title_next_cmd();
                }
            }
        }
    } else if (cmd->op == KA_ZAP) {
        uint16_t zx = (uint16_t)cmd->arg << 1;
        if (k2_title_phase == 0u) {
            k2_title_dir = 0u;
            if (anim_step != 0u) {
                k2_title_pose = (k2_title_pose == 0u || k2_title_pose >= 0x0eu) ? 0x0du : (uint8_t)(k2_title_pose - 1u);
                k2_title_set_standing((uint16_t)(k2_title_ax[0] + 5u));
                if (k2_title_ax[0] >= zx) {
                    k2_title_set_standing(zx);
                    k2_title_phase = 2u;
                    k2_title_plasma = 1u;
                    k2_title_death_timer = 78u;
                }
            }
        } else if (k2_title_phase == 2u) {
            if (k2_title_death_timer > 6u) {
                --k2_title_death_timer;
                k2_title_plasma = (k2_title_death_timer > 24u) ? 1u : 0u;
            } else {
                k2_title_death_timer = 0u;
                k2_title_plasma = 0u;
                k2_title_phase = 3u;
                k2_title_wait = 90u;
            }
        } else {
            if (k2_title_wait > 0u) --k2_title_wait;
            else { ++k2_title_loop; k2_title_generate_scene(K2_CREDITS_SCENE); return; }
        }
    } else if (cmd->op == KA_EXIT) {
        k2_title_dir = 0u;
        if (anim_step != 0u) {
            k2_title_pose = (k2_title_pose == 0u || k2_title_pose >= 0x0eu) ? 0x0du : (uint8_t)(k2_title_pose - 1u);
            k2_title_set_standing((uint16_t)(k2_title_ax[0] + 5u));
            if (k2_title_ax[0] >= 332u) {
                k2_title_generate_scene((uint8_t)(k2_title_scene + 1u));
                return;
            }
        }
    }
    k2_title_sync_sprites();
}

/* --- Authentic 1984 5-panel chrome-blue score screen ($B78A..$B9FA) --- */
static void k2_score_put_u8(uint16_t off, uint8_t val)
{
    uint8_t tens = 0u;
    while (val >= 10u) { val = (uint8_t)(val - 10u); ++tens; }
    if (tens != 0u) { im_screen[off] = (uint8_t)(0x8bu + tens); im_color[off] = 0x01u; }
    im_screen[off + 1u] = (uint8_t)(0x8bu + val);
    im_color[off + 1u] = 0x01u;
}

static void k2_score_draw_box(uint8_t top_r, uint8_t bot_r)
{
    uint8_t c, r;
    uint16_t o = im_rowcol_off(top_r, 0u);
    im_screen[o] = 0xc8u; im_screen[o + 1u] = 0xc9u;
    for (c = 2u; c < 38u; ++c) im_screen[o + c] = 0xcau;
    im_screen[o + 38u] = 0xcbu; im_screen[o + 39u] = 0xccu;
    im_screen[o + 4u] = 0xdau; im_screen[o + 6u] = 0xdau; im_screen[o + 8u] = 0xdau;
    im_screen[o + 31u] = 0xdau; im_screen[o + 33u] = 0xdau; im_screen[o + 35u] = 0xdau;
    for (r = (uint8_t)(top_r + 1u); r < bot_r; ++r) {
        o = im_rowcol_off(r, 0u);
        im_screen[o] = 0xcdu;
        im_screen[o + 1u] = (r == (uint8_t)(bot_r - 1u)) ? 0xceu : 0xd8u;
        im_screen[o + 38u] = (r == (uint8_t)(bot_r - 1u)) ? 0xcfu : 0xd7u;
        im_screen[o + 39u] = 0xd0u;
    }
    o = im_rowcol_off(bot_r, 0u);
    im_screen[o] = 0xd1u; im_screen[o + 1u] = 0xd2u;
    for (c = 2u; c < 38u; ++c) im_screen[o + c] = 0xd3u;
    im_screen[o + 38u] = 0xd5u; im_screen[o + 39u] = 0xd6u;
    im_screen[o + 4u] = 0xd4u; im_screen[o + 6u] = 0xd4u; im_screen[o + 8u] = 0xd4u;
    im_screen[o + 31u] = 0xd4u; im_screen[o + 33u] = 0xd4u; im_screen[o + 35u] = 0xd4u;
}

static void k2_score_decorate(void)
{
    uint8_t i;
    uint8_t *sp = im_screen + 549u;
    uint8_t *cp = im_color + 549u;
    im_state.bg_color = 0x00u;
    im_state.bg1_color = 0x03u;
    im_state.bg2_color = 0x0eu;
    im_clear_screen();
    im_fill_buf1000(im_color, 0x09u);
    k2_score_draw_box(0u, 3u);
    k2_score_draw_box(4u, 7u);
    k2_score_draw_box(8u, 10u);
    k2_score_draw_box(11u, 15u);
    k2_score_draw_box(16u, 24u);
    im_end_puts(44u, "PUZZLE PIECES FOUND", 0x07u);
    k2_score_put_u8(73u, im_state.pieces_found);
    im_end_puts(84u, "PASSWORDS FOUND", 0x07u);
    k2_score_put_u8(113u, im_state.codes_found);
    im_end_puts(204u, "PUZZLES SOLVED", 0x07u);
    k2_score_put_u8(233u, im_state.puzzles_solved);
    im_end_puts(365u, im_state.mission_won ? "M I S S I O N  C O M P L E T E" : "M I S S I O N  T E R M I N A T E D",
                im_state.mission_won ? 0x05u : 0x02u);
    im_end_puts(525u, "T O T A L   S C O R E", 0x07u);
    for (i = 3u; i > 0u; ) {
        uint8_t b = im_state.score_bcd[--i];
        *sp++ = (uint8_t)(0x8bu + (b >> 4));
        *sp++ = (uint8_t)(0x8bu + (b & 0x0fu));
        *cp++ = 0x01u;
        *cp++ = 0x01u;
    }
    im_end_puts(729u, "H A L L  O F  F A M E", 0x07u);
    im_end_puts(848u, "PRESS FIRE TO PLAY AGAIN", 0x03u);
    k2_invalidate_screen();
}

/* --- Hardware Sprite Rasterizer (Bank-0 scratch + single DMA) & Pixel-Exact Collision --- */
static uint8_t k2_spr_img_c[8], k2_spr_col_c[8], k2_spr_flg_c[8];
static uint8_t k2_spr_mc1_c, k2_spr_mc2_c;

static uint16_t k2_spr_src_off(uint8_t s, uint8_t img, uint8_t electro)
{
    if (electro != 0u && s >= 1u && s <= 3u) return (uint16_t)(K2_OFF_SPR_SCRAT + ((uint16_t)(s - 1u) << 6));
    if (im_state.in_room == 0u && k2_title_active == 0u) {
        if (img == 0x36u) return (uint16_t)(K2_OFF_SPR_SCRAT + 192u);
        if (img == 0x37u) return (uint16_t)(K2_OFF_SPR_SCRAT + 256u);
    }
    return (uint16_t)(K2_OFF_VIC + ((uint16_t)img << 6));
}

/* Fast Bank-0 24x24 hardware sprite rasterizer + single DMA to Bank 3. */
static void k2_rasterize_sprite_half(uint8_t hw_slot, uint16_t src_o,
                                     uint8_t fg, uint8_t mc, uint8_t flip, uint8_t exp_x,
                                     uint8_t exp_y, uint8_t half)
{
    uint16_t dst_vram = (uint16_t)(K2_OFF_HW_SPR + (uint16_t)hw_slot * 576u);
    uint8_t dy;
    uint8_t c_fg  = (uint8_t)(17u + (fg & 0x0fu));
    uint8_t c_mc1 = (uint8_t)(17u + (im_state.spr_shared_col & 0x0fu));
    uint8_t c_mc2 = (uint8_t)(17u + (im_state.spr_mc2_color & 0x0fu));
    uint8_t raw[64];

    k2_dma_copy(K2_B_VRAM, src_o, 0u, (uint16_t)raw, 64u);
    k2_dma_fill(0u, (uint16_t)k2_spr_tmp, 576u, 0u);

    if (exp_x == 0u && exp_y == 0u) {
        /* Fast 1x1 path (agent 1..3, robots 4..7, orbs, cursor): skip empty bytes completely. */
        uint8_t *row_d = k2_spr_tmp;
        uint8_t ro = 0u;
        if (mc == 0u) {
            for (dy = 0u; dy < 21u; ++dy) {
                uint8_t b0, b1, b2, bi;
                if (flip != 0u) {
                    b0 = im_bitrev[raw[ro + 2u]];
                    b1 = im_bitrev[raw[ro + 1u]];
                    b2 = im_bitrev[raw[ro]];
                } else {
                    b0 = raw[ro];
                    b1 = raw[ro + 1u];
                    b2 = raw[ro + 2u];
                }
                for (bi = 0u; bi < 3u; ++bi) {
                    uint8_t b = (bi == 0u) ? b0 : (bi == 1u) ? b1 : b2;
                    if (b != 0u) {
                        uint8_t *d = row_d + ((uint8_t)(bi << 3));
                        if (b & 0x80u) d[0] = c_fg;
                        if (b & 0x40u) d[1] = c_fg;
                        if (b & 0x20u) d[2] = c_fg;
                        if (b & 0x10u) d[3] = c_fg;
                        if (b & 0x08u) d[4] = c_fg;
                        if (b & 0x04u) d[5] = c_fg;
                        if (b & 0x02u) d[6] = c_fg;
                        if (b & 0x01u) d[7] = c_fg;
                    }
                }
                row_d += 24u;
                ro = (uint8_t)(ro + 3u);
            }
        } else {
            uint8_t mp[4];
            mp[0] = 0u; mp[1] = c_mc1; mp[2] = c_fg; mp[3] = c_mc2;
            for (dy = 0u; dy < 21u; ++dy) {
                uint8_t bi;
                for (bi = 0u; bi < 3u; ++bi) {
                    uint8_t b = raw[ro + bi];
                    if (b != 0u) {
                        uint8_t *d = row_d + ((uint8_t)(bi << 3));
                        uint8_t p;
                        p = mp[b >> 6];          if (p) { d[0] = p; d[1] = p; }
                        p = mp[(b >> 4) & 3u];   if (p) { d[2] = p; d[3] = p; }
                        p = mp[(b >> 2) & 3u];   if (p) { d[4] = p; d[5] = p; }
                        p = mp[b & 3u];          if (p) { d[6] = p; d[7] = p; }
                    }
                }
                row_d += 24u;
                ro = (uint8_t)(ro + 3u);
            }
        }
    } else if (exp_x != 0u && exp_y == 0u && mc == 0u) {
        /* Fast 2x-wide hi-res path (robot plasma beam): 12 source bits -> 24 pixels per row. */
        uint8_t *row_d = k2_spr_tmp;
        uint8_t ro = 0u;
        for (dy = 0u; dy < 21u; ++dy) {
            uint8_t hi_b, lo_b;
            if (half == 0u) {
                hi_b = raw[ro];
                lo_b = raw[ro + 1u];
                if (hi_b != 0u) {
                    if (hi_b & 0x80u) { row_d[0] = c_fg; row_d[1] = c_fg; }
                    if (hi_b & 0x40u) { row_d[2] = c_fg; row_d[3] = c_fg; }
                    if (hi_b & 0x20u) { row_d[4] = c_fg; row_d[5] = c_fg; }
                    if (hi_b & 0x10u) { row_d[6] = c_fg; row_d[7] = c_fg; }
                    if (hi_b & 0x08u) { row_d[8] = c_fg; row_d[9] = c_fg; }
                    if (hi_b & 0x04u) { row_d[10] = c_fg; row_d[11] = c_fg; }
                    if (hi_b & 0x02u) { row_d[12] = c_fg; row_d[13] = c_fg; }
                    if (hi_b & 0x01u) { row_d[14] = c_fg; row_d[15] = c_fg; }
                }
                if ((lo_b & 0xf0u) != 0u) {
                    if (lo_b & 0x80u) { row_d[16] = c_fg; row_d[17] = c_fg; }
                    if (lo_b & 0x40u) { row_d[18] = c_fg; row_d[19] = c_fg; }
                    if (lo_b & 0x20u) { row_d[20] = c_fg; row_d[21] = c_fg; }
                    if (lo_b & 0x10u) { row_d[22] = c_fg; row_d[23] = c_fg; }
                }
            } else {
                hi_b = raw[ro + 1u];
                lo_b = raw[ro + 2u];
                if ((hi_b & 0x0fu) != 0u) {
                    if (hi_b & 0x08u) { row_d[0] = c_fg; row_d[1] = c_fg; }
                    if (hi_b & 0x04u) { row_d[2] = c_fg; row_d[3] = c_fg; }
                    if (hi_b & 0x02u) { row_d[4] = c_fg; row_d[5] = c_fg; }
                    if (hi_b & 0x01u) { row_d[6] = c_fg; row_d[7] = c_fg; }
                }
                if (lo_b != 0u) {
                    if (lo_b & 0x80u) { row_d[8] = c_fg; row_d[9] = c_fg; }
                    if (lo_b & 0x40u) { row_d[10] = c_fg; row_d[11] = c_fg; }
                    if (lo_b & 0x20u) { row_d[12] = c_fg; row_d[13] = c_fg; }
                    if (lo_b & 0x10u) { row_d[14] = c_fg; row_d[15] = c_fg; }
                    if (lo_b & 0x08u) { row_d[16] = c_fg; row_d[17] = c_fg; }
                    if (lo_b & 0x04u) { row_d[18] = c_fg; row_d[19] = c_fg; }
                    if (lo_b & 0x02u) { row_d[20] = c_fg; row_d[21] = c_fg; }
                    if (lo_b & 0x01u) { row_d[22] = c_fg; row_d[23] = c_fg; }
                }
            }
            row_d += 24u;
            ro = (uint8_t)(ro + 3u);
        }
    } else {
        /* Generic expanded path (elevator cab 0). */
        uint16_t di = 0u;
        for (dy = 0u; dy < 24u; ++dy) {
            uint8_t sy = exp_y ? (uint8_t)((dy + (half ? 24u : 0u)) >> 1) : dy;
            if (sy < 21u) {
                uint8_t ro = (uint8_t)(sy * 3u);
                uint8_t b0 = raw[ro];
                uint8_t b1 = raw[ro + 1u];
                uint8_t b2 = raw[ro + 2u];
                uint8_t dx;
                for (dx = 0u; dx < 24u; ++dx) {
                    uint8_t sx = exp_x ? (uint8_t)((dx + (half ? 24u : 0u)) >> 1) : dx;
                    uint8_t rx = flip ? (uint8_t)(23u - sx) : sx;
                    uint8_t bv = (rx < 8u) ? b0 : (rx < 16u) ? b1 : b2;
                    uint8_t px = 0u;
                    if (mc != 0u) {
                        uint8_t pair = (uint8_t)((bv >> (6u - (rx & 6u))) & 0x03u);
                        if (pair == 1u) px = c_mc1;
                        else if (pair == 2u) px = c_fg;
                        else if (pair == 3u) px = c_mc2;
                    } else {
                        if ((bv & (0x80u >> (rx & 7u))) != 0u) px = c_fg;
                    }
                    k2_spr_tmp[di + dx] = px;
                }
            }
            di = (uint16_t)(di + 24u);
        }
    }
    k2_dma_copy(0u, (uint16_t)k2_spr_tmp, K2_B_VRAM, dst_vram, 576u);
}

static void k2_set_hw_spr_reg(uint8_t hw_slot, uint8_t en, uint16_t left, uint16_t top)
{
    uint16_t r = (uint16_t)(K2_SPRITES + ((uint16_t)hw_slot << 3));
    if (en == 0u) {
        BYTE_AT(r) = 0u;
        return;
    }
    WORD_AT(r + 1u) = (uint16_t)(K2_OFF_HW_SPR + (uint16_t)hw_slot * 576u);
    BYTE_AT(r + 3u) = K2_B_VRAM;
    WORD_AT(r + 4u) = left;
    WORD_AT(r + 6u) = top;
    BYTE_AT(r) = 0x29u; /* Enabled, CLUT 0, depth 1 (behind Layer 0 matte, front of Map 0), 24x24 */
}

static void k2_sync_sprites(void)
{
    uint8_t s, i;
    uint8_t dtimer = (k2_title_active != 0u) ? k2_title_death_timer : im_state.death_timer;
    uint8_t electro = (uint8_t)(dtimer > 6u && (k2_title_active != 0u || im_state.timeout != IM_DEATH_FALL));
    uint8_t mc_dirty = (uint8_t)(k2_spr_mc1_c != im_state.spr_shared_col || k2_spr_mc2_c != im_state.spr_mc2_color);
    uint8_t force_electro = 0u;

    k2_spr_mc1_c = im_state.spr_shared_col;
    k2_spr_mc2_c = im_state.spr_mc2_color;

    if (electro != 0u && k2_death_stage_timer == 0u) {
        for (i = 1u; i <= 3u; ++i) {
            uint16_t src = (uint16_t)(K2_OFF_VIC + ((uint16_t)im_sprites.image[i] << 6));
            uint16_t dst = (uint16_t)(K2_OFF_SPR_SCRAT + ((uint16_t)(i - 1u) << 6));
            uint8_t flip = (uint8_t)((im_sprites.flip_x & im_bit_mask[i]) != 0u);
            if (flip != 0u) {
                uint8_t r;
                for (r = 0u; r < 21u; ++r) {
                    uint16_t ro = (uint16_t)(r * 3u);
                    eb_poke_far(K2_B_VRAM, (uint16_t)(dst + ro + 0u), im_bitrev[eb_peek_far(K2_B_VRAM, (uint16_t)(src + ro + 2u))]);
                    eb_poke_far(K2_B_VRAM, (uint16_t)(dst + ro + 1u), im_bitrev[eb_peek_far(K2_B_VRAM, (uint16_t)(src + ro + 1u))]);
                    eb_poke_far(K2_B_VRAM, (uint16_t)(dst + ro + 2u), im_bitrev[eb_peek_far(K2_B_VRAM, (uint16_t)(src + ro + 0u))]);
                }
            } else {
                k2_dma_copy(K2_B_VRAM, src, K2_B_VRAM, dst, 64u);
            }
        }
        k2_death_stage_timer = dtimer;
        force_electro = 1u;
    } else if (electro != 0u && dtimer != k2_death_stage_timer) {
        if (dtimer <= 72u && (dtimer & 1u) == 0u) {
            uint8_t k;
            for (k = 0u; k < 49u; ++k) {
                for (i = 1u; i <= 3u; ++i) {
                    uint16_t dst = (uint16_t)(K2_OFF_SPR_SCRAT + ((uint16_t)(i - 1u) << 6));
                    uint8_t bidx, mask;
                    k2_erode_rng = k2_erode_rng * 1664525u + 1013904223u;
                    mask = (uint8_t)~(1u << ((k2_erode_rng >> 24) & 7u));
                    bidx = (uint8_t)((k2_erode_rng >> 16) & 63u);
                    eb_poke_far(K2_B_VRAM, (uint16_t)(dst + bidx),
                                (uint8_t)(eb_peek_far(K2_B_VRAM, (uint16_t)(dst + bidx)) & mask));
                }
            }
            force_electro = 1u;
        }
        k2_death_stage_timer = dtimer;
    } else if (electro == 0u) {
        k2_death_stage_timer = 0u;
    }

    if (im_state.in_room == 0u && k2_title_active == 0u && k2_intro_active == 0u) {
        if (im_state.pocket_mode != 0u && im_state.pocket_ui == 2u && im_state.pocket_drag < IM_PIECE_SLOTS) {
            const uint8_t *src = im_piece_work + im_mul144(im_state.pocket_drag);
            uint16_t s36 = (uint16_t)(K2_OFF_SPR_SCRAT + 192u);
            uint16_t s37 = (uint16_t)(K2_OFF_SPR_SCRAT + 256u);
            uint8_t y;
            k2_dma_fill(K2_B_VRAM, s36, 128u, 0u);
            for (y = 0u; y < 21u; ++y) {
                const uint8_t *rp = src + ((uint16_t)(y >> 3) * 48u) + (y & 7u);
                uint16_t ro = (uint16_t)y * 3u;
                eb_poke_far(K2_B_VRAM, (uint16_t)(s36 + ro + 0u), rp[0]);
                eb_poke_far(K2_B_VRAM, (uint16_t)(s36 + ro + 1u), rp[8]);
                eb_poke_far(K2_B_VRAM, (uint16_t)(s36 + ro + 2u), rp[16]);
                eb_poke_far(K2_B_VRAM, (uint16_t)(s37 + ro + 0u), rp[24]);
                eb_poke_far(K2_B_VRAM, (uint16_t)(s37 + ro + 1u), rp[32]);
                eb_poke_far(K2_B_VRAM, (uint16_t)(s37 + ro + 2u), rp[40]);
            }
            k2_spr_img_c[4] = 0xffu;
            k2_spr_img_c[5] = 0xffu;
        }
    }

    for (s = 0u; s < IM_SPRITE_COUNT; ++s) {
        uint8_t bit = im_bit_mask[s];
        uint8_t hw0 = (uint8_t)(s << 1);
        uint8_t hw1 = (uint8_t)(hw0 + 1u);
        if (k2_elvin_active != 0u || (im_sprites.enabled & bit) == 0u || im_sprites.y[s] == 0u) {
            k2_set_hw_spr_reg(hw0, 0u, 0u, 0u);
            k2_set_hw_spr_reg(hw1, 0u, 0u, 0u);
            continue;
        }
        {
            uint8_t img = im_sprites.image[s];
            uint8_t col = (uint8_t)(im_sprites.color[s] & 0x0fu);
            uint8_t mc = (uint8_t)((im_sprites.multicolor & bit) != 0u);
            uint8_t ex = (uint8_t)((im_sprites.expand_x & bit) != 0u);
            uint8_t ey = (uint8_t)((im_sprites.expand_y & bit) != 0u);
            uint8_t fl = (uint8_t)((electro == 0u) && (s >= 1u && s <= 3u) && ((im_sprites.flip_x & bit) != 0u));
            uint8_t flg = (uint8_t)(mc | (ex << 1) | (ey << 2) | (fl << 3) | ((electro && s >= 1u && s <= 3u) ? 0x10u : 0u));
            uint16_t left = (uint16_t)(im_spr_get_x(s) + 8u);
            uint16_t top  = (uint16_t)((uint16_t)im_sprites.y[s] + 2u);
            uint8_t need = (uint8_t)(k2_spr_img_c[s] != img || k2_spr_col_c[s] != col ||
                                     k2_spr_flg_c[s] != flg || (mc != 0u && mc_dirty != 0u) ||
                                     (force_electro != 0u && s >= 1u && s <= 3u));
            if (need != 0u) {
                uint16_t so = k2_spr_src_off(s, img, electro);
                k2_rasterize_sprite_half(hw0, so, col, mc, fl, ex, ey, 0u);
                if (ex != 0u || ey != 0u) {
                    k2_rasterize_sprite_half(hw1, so, col, mc, fl, ex, ey, 1u);
                }
                k2_spr_img_c[s] = img;
                k2_spr_col_c[s] = col;
                k2_spr_flg_c[s] = flg;
            }
            k2_set_hw_spr_reg(hw0, 1u, left, top);
            if (ex != 0u) k2_set_hw_spr_reg(hw1, 1u, (uint16_t)(left + 24u), top);
            else if (ey != 0u) k2_set_hw_spr_reg(hw1, 1u, left, (uint16_t)(top + 24u));
            else k2_set_hw_spr_reg(hw1, 0u, 0u, 0u);
        }
    }
}

/* Pixel-exact sprite overlap check (agent 1..3 vs hazards 0, 4..7 in rooms only). */
static uint8_t k2_spr_pixel_buf(const uint8_t *buf, uint8_t s, int16_t vx, int16_t vy)
{
    uint8_t bit = im_bit_mask[s];
    int16_t lx = vx - (int16_t)im_spr_get_x(s);
    int16_t ly = vy - (int16_t)im_sprites.y[s];
    uint8_t bv;

    if ((im_sprites.expand_x & bit) != 0u) lx >>= 1;
    if ((im_sprites.expand_y & bit) != 0u) ly >>= 1;
    if (lx < 0 || lx >= 24 || ly < 0 || ly >= 21) return 0u;
    if ((im_sprites.flip_x & bit) != 0u && s >= 1u && s <= 3u) lx = (int16_t)(23 - lx);
    bv = buf[(uint8_t)((uint8_t)ly * 3u + (uint8_t)(lx >> 3))];
    if ((im_sprites.multicolor & bit) != 0u) {
        return (uint8_t)(((bv >> (6u - (uint8_t)(lx & 6))) & 0x03u) != 0u);
    }
    return (uint8_t)((bv & (0x80u >> (lx & 7))) != 0u);
}

static uint8_t k2_sprite_overlap(void)
{
    uint8_t mask = 0u;
    uint8_t a, hi;
    static const uint8_t hazards[5] = { 0u, 4u, 5u, 6u, 7u };

    /* Only room gameplay checks sprite-to-sprite hazards (agent 1..3 vs plasma/orb/robots). */
    if (im_state.in_room == 0u || (im_sprites.enabled & 0x0eu) == 0u || (im_sprites.enabled & 0xf1u) == 0u) {
        return 0u;
    }

    for (a = 1u; a <= 3u; ++a) {
        int16_t ax, ay;
        if ((im_sprites.enabled & im_bit_mask[a]) == 0u || im_sprites.y[a] == 0u) continue;
        ax = (int16_t)im_spr_get_x(a);
        ay = (int16_t)im_sprites.y[a];
        for (hi = 0u; hi < 5u; ++hi) {
            uint8_t b = hazards[hi];
            int16_t bx, by, bw, bh, x0, y0, x1, y1, x, y;
            uint8_t hit = 0u;
            uint8_t bufa[64], bufb[64];
            if ((im_sprites.enabled & im_bit_mask[b]) == 0u || im_sprites.y[b] == 0u) continue;
            bx = (int16_t)im_spr_get_x(b);
            by = (int16_t)im_sprites.y[b];
            bw = (im_sprites.expand_x & im_bit_mask[b]) ? 48 : 24;
            bh = (im_sprites.expand_y & im_bit_mask[b]) ? 42 : 21;
            x0 = (ax > bx) ? ax : bx;
            y0 = (ay > by) ? ay : by;
            x1 = ((ax + 24) < (bx + bw)) ? (ax + 24) : (bx + bw);
            y1 = ((ay + 21) < (by + bh)) ? (ay + 21) : (by + bh);
            if (x0 >= x1 || y0 >= y1) continue;
            k2_dma_copy(K2_B_VRAM, (uint16_t)(K2_OFF_VIC + ((uint16_t)im_sprites.image[a] << 6)), 0u, (uint16_t)bufa, 64u);
            k2_dma_copy(K2_B_VRAM, (uint16_t)(K2_OFF_VIC + ((uint16_t)im_sprites.image[b] << 6)), 0u, (uint16_t)bufb, 64u);
            for (y = y0; y < y1 && hit == 0u; ++y) {
                for (x = x0; x < x1; ++x) {
                    if (k2_spr_pixel_buf(bufa, a, x, y) != 0u && k2_spr_pixel_buf(bufb, b, x, y) != 0u) {
                        hit = 1u;
                        break;
                    }
                }
            }
            if (hit != 0u) mask |= (uint8_t)(im_bit_mask[a] | im_bit_mask[b]);
        }
    }
    return mask;
}

/* --- Incremental Dynamic Tile Patchers (Pocket minimap/puzzles & Simon/search popup) --- */
static void k2_sync_pocket_tiles(void)
{
    uint8_t t;
    const uint16_t *src16 = (const uint16_t *)((im_state.pocket_mode == 0u) ? im_map : im_piece_work);
    uint16_t *prev16 = (uint16_t *)k2_pocket_prev;
    const uint8_t *src = (im_state.pocket_mode == 0u) ? im_map : im_piece_work;
    uint8_t count = (im_state.pocket_mode == 0u) ? 102u : 108u;

    if (k2_pocket_mode_c != im_state.pocket_mode) {
        k2_pocket_mode_c = im_state.pocket_mode;
        if (im_state.pocket_mode == 0u) {
            /* Restore 6 minimap border tiles ($F0..$F5) from Bank 3 border ROM and $36 cursor. */
            uint8_t bbuf[48];
            k2_dma_copy(K2_B_VRAM, K2_OFF_BORDER, 0u, (uint16_t)bbuf, 48u);
            for (t = 0u; t < 6u; ++t) {
                k2_upload_tile_all4(K2_CPU_POCKET_LO, (uint8_t)(0xf0u + t), bbuf + ((uint16_t)t << 3), 11u, 12u, 13u);
                prev16[408u + ((uint16_t)t << 2)] ^= 0xffffu;
            }
            k2_dma_fill(K2_B_VRAM, (uint16_t)(K2_OFF_SPR_SCRAT + 192u), 64u, 0u);
            eb_poke_far(K2_B_VRAM, (uint16_t)(K2_OFF_SPR_SCRAT + 192u + 0u), 0xc0u);
            eb_poke_far(K2_B_VRAM, (uint16_t)(K2_OFF_SPR_SCRAT + 192u + 3u), 0xc0u);
            eb_poke_far(K2_B_VRAM, (uint16_t)(K2_OFF_SPR_SCRAT + 192u + 6u), 0xc0u);
            k2_spr_img_c[6] = 0xffu;
        }
    }

    for (t = 0u; t < count; ++t) {
        uint16_t w = (uint16_t)t << 2;
        if (src16[w] != prev16[w] || src16[w + 1u] != prev16[w + 1u] ||
            src16[w + 2u] != prev16[w + 2u] || src16[w + 3u] != prev16[w + 3u]) {
            prev16[w] = src16[w];
            prev16[w + 1u] = src16[w + 1u];
            prev16[w + 2u] = src16[w + 2u];
            prev16[w + 3u] = src16[w + 3u];
            k2_upload_tile_hr(K2_CPU_POCKET_LO, (uint8_t)(0x8au + t), src + ((uint16_t)t << 3), 11u);
        }
    }
}

static void k2_sync_simon_tiles(uint8_t active)
{
    uint8_t t;
    if (active != 0u) {
        const uint16_t *src16 = (const uint16_t *)im_simon_buf;
        uint16_t *prev16 = (uint16_t *)k2_simon_prev;
        for (t = 0u; t < 18u; ++t) {
            uint8_t w = (uint8_t)(t << 2);
            if (src16[w] != prev16[w] || src16[w + 1u] != prev16[w + 1u] ||
                src16[w + 2u] != prev16[w + 2u] || src16[w + 3u] != prev16[w + 3u]) {
                prev16[w] = src16[w];
                prev16[w + 1u] = src16[w + 1u];
                prev16[w + 2u] = src16[w + 2u];
                prev16[w + 3u] = src16[w + 3u];
                k2_upload_tile_all4(K2_CPU_ROOM_UP, t, im_simon_buf + ((uint8_t)(t << 3)), 1u, 2u, 3u);
            }
        }
        k2_simon_patched = 1u;
    } else if (k2_simon_patched != 0u) {
        k2_dma_copy(K2_B_VRAM, (uint16_t)(K2_OFF_VIC + 0x1000u), 0u, (uint16_t)k2_simon_prev, 144u);
        for (t = 0u; t < 18u; ++t) {
            k2_upload_tile_all4(K2_CPU_ROOM_UP, t, k2_simon_prev + ((uint8_t)(t << 3)), 1u, 2u, 3u);
        }
        k2_simon_patched = 0u;
    }
}

/* Sync a contiguous range of rows [r_start..r_end) into Hardware Tile Map 0. */
static void k2_sync_rows(uint8_t r_start, uint8_t r_end, uint8_t split_row)
{
    uint8_t r;
    for (r = r_start; r < r_end; ++r) {
        uint16_t base = (uint16_t)r * 40u;
        uint8_t *sp = im_screen + base;
        uint8_t *cp = im_color + base;
        uint8_t *ss = k2_shad_scr + base;
        uint8_t *sc = k2_shad_col + base;
        const uint8_t *atbl = (r >= split_row) ? k2_attr_lo : k2_attr_up;
        uint16_t mo = (uint16_t)(K2_OFF_MAP0 + 240u + (base << 1));
        uint8_t col;
        for (col = 0u; col < 40u; ++col) {
            uint8_t t = sp[col];
            uint8_t c = cp[col];
            if (ss[col] != t || sc[col] != c) {
                uint16_t d = (uint16_t)(mo + ((uint16_t)col << 1));
                ss[col] = t;
                sc[col] = c;
                eb_poke_far(K2_B_VRAM, d, t);
                eb_poke_far(K2_B_VRAM, (uint16_t)(d + 1u), atbl[c & 0x0fu]);
            }
        }
    }
}

/* --- Sync 40x25 Hardware Tile Map 0 + Dynamic Palettes + Sprites --- */
static void k2_render_frame(void)
{
    uint8_t split_row = 25u;
    uint8_t up_vid, lo_vid;
    uint8_t want_footer = 0u;
    uint8_t elev_moved = 0u;

    /* Elvin victory screen ($AADF..$AB0F) & 5-panel chrome score screen ($B78A..$B9FA). */
    if (k2_title_active == 0u && im_state.game_over == 2u) {
        if (k2_elvin_active == 0u) {
            k2_dma_copy(K2_B_VRAM, K2_OFF_ELVIN_SCR, 0u, (uint16_t)im_screen, 1000u);
            k2_dma_copy(K2_B_VRAM, K2_OFF_ELVIN_COL, 0u, (uint16_t)im_color, 1000u);
            k2_elvin_active = 1u;
            k2_invalidate_screen();
        }
        k2_score_decorated = 0u;
    } else if (k2_title_active == 0u && im_state.game_over == 3u) {
        k2_elvin_active = 0u;
        if (k2_score_decorated == 0u) {
            k2_score_decorate();
            k2_score_decorated = 1u;
        }
    } else {
        k2_elvin_active = 0u;
        k2_score_decorated = 0u;
    }

    /* Bind hardware Tile Sets & dynamic BG CLUTs per display mode. */
    if (k2_title_active != 0u) {
        up_vid = K2_VID_TITLE;
        k2_sync_bg_clut(0u, 0x06u); k2_sync_bg_clut(1u, 0x0cu); k2_sync_bg_clut(2u, 0x0fu);
        if (k2_title_scene < K2_CREDITS_SCENE) {
            split_row = 17u;
            lo_vid = K2_VID_ROOM_LO;
            k2_sync_bg_clut(3u, k2_title_bg0); k2_sync_bg_clut(4u, k2_title_bg1); k2_sync_bg_clut(5u, k2_title_bg2);
            want_footer = 1u;
        } else {
            lo_vid = up_vid;
        }
    } else if (k2_elvin_active != 0u) {
        up_vid = K2_VID_ELVIN;
        lo_vid = K2_VID_ELVIN;
        k2_sync_bg_clut(0u, 0x0bu); k2_sync_bg_clut(1u, 0x0fu); k2_sync_bg_clut(2u, 0x0au);
    } else if (im_state.in_room == 0u && k2_intro_active == 0u) {
        split_row = 15u;
        up_vid = K2_VID_ELEV;
        lo_vid = K2_VID_POCKET_LO;
        k2_sync_bg_clut(0u, im_state.bg_color); k2_sync_bg_clut(1u, im_state.bg1_color); k2_sync_bg_clut(2u, im_state.bg2_color);
        k2_sync_bg_clut(3u, 0x00u); k2_sync_bg_clut(4u, 0x0eu); k2_sync_bg_clut(5u, 0x06u);
        if (im_state.elev_x != k2_prev_elev_x || im_state.elev_y != k2_prev_elev_y) {
            k2_prev_elev_x = im_state.elev_x;
            k2_prev_elev_y = im_state.elev_y;
            elev_moved = 1u;
            k2_pocket_dirty = 1u;
        }
        if (k2_pocket_dirty != 0u || im_state.pocket_ui != 0u || k2_pocket_mode_c != im_state.pocket_mode) {
            k2_sync_pocket_tiles();
            k2_pocket_dirty = 0u;
        }
    } else {
        k2_sync_bg_clut(0u, im_state.bg_color); k2_sync_bg_clut(1u, im_state.bg1_color); k2_sync_bg_clut(2u, im_state.bg2_color);
        if (im_state.charset_sel == 1u) {
            uint8_t simon_on = (uint8_t)(im_state.room_mode == 0x11u || im_state.room_mode == 0x1bu || im_state.search_popup != 0u);
            k2_sync_simon_tiles(simon_on);
            up_vid = K2_VID_ROOM_UP;
        } else {
            up_vid = K2_VID_ELEV;
        }
        lo_vid = up_vid;
    }

    k2_bind_tilesets(up_vid, lo_vid);
    if (want_footer != 0u) k2_footer_draw();
    else k2_footer_clear();

    if (split_row != k2_last_split) {
        k2_last_split = split_row;
        k2_invalidate_screen();
    }

    if (im_state.in_room != k2_prev_in_room) {
        k2_prev_in_room = im_state.in_room;
        k2_invalidate_screen();
    }

    /* Targeted dirty-row Tile Map 0 sync for locked 60 FPS gameplay. */
    if (k2_static_clean == 0u) {
        k2_sync_rows(0u, 25u, split_row);
        k2_static_clean = 1u;
    } else if (k2_title_active != 0u) {
        if (k2_title_scene < K2_CREDITS_SCENE) {
            /* Only CRT blink row 20 can change during attract hallway. */
            k2_sync_rows(20u, 21u, split_row);
        }
    } else if (k2_elvin_active != 0u) {
        /* Static victory artwork: zero tilemap scans needed once drawn. */
    } else if (im_state.in_room == 0u && k2_intro_active == 0u) {
        /* Elevator/corridor: skip tilemap scans completely while standing/walking! */
        if (im_state.elev_moving != 0u) {
            k2_sync_rows(0u, 15u, split_row);
        }
        if (im_state.pocket_ui != 0u || elev_moved != 0u) {
            k2_sync_rows(15u, 25u, split_row);
        }
    } else {
        /* Room / terminal / Simon / score: full sync during transitions, 5-row round-robin at 60 FPS. */
        if (im_state.lift_anim_dir != 0u ||
            im_state.search_idx != 0xffu || im_state.search_popup != 0u ||
            im_state.term_ui_open != 0u || im_state.simon_state != 0u) {
            k2_sync_rows(0u, 25u, split_row);
        } else {
            uint8_t r0 = k2_room_scan_row;
            uint8_t r1 = (uint8_t)(r0 + 2u);
            if (r1 > 25u) r1 = 25u;
            k2_sync_rows(r0, r1, split_row);
            k2_room_scan_row = (r1 >= 25u) ? 0u : r1;
        }
    }

    k2_sync_sprites();
}

#if IM_CHEATS
/* --- Optional Testing Cheat Hotkeys (same keys as desktop host.c) --- */
static void k2_cheat_warp_elevator(uint8_t shaft, int8_t target_floor, uint8_t target_side, uint8_t raster)
{
    uint8_t top_y = 0xb8u, y;
    uint16_t step;
    shaft &= 7u;
    im_search_close();
    im_state.in_room = 0u; im_state.terminal_req = 0u; im_state.term_ui_open = 0u;
    im_state.simon_req = 0u; im_state.simon_state = 0u; im_state.simon_freq = 0u;
    im_state.pocket_ui = 0u; im_state.pocket_mode = 0u; im_state.pocket_req = 0u;
    im_state.pocket_drag = 0xffu; im_state.clock_paused = 0u; im_state.timeout = 0u;
    im_state.death_timer = 0u; im_state.agent_dying = 0u; im_state.control_req = 0u;
    im_state.game_over = 0u; im_state.elev_moving = 0u; im_state.top_cap = 0u; im_state.bot_cap = 0u;
    im_state.elev_x = (uint8_t)(0x6bu + (uint8_t)(shaft << 4));
    for (y = 0xb8u; y < 0xe8u; ++y) {
        im_state.elev_y = y;
        if (im_map_probe_bot() != 0xffu) { top_y = y; break; }
    }
    if (target_floor > 0) {
        uint8_t near_y = (uint8_t)(0xb8u + (uint8_t)((uint8_t)(target_floor - 1) << 3));
        im_state.elev_y = (near_y > top_y) ? near_y : top_y;
    } else {
        im_state.elev_y = top_y;
    }
    im_return_to_elevator(raster);
    im_room_curtain_finish();
    if (target_floor >= 0) {
        for (step = 0u; step < 96u; ++step) {
            uint8_t cur_r = (im_state.elev_y >= 0xb8u) ? (uint8_t)((uint8_t)(im_state.elev_y - 0xb8u) >> 3) : 0u;
            if (im_state.corr_row[target_side] == 0x0bu && cur_r == (uint8_t)target_floor) break;
            if (im_elevator_move_down(raster) == 0u) break;
        }
    }
    im_state.elev_moving = 0u; im_state.elev_pitch_a = 0u; im_state.elev_pitch_b = 0u; im_state.elev_motor_on = 0u;
    im_state.agent_pose = 0x0eu;
    im_state.elev_dir = (target_floor >= 0 && target_side == 0u) ? 0x01u : 0x80u;
    im_state.agent_x_lo[0] = 0xacu; im_state.agent_x_lo[1] = 0xacu; im_state.agent_x_lo[2] = 0xacu;
    im_state.agent_y[0] = 0x6au; im_state.agent_y[1] = 0x5eu; im_state.agent_y[2] = 0x73u;
    im_state.agent_x_msb = 0x00u;
    im_agent_sync_sprites();
    im_sprites.enabled = 0xcfu;
    im_minimap_cursor_tick();
    k2_invalidate_screen();
}

static uint8_t k2_cheat_has_piece(uint8_t pid)
{
    uint8_t i;
    for (i = 0u; i < 47u && (im_found_pieces[i] & 0x80u) == 0u; ++i) {
        if ((im_found_pieces[i] & 0x3fu) == pid) return 1u;
    }
    return 0u;
}

static void k2_cheat_handle(uint8_t sc, uint8_t raster)
{
    if (sc == 0x54u || sc == 0x5bu) { /* [ or ] */
        uint8_t s = (uint8_t)((uint8_t)(im_state.elev_x - 0x6bu) >> 4);
        k2_cheat_warp_elevator((uint8_t)((s + (sc == 0x54u ? 7u : 1u)) & 7u), -1, 0u, raster);
    } else if (sc == 0x34u) { /* G: immunity toggle */
        k2_cheat_immune ^= 1u;
    } else if (sc == 0x4du) { /* P: all 4 pieces for one puzzle */
        static const uint8_t pcols[3] = { 0x05u, 0x07u, 0x03u };
        uint8_t card;
        for (card = 0u; card < IM_CARD_COUNT; ++card) {
            uint8_t p, miss = 0u;
            if (im_state.solved_cards[card] != 0u) continue;
            for (p = 0u; p < 4u; ++p) if (!k2_cheat_has_piece((uint8_t)((card << 2) + p))) miss = 1u;
            if (!miss) continue;
            for (p = 0u; p < 4u; ++p) {
                uint8_t pid = (uint8_t)((card << 2) + p);
                if (!k2_cheat_has_piece(pid)) {
                    uint8_t n = 0u;
                    while (n < 46u && (im_found_pieces[n] & 0x80u) == 0u) ++n;
                    if (n < 46u) {
                        im_found_pieces[n] = pid;
                        im_found_colors[n] = pcols[card % 3u];
                        im_found_pieces[n + 1u] = 0xffu;
                        ++im_state.pieces_found;
                    }
                }
            }
            if (im_state.pocket_ui != 0u) { im_pocket_refresh_tray(); im_pocket_sync_frame(); }
            break;
        }
    } else if (sc == 0x44u) { /* O: align & solve one puzzle */
        uint8_t c, p, card = 0xffu;
        for (c = 0u; c < IM_CARD_COUNT; ++c) {
            if (im_state.solved_cards[c] != 0u) continue;
            if (card == 0xffu) card = c;
            if (k2_cheat_has_piece((uint8_t)(c << 2))) { card = c; break; }
        }
        if (card != 0xffu) {
            im_zero144(im_piece_work + im_mul144(1u));
            im_zero144(im_piece_work + im_mul144(2u));
            im_state.slot_occupied[1] = 0u; im_state.slot_occupied[2] = 0u;
            im_state.slot_color[1] = 0x05u; im_state.slot_color[2] = 0x05u;
            for (p = 0u; p < 4u; ++p) {
                uint8_t pid = (uint8_t)((card << 2) + p);
                uint8_t flg = im_pieces[(uint8_t)(pid << 2) + 3u];
                im_compose_puzzle_piece(pid, im_piece_work + im_mul144(2u));
                if ((flg & 0x04u) != 0u) im_flip_piece_h(2u);
                if ((flg & 0x08u) != 0u) im_flip_piece_v(2u);
                im_state.slot_occupied[2] = 1u;
                (void)im_pocket_combine_slots(1u, 2u);
            }
            im_zero144(im_piece_work + im_mul144(2u));
            im_state.slot_occupied[2] = 0u;
            if (im_state.pocket_ui != 0u) { im_state.selected_slot = 0xffu; im_state.pocket_scroll = 0u; im_pocket_refresh_tray(); im_pocket_sync_frame(); }
            else if (im_state.in_room == 0u && im_state.pocket_mode == 0u) im_draw_minimap();
        }
    } else if (sc == 0x42u) { /* K: hallway next to special room (Control Room / Simon #1 / #2) */
        static const uint8_t sids[3] = { 0x05u, 0x11u, 0x1bu };
        uint8_t rid = sids[k2_cheat_special_idx];
        uint8_t r, col;
        if (++k2_cheat_special_idx >= 3u) k2_cheat_special_idx = 0u;
        for (r = 0u; r < 6u; ++r) {
            for (col = 0u; col < 9u; ++col) {
                if (im_room_grid[im_grid_row_off[r] + col] == rid) {
                    uint8_t side = (rid >= 24u) ? 1u : 0u;
                    uint8_t sh = (side == 0u) ? (uint8_t)(col - 1u) : col;
                    k2_cheat_warp_elevator(sh, (int8_t)r, side, raster);
                    return;
                }
            }
        }
    }
}
#endif

static void k2_wait_frame(void)
{
    while (!(BYTE_AT(K2_PENDING) & 2u)) {}
    BYTE_AT(K2_PENDING) = 2u;
}

void k2_game(void)
{
    uint8_t seed = 0x37u;

    k2_setup_display();
    k2_psg_silence();
    im_init_bitrev();
    k2_title_open();
    k2_render_frame();
    BYTE_AT(K2_PENDING) = 2u;

    for (;;) {
        k2_wait_frame();
        ++seed;
        k2_key_fire_edge = 0u;
        k2_key_reset = 0u;
#if IM_CHEATS
        k2_cheat_key = 0u;
#endif
        k2_poll_keys();

        if (k2_key_reset != 0u) {
            k2_title_active = 0u;
            k2_intro_active = 0u;
            k2_psg_silence();
            im_reset(seed);
            im_sprites.enabled |= 0xc1u;
            k2_invalidate_screen();
        } else if (k2_title_active != 0u) {
            if (k2_key_fire_edge != 0u) {
                k2_title_active = 0u;
                k2_intro_active = 1u;
                k2_key_fire_edge = 0u;
                im_reset(seed);
                im_sprites.enabled |= 0x81u;
                im_draw_intro_backdrop(seed);
                k2_render_frame();
                k2_play_speech(2u, 1u); /* "Another visitor." */
                if (k2_key_fire_edge == 0u && k2_key_reset == 0u) {
                    uint8_t w;
                    for (w = 0u; w < 24u; ++w) { k2_wait_frame(); k2_poll_keys(); if (k2_key_fire_edge != 0u) break; }
                }
                if (k2_key_fire_edge == 0u && k2_key_reset == 0u) {
                    k2_play_speech(3u, 1u); /* "Stay awhile... stay forever!" */
                }
                k2_intro_active = 0u;
                im_draw_pocket_chrome();
                im_clear_pocket_window();
                im_draw_minimap();
                im_sprites.enabled |= 0x40u;
                k2_invalidate_screen();
            } else {
                k2_title_step();
            }
        } else {
#if IM_CHEATS
            if (k2_cheat_key != 0u) {
                k2_cheat_handle(k2_cheat_key, seed);
            }
            im_step_frame(k2_joy_held, k2_cheat_immune ? 0u : k2_sprite_overlap(), im_state.frame);
#else
            im_step_frame(k2_joy_held, k2_sprite_overlap(), im_state.frame);
#endif
            im_hw_stage_audio();
            k2_psg_sync();

            if (im_state.speech_req != 0u) {
                uint8_t phrase = (uint8_t)(im_state.speech_req - 1u);
                im_state.speech_req = 0u;
                k2_render_frame();
                k2_play_speech(phrase, 0u);
            }
        }

        k2_render_frame();
    }
}
