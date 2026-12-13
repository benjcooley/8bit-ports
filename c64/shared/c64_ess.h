/*
 * Reusable Electronic Speech Systems (ESS) 4-bit speech synthesizer shim
 * for Commodore 64 ports (Ghostbusters, Impossible Mission, etc.).
 *
 * Bit-accurate C99 implementation of Forrest Mozer's ESS NMI waveform engine
 * (~10.1 kHz native rate on C64 CIA2 Timer B = $0064). Supports both the
 * Ghostbusters (1984) and Impossible Mission (1984) frame-descriptor layouts.
 *
 * Kept outside the portable cc8b game cores so each platform adapter (desktop
 * host, Commander X16 PCM, or native C64) supplies its own audio output.
 */
#ifndef C64_ESS_H
#define C64_ESS_H

#include <stdint.h>
#include <stddef.h>

typedef enum {
    C64_ESS_FMT_GB = 0, /* Ghostbusters ($F000 engine, base $F4EA, flags in f0) */
    C64_ESS_FMT_IM = 1  /* Impossible Mission ($0880 engine, base $E000, flags in f3) */
} c64_ess_fmt_t;

typedef struct {
    uint8_t wave[256];      /* Symmetric waveform double-buffer */
    uint16_t base_addr;     /* C64 base address of phrase header table */
    uint16_t p_pitch;       /* Pitch stream pointer (C64 address) */
    uint16_t p_frame;       /* Frame descriptor pointer (C64 address) */
    uint16_t p_data;        /* Waveform data pointer (C64 address) */
    uint8_t mode_flag;      /* Current frame flags byte (stop + interp-skip) */
    uint8_t next_nmi;       /* 0x83=wave, 0xC3=silence, 0xE1=stop */
    uint8_t wave_base;      /* Start index into wave[] (0x00, 0x20, 0x40, 0x60...) */
    uint8_t half_len;       /* Samples in half-period */
    uint8_t sil_len;        /* Silence samples between pitch periods */
    uint8_t frame_rep;      /* Frame repeat counter (counts up to 0x00) */
    uint8_t period_reload;  /* Pitch period reload (counts up to 0x00) */
    uint8_t period_cnt;     /* Current pitch period counter */
    uint8_t unvoiced_len;   /* Unvoiced segment length (0x20 or 0x40) */
    uint8_t unvoiced_step;  /* Unvoiced step (unvoiced_len >> 3) */
    uint8_t prev_base;      /* Previous waveform half base */
    uint8_t pitch_cnt;      /* Pitch segment counter (counts up to 0x00) */
    uint8_t pitch_val;      /* Current pitch period * 2 */
    uint8_t pitch_delta;    /* Signed pitch delta */
    uint8_t phase_handler;  /* 0=silence, 1=voiced, 2=unvoiced */
    uint8_t build_handler;  /* 0=stop, 1=sil, 2=1bit, 3=2bit_u, 4=2bit_v, 5=4bit_v */
    uint8_t nmi_state;      /* 0x83=fwd, 0xA4=rev, 0xC3=sil_first, 0xD9=sil_rest, 0xE1=done */
    uint8_t cur_idx;        /* Current waveform read index */
    uint8_t cnt_fwd;        /* Forward half-period sample counter */
    uint8_t cnt_rev;        /* Reverse half-period sample counter */
    uint8_t cnt_sil;        /* Silence sample counter */
    uint8_t active;
    uint8_t last_sample;    /* 0..15 4-bit $D418 volume DAC level */
    uint8_t fmt;            /* c64_ess_fmt_t */
    const uint8_t *data;    /* Pointer to speech table bytes starting at data_addr */
    uint16_t data_addr;     /* C64 address corresponding to data[0] */
    uint16_t data_len;      /* Length of data[] in bytes */
} c64_ess_t;

static inline uint8_t c64_ess_rd(const c64_ess_t *e, uint16_t addr)
{
    uint16_t off = (uint16_t)(addr - e->data_addr);
    if (off < e->data_len) {
        return e->data[off];
    }
    return 0u;
}

static void c64_ess_pitch_step(c64_ess_t *e)
{
    static const uint8_t delta_tbl[16] = {
        0xF4u, 0xF6u, 0xF8u, 0xFAu, 0xFCu, 0xFEu, 0xFFu, 0x00u,
        0x01u, 0x02u, 0x04u, 0x06u, 0x08u, 0x0Au, 0x0Cu, 0x0Eu
    };
    uint8_t b0, b1, carry, v;
    e->pitch_cnt++;
    if (e->pitch_cnt != 0u) {
        e->pitch_val = (uint8_t)(e->pitch_val + e->pitch_delta);
        e->sil_len = (uint8_t)(e->pitch_val >> 1);
        return;
    }
    b0 = c64_ess_rd(e, e->p_pitch);
    e->pitch_val = (uint8_t)(b0 & 0xFEu);
    carry = (uint8_t)(b0 & 1u);
    e->p_pitch++;
    b1 = c64_ess_rd(e, e->p_pitch);
    v = (uint8_t)((b1 >> 4) | (carry << 4) | 0xE0u);
    e->pitch_cnt = v;
    e->pitch_delta = delta_tbl[b1 & 0x0Fu];
    e->p_pitch++;
    e->sil_len = (uint8_t)(e->pitch_val >> 1);
}

static void c64_ess_interp(c64_ess_t *e)
{
    uint8_t dst = (uint8_t)(((e->wave_base & 0x40u) ^ 0x40u) | 0x20u);
    uint8_t len = e->half_len;
    uint8_t i;
    for (i = 0u; i < len; ++i) {
        uint16_t sum = (uint16_t)e->wave[(uint8_t)(e->prev_base + i)]
                     + (uint16_t)e->wave[(uint8_t)(e->wave_base + i)] + 1u;
        e->wave[(uint8_t)(dst + i)] = (uint8_t)(sum >> 1);
    }
    e->wave_base = dst;
}

static void c64_ess_decode_2bit(c64_ess_t *e, uint8_t x_start, uint8_t end_x, uint8_t force_scale1)
{
    static const uint8_t qtbl[16] = {
        0x0Eu, 0x0Eu, 0x0Eu, 0x0Eu,
        0x0Cu, 0x0Eu, 0x10u, 0x12u,
        0x08u, 0x0Cu, 0x10u, 0x14u,
        0x02u, 0x0Au, 0x12u, 0x1Au
    };
    uint8_t x = x_start;
    uint8_t b = c64_ess_rd(e, e->p_data);
    uint8_t scale;
    if (force_scale1) {
        b = (uint8_t)((b & 0xFCu) | 1u);
    }
    scale = (uint8_t)((b & 3u) << 2);
    e->wave[x++] = qtbl[scale + ((b >> 2) & 3u)];
    e->wave[x++] = qtbl[scale + ((b >> 4) & 3u)];
    e->wave[x++] = qtbl[scale + ((b >> 6) & 3u)];
    e->p_data++;
    while (x != end_x) {
        b = c64_ess_rd(e, e->p_data++);
        e->wave[x++] = qtbl[scale + (b & 3u)];
        if (x == end_x) break;
        e->wave[x++] = qtbl[scale + ((b >> 2) & 3u)];
        if (x == end_x) break;
        e->wave[x++] = qtbl[scale + ((b >> 4) & 3u)];
        if (x == end_x) break;
        e->wave[x++] = qtbl[scale + ((b >> 6) & 3u)];
    }
}

static void c64_ess_decode_4bit(c64_ess_t *e, uint8_t x_start, uint8_t end_x)
{
    uint8_t x = x_start;
    uint8_t b = c64_ess_rd(e, e->p_data++);
    e->wave[x++] = (uint8_t)((b >> 3) & 0x1Eu);
    while (x != end_x) {
        b = c64_ess_rd(e, e->p_data++);
        e->wave[x++] = (uint8_t)((b << 1) & 0x1Eu);
        if (x == end_x) break;
        e->wave[x++] = (uint8_t)((b >> 3) & 0x1Eu);
    }
}

static void c64_ess_decode_1bit(c64_ess_t *e, uint8_t x_start, uint8_t end_x)
{
    uint8_t x = x_start;
    uint8_t b = c64_ess_rd(e, e->p_data++);
    int k;
    b >>= 2;
    for (k = 0; k < 6 && x != end_x; ++k) {
        e->wave[x++] = (b & 1u) ? 0x10u : 0x0Eu;
        b >>= 1;
    }
    while (x != end_x) {
        b = c64_ess_rd(e, e->p_data++);
        for (k = 0; k < 8 && x != end_x; ++k) {
            e->wave[x++] = (b & 1u) ? 0x10u : 0x0Eu;
            b >>= 1;
        }
    }
}

static void c64_ess_next_frame(c64_ess_t *e)
{
    static const uint8_t len_tbl[4] = { 0x08u, 0x10u, 0x18u, 0x20u };
    uint8_t f0, f1, f2, f3, mode;
    uint16_t off;
    uint8_t stop_mask = (e->fmt == C64_ESS_FMT_IM) ? 0x80u : 0x20u;

    if ((e->mode_flag & stop_mask) != 0u) {
        e->build_handler = 0u; /* stop */
        return;
    }

    f0 = c64_ess_rd(e, e->p_frame);
    f1 = c64_ess_rd(e, (uint16_t)(e->p_frame + 1u));
    if (e->fmt == C64_ESS_FMT_IM) {
        e->frame_rep = (uint8_t)(f0 | 0xC0u);
        e->period_reload = (uint8_t)((f1 >> 3) | 0xE0u);
    } else {
        e->mode_flag = f0;
        e->period_reload = (uint8_t)(f0 | 0xF0u);
        e->frame_rep = (uint8_t)((f1 >> 3) | 0xE0u);
    }

    if ((f1 & 0x04u) != 0u) {
        if (e->fmt == C64_ESS_FMT_IM) {
            e->mode_flag = c64_ess_rd(e, (uint16_t)(e->p_frame + 3u));
        }
        e->phase_handler = 0u;
        e->build_handler = 1u;
    } else {
        f2 = c64_ess_rd(e, (uint16_t)(e->p_frame + 2u));
        f3 = c64_ess_rd(e, (uint16_t)(e->p_frame + 3u));
        if (e->fmt == C64_ESS_FMT_IM) {
            e->mode_flag = f3;
            off = (uint16_t)f2 | ((uint16_t)(f3 & 0x3Fu) << 8);
        } else {
            off = (uint16_t)f2 | ((uint16_t)f3 << 8);
        }
        e->p_data = (uint16_t)(e->base_addr + off);
        e->next_nmi = 0x83u;
        mode = f1 & 3u;
        if (mode < 2u) {
            e->unvoiced_len = (f0 & 0x40u) ? 0x40u : 0x20u;
            e->unvoiced_step = (uint8_t)(e->unvoiced_len >> 3);
            e->phase_handler = 2u;
            e->sil_len = 0u;
            e->build_handler = (mode & 1u) ? 2u : 3u;
        } else {
            uint8_t lidx = (uint8_t)((f0 >> 6) & 3u);
            e->half_len = len_tbl[lidx];
            e->phase_handler = 1u;
            e->build_handler = (mode & 1u) ? 4u : 5u;
        }
    }
    e->p_frame = (uint16_t)(e->p_frame + 4u);
}

static void c64_ess_build_period(c64_ess_t *e)
{
    uint8_t x = (uint8_t)((e->wave_base & 0x40u) ^ 0x40u);
    uint8_t skip_mask = (e->fmt == C64_ESS_FMT_IM) ? 0x40u : 0x10u;
    e->period_cnt = e->period_reload;

    switch (e->build_handler) {
    case 0: /* stop */
        e->next_nmi = 0xE1u;
        break;
    case 1: /* silence */
        e->next_nmi = 0xC3u;
        e->sil_len = 0x80u;
        break;
    case 2: /* 1-bit unvoiced */
        e->wave_base = x;
        e->half_len = e->unvoiced_len;
        c64_ess_decode_1bit(e, x, (uint8_t)(x + e->unvoiced_len));
        break;
    case 3: /* 2-bit unvoiced */
        e->wave_base = x;
        e->half_len = e->unvoiced_len;
        c64_ess_decode_2bit(e, x, (uint8_t)(x + e->unvoiced_len), 1u);
        break;
    case 4: /* 2-bit voiced */
        e->prev_base = x;
        c64_ess_decode_2bit(e, x, (uint8_t)(x + e->half_len), 0u);
        if ((e->mode_flag & skip_mask) != 0u) {
            e->mode_flag ^= skip_mask;
            e->wave_base = e->prev_base;
        } else {
            c64_ess_interp(e);
        }
        c64_ess_pitch_step(e);
        break;
    case 5: /* 4-bit voiced */
        e->prev_base = x;
        c64_ess_decode_4bit(e, x, (uint8_t)(x + e->half_len));
        if ((e->mode_flag & skip_mask) != 0u) {
            e->mode_flag ^= skip_mask;
            e->wave_base = e->prev_base;
        } else {
            c64_ess_interp(e);
        }
        c64_ess_pitch_step(e);
        break;
    }
}

static void c64_ess_start(c64_ess_t *e, c64_ess_fmt_t fmt,
                          const uint8_t *data, uint16_t data_addr, uint16_t data_len,
                          uint16_t base_addr, uint8_t phrase)
{
    uint16_t hdr, p_off, f_off;
    e->fmt = (uint8_t)fmt;
    e->data = data;
    e->data_addr = data_addr;
    e->data_len = data_len;
    e->base_addr = base_addr;

    hdr = (uint16_t)(base_addr + ((uint16_t)(phrase & 0x3Fu) << 2));
    p_off = (uint16_t)c64_ess_rd(e, hdr)
          | ((uint16_t)c64_ess_rd(e, (uint16_t)(hdr + 1u)) << 8);
    f_off = (uint16_t)c64_ess_rd(e, (uint16_t)(hdr + 2u))
          | ((uint16_t)c64_ess_rd(e, (uint16_t)(hdr + 3u)) << 8);
    e->p_pitch = (uint16_t)(base_addr + p_off);
    e->p_frame = (uint16_t)(base_addr + f_off);
    e->pitch_cnt = 0xFFu;
    e->mode_flag = 0u;
    e->wave_base = 0u;
    e->nmi_state = 0xC3u;
    e->cnt_sil = 1u;
    e->last_sample = 7u;
    e->active = 1u;
    c64_ess_next_frame(e);
    c64_ess_build_period(e);
}

static void c64_ess_period_done(c64_ess_t *e)
{
    e->nmi_state = e->next_nmi;
    e->cur_idx = e->wave_base;
    e->cnt_fwd = e->half_len;
    e->cnt_rev = e->half_len;
    e->cnt_sil = e->sil_len;
    e->period_cnt++;
    if (e->period_cnt == 0u) {
        e->frame_rep++;
        if (e->frame_rep == 0u) {
            c64_ess_next_frame(e);
        }
        c64_ess_build_period(e);
    } else if (e->phase_handler == 1u) {
        if (e->prev_base != e->wave_base) {
            c64_ess_interp(e);
        }
        c64_ess_pitch_step(e);
    } else if (e->phase_handler == 2u) {
        if (e->half_len == 0x10u) {
            e->wave_base &= 0x40u;
            e->half_len = e->unvoiced_len;
        } else {
            e->half_len = (uint8_t)(e->half_len - e->unvoiced_step);
            e->wave_base = (uint8_t)(e->wave_base + e->unvoiced_step);
        }
    }
}

/* Advance one ESS tick (~10,126 Hz) and return signed 8-bit PCM sample (-112..+127). */
static int8_t c64_ess_step(c64_ess_t *e)
{
    if (!e->active) return 0;
    if (e->nmi_state == 0x83u) {
        e->last_sample = (uint8_t)((e->wave[e->cur_idx] >> 1) & 0x0Fu);
        e->cnt_fwd--;
        if (e->cnt_fwd == 0u) e->nmi_state = 0xA4u;
        else e->cur_idx++;
    } else if (e->nmi_state == 0xA4u) {
        e->last_sample = (uint8_t)((e->wave[e->cur_idx] >> 1) & 0x0Fu);
        e->cnt_rev--;
        if (e->cnt_rev == 0u) {
            if (e->cnt_sil == 0u) c64_ess_period_done(e);
            else e->nmi_state = 0xC3u;
        } else {
            e->cur_idx--;
        }
    } else if (e->nmi_state == 0xC3u) {
        e->last_sample = 7u;
        e->cnt_sil--;
        if (e->cnt_sil == 0u) c64_ess_period_done(e);
        else e->nmi_state = 0xD9u;
    } else if (e->nmi_state == 0xD9u) {
        e->cnt_sil--;
        if (e->cnt_sil == 0u) c64_ess_period_done(e);
    } else {
        e->last_sample = 7u;
        e->active = 0u;
    }
    {
        int s = ((int)e->last_sample - 7) * 16;
        return (int8_t)(s > 127 ? 127 : s);
    }
}

#endif /* C64_ESS_H */
