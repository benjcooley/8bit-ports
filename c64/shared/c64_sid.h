/*
 * Reusable Commodore 64 SID 3-voice synthesizer shim for desktop/host adapters.
 * Game-agnostic: reads a 25-byte SID register block ($D400..$D418) and renders
 * signed 16-bit mono PCM (pulse with 12-bit PW, sawtooth, triangle, 23-bit
 * LFSR noise, ADSR envelopes, and 4-bit master volume).
 */
#ifndef C64_SHARED_SID_H
#define C64_SHARED_SID_H

#include <stdint.h>
#include <string.h>

typedef struct {
    uint32_t phase;
    uint32_t lfsr;
    uint8_t  env;
    uint8_t  env_stage; /* 0=off, 1=attack, 2=decay, 3=sustain, 4=release */
    uint8_t  prev_gate;
    uint32_t env_acc;
} c64_sid_voice_t;

typedef struct {
    c64_sid_voice_t voice[3];
    uint32_t sample_rate;
} c64_sid_t;

static void c64_sid_init(c64_sid_t *s, uint32_t sample_rate) {
    memset(s, 0, sizeof(*s));
    s->sample_rate = sample_rate ? sample_rate : 48000u;
    for (int v = 0; v < 3; v++) s->voice[v].lfsr = 0x7FFFF8u;
}

/* Apply ordered gate edges even when several fall between audio blocks. */
static inline void c64_sid_gate(c64_sid_t *s, uint8_t v, uint8_t gate) {
    if (gate != s->voice[v].prev_gate) {
        s->voice[v].env_stage = gate ? 1u : 4u;
        s->voice[v].prev_gate = gate;
    }
}

static void c64_sid_render(c64_sid_t *s, const uint8_t *regs, int16_t *out, int count) {
    static const uint16_t rate_ms[16] = {
        2, 8, 16, 24, 38, 56, 68, 80, 100, 250, 500, 800, 1000, 3000, 5000, 8000
    };
    uint8_t master_vol = regs[0x18] & 0x0Fu;
    /* Phase step multiplier: 1,022,727 Hz NTSC / sample_rate */
    uint32_t clk_mul = (uint32_t)((1022727ULL + (s->sample_rate >> 1)) / s->sample_rate);
    uint32_t ms_scale = s->sample_rate / 1000u;
    if (ms_scale == 0u) ms_scale = 1u;

    for (int v = 0; v < 3; v++) {
        c64_sid_gate(s, (uint8_t)v, regs[v * 7 + 4] & 1u);
    }

    for (int i = 0; i < count; i++) {
        int32_t mix = 0;
        for (int v = 0; v < 3; v++) {
            c64_sid_voice_t *vc = &s->voice[v];
            uint16_t freq = (uint16_t)regs[v * 7] | ((uint16_t)regs[v * 7 + 1] << 8);
            uint16_t pw   = (uint16_t)regs[v * 7 + 2] | ((uint16_t)(regs[v * 7 + 3] & 0x0Fu) << 8);
            uint8_t  ctrl = regs[v * 7 + 4];
            uint8_t  ad   = regs[v * 7 + 5];
            uint8_t  sr   = regs[v * 7 + 6];
            uint8_t  sust = (uint8_t)((sr >> 4) * 17u);

            vc->env_acc += 256u;
            if (vc->env_stage == 1u) {
                uint32_t th = (uint32_t)rate_ms[ad >> 4] * ms_scale;
                if (vc->env_acc >= th) {
                    vc->env_acc = 0u;
                    if (vc->env < 255u) vc->env++;
                    else vc->env_stage = 2u;
                }
            } else if (vc->env_stage == 2u) {
                uint32_t th = (uint32_t)rate_ms[ad & 15u] * ms_scale * 3u;
                if (vc->env_acc >= th) {
                    vc->env_acc = 0u;
                    if (vc->env > sust) vc->env--;
                    else vc->env_stage = 3u;
                }
            } else if (vc->env_stage == 3u) {
                if (vc->env > sust) vc->env_stage = 2u;
            } else if (vc->env_stage == 4u) {
                uint32_t th = (uint32_t)rate_ms[sr & 15u] * ms_scale * 3u;
                if (vc->env_acc >= th) {
                    vc->env_acc = 0u;
                    if (vc->env > 0u) vc->env--;
                    else vc->env_stage = 0u;
                }
            }

            uint32_t step = (uint32_t)freq * clk_mul;
            uint32_t old_ph = vc->phase;
            uint32_t edges = (((old_ph + 0x080000u) & 0xFFFFFu) + step) >> 20;
            vc->phase = (old_ph + step) & 0xFFFFFFu;
            while (edges--) {
                uint32_t bit = ((vc->lfsr >> 22) ^ (vc->lfsr >> 17)) & 1u;
                vc->lfsr = ((vc->lfsr << 1) | bit) & 0x7FFFFFu;
            }

            int32_t wave = 0;
            uint16_t top12 = (uint16_t)(vc->phase >> 12);
            if (ctrl & 0x40u) {
                wave = (top12 >= pw) ? 127 : -128;
            } else if (ctrl & 0x20u) {
                wave = (int32_t)(top12 >> 4) - 128;
            } else if (ctrl & 0x10u) {
                uint16_t t = (top12 & 0x800u) ? (uint16_t)(~top12 & 0x7FFu) : (uint16_t)(top12 & 0x7FFu);
                wave = (int32_t)(t >> 3) - 128;
            } else if (ctrl & 0x80u) {
                uint32_t r = vc->lfsr;
                uint32_t n = ((r >> 15) & 0x80u) | ((r >> 14) & 0x40u) |
                             ((r >> 11) & 0x20u) | ((r >> 9)  & 0x10u) |
                             ((r >> 8)  & 0x08u) | ((r >> 5)  & 0x04u) |
                             ((r >> 3)  & 0x02u) | ((r >> 2)  & 0x01u);
                wave = (int32_t)n - 128;
            }
            mix += (wave * (int32_t)vc->env) >> 4;
        }
        mix = (mix * (int32_t)master_vol) / 15;
        if (mix > 32767) mix = 32767;
        if (mix < -32768) mix = -32768;
        out[i] = (int16_t)mix;
    }
}

#endif /* C64_SHARED_SID_H */
