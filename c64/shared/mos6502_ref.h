/* Minimal, fail-closed NMOS 6502 reference CPU for executing verified
 * original Commodore 64 Impossible Mission routines during host testing.
 * Supports documented instructions (including decimal-mode ADC/SBC) and
 * rejects any undocumented opcode or runaway loop. */
#ifndef IM_MOS6502_REF_H
#define IM_MOS6502_REF_H

#include <assert.h>
#include <stdint.h>
#include <string.h>

enum {
    MOS_C = 0x01u,
    MOS_Z = 0x02u,
    MOS_I = 0x04u,
    MOS_D = 0x08u,
    MOS_B = 0x10u,
    MOS_U = 0x20u,
    MOS_V = 0x40u,
    MOS_N = 0x80u
};

typedef struct {
    uint8_t mem[65536];
    uint8_t a, x, y, sp, p;
    uint16_t pc;
    uint8_t vic_d012;
    uint8_t vic_d018;
    uint8_t vic_d019;
    uint8_t vic_d021;
    uint8_t vic_d022;
    uint8_t vic_d023;
    uint8_t vic_d024;
    uint8_t vic_d028[3];
    uint8_t vic_d01e;
    uint8_t sid_d40b;
    uint8_t sid_d412;
    uint8_t sid_gate_off;
    uint32_t steps;
} mos6502_t;

static inline uint8_t mos_rd(mos6502_t *c, uint16_t addr)
{
    if (addr == 0xd012u) return c->vic_d012;
    if (addr == 0xd018u) return c->vic_d018;
    if (addr == 0xd019u) return c->vic_d019;
    if (addr == 0xd021u) return c->vic_d021;
    if (addr == 0xd022u) return c->vic_d022;
    if (addr == 0xd023u) return c->vic_d023;
    if (addr == 0xd024u) return c->vic_d024;
    if (addr == 0xd01eu) { uint8_t v = c->vic_d01e; c->vic_d01e = 0u; return v; }
    if (addr >= 0xd028u && addr <= 0xd02au) return c->vic_d028[addr - 0xd028u];
    return c->mem[addr];
}

static inline void mos_wr(mos6502_t *c, uint16_t addr, uint8_t val)
{
    if (addr == 0xd012u) { c->vic_d012 = val; return; }
    if (addr == 0xd018u) { c->vic_d018 = val; return; }
    if (addr == 0xd019u) { c->vic_d019 &= (uint8_t)~val; return; }
    if (addr == 0xd021u) { c->vic_d021 = val; return; }
    if (addr == 0xd022u) { c->vic_d022 = val; return; }
    if (addr == 0xd023u) { c->vic_d023 = val; return; }
    if (addr == 0xd024u) { c->vic_d024 = val; return; }
    if (addr >= 0xd028u && addr <= 0xd02au) { c->vic_d028[addr - 0xd028u] = val; return; }
    if (addr == 0xd40bu) { c->sid_d40b = val; return; }
    if (addr == 0xd412u) {
        c->sid_d412 = val;
        if (val == 0x08u && c->sid_d40b == 0x08u) {
            c->sid_gate_off++;
        }
        return;
    }
    c->mem[addr] = val;
}

static inline uint8_t mos_zn(mos6502_t *c, uint8_t v)
{
    c->p = (uint8_t)((c->p & (uint8_t)~(MOS_Z | MOS_N)) |
                     (v == 0u ? MOS_Z : 0u) | (v & MOS_N));
    return v;
}

static inline void mos_push(mos6502_t *c, uint8_t v)
{
    c->mem[0x0100u + c->sp] = v;
    c->sp = (uint8_t)(c->sp - 1u);
}

static inline uint8_t mos_pop(mos6502_t *c)
{
    c->sp = (uint8_t)(c->sp + 1u);
    return c->mem[0x0100u + c->sp];
}

static inline uint16_t mos_rd16(mos6502_t *c, uint16_t addr)
{
    return (uint16_t)(mos_rd(c, addr) | ((uint16_t)mos_rd(c, (uint16_t)(addr + 1u)) << 8));
}

static inline uint16_t mos_zp16(mos6502_t *c, uint8_t zp)
{
    return (uint16_t)(c->mem[zp] | ((uint16_t)c->mem[(uint8_t)(zp + 1u)] << 8));
}

static inline void mos_adc(mos6502_t *c, uint8_t v)
{
    uint8_t cin = (uint8_t)(c->p & MOS_C);
    if ((c->p & MOS_D) != 0u) {
        uint16_t lo = (uint16_t)((c->a & 0x0fu) + (v & 0x0fu) + cin);
        uint16_t hi = (uint16_t)((c->a >> 4) + (v >> 4));
        if (lo > 9u) { lo += 6u; hi += 1u; }
        if (hi > 9u) { hi += 6u; }
        c->p = (uint8_t)((c->p & (uint8_t)~MOS_C) | (hi > 15u ? MOS_C : 0u));
        c->a = mos_zn(c, (uint8_t)(((hi & 0x0fu) << 4) | (lo & 0x0fu)));
    } else {
        uint16_t sum = (uint16_t)c->a + v + cin;
        uint8_t res = (uint8_t)sum;
        uint8_t ov = (uint8_t)((~(c->a ^ v) & (c->a ^ res)) & 0x80u);
        c->p = (uint8_t)((c->p & (uint8_t)~(MOS_C | MOS_V)) |
                         (sum > 0xffu ? MOS_C : 0u) | (ov ? MOS_V : 0u));
        c->a = mos_zn(c, res);
    }
}

static inline void mos_sbc(mos6502_t *c, uint8_t v)
{
    uint8_t borrow = (uint8_t)(1u - (c->p & MOS_C));
    if ((c->p & MOS_D) != 0u) {
        int lo = (int)(c->a & 0x0fu) - (int)(v & 0x0fu) - (int)borrow;
        int hi = (int)(c->a >> 4) - (int)(v >> 4);
        if (lo < 0) { lo -= 6; hi -= 1; }
        if (hi < 0) { hi -= 6; }
        c->p = (uint8_t)((c->p & (uint8_t)~MOS_C) | (hi >= 0 ? MOS_C : 0u));
        c->a = mos_zn(c, (uint8_t)((((uint8_t)hi & 0x0fu) << 4) | ((uint8_t)lo & 0x0fu)));
    } else {
        mos_adc(c, (uint8_t)~v);
    }
}

static inline void mos_cmp(mos6502_t *c, uint8_t reg, uint8_t v)
{
    c->p = (uint8_t)((c->p & (uint8_t)~MOS_C) | (reg >= v ? MOS_C : 0u));
    mos_zn(c, (uint8_t)(reg - v));
}

static inline void mos_branch(mos6502_t *c, int cond)
{
    int8_t rel = (int8_t)mos_rd(c, c->pc++);
    if (cond) {
        c->pc = (uint16_t)(c->pc + rel);
    }
}

static void mos_step(mos6502_t *c)
{
    uint8_t op = mos_rd(c, c->pc++);
    uint16_t addr;
    uint8_t v, carry;
    c->steps++;
    switch (op) {
    /* Loads */
    case 0xa9: c->a = mos_zn(c, mos_rd(c, c->pc++)); break;
    case 0xa5: c->a = mos_zn(c, mos_rd(c, mos_rd(c, c->pc++))); break;
    case 0xb5: c->a = mos_zn(c, mos_rd(c, (uint8_t)(mos_rd(c, c->pc++) + c->x))); break;
    case 0xad: addr = mos_rd16(c, c->pc); c->pc += 2u; c->a = mos_zn(c, mos_rd(c, addr)); break;
    case 0xbd: addr = (uint16_t)(mos_rd16(c, c->pc) + c->x); c->pc += 2u; c->a = mos_zn(c, mos_rd(c, addr)); break;
    case 0xb9: addr = (uint16_t)(mos_rd16(c, c->pc) + c->y); c->pc += 2u; c->a = mos_zn(c, mos_rd(c, addr)); break;
    case 0xb1: addr = (uint16_t)(mos_zp16(c, mos_rd(c, c->pc++)) + c->y); c->a = mos_zn(c, mos_rd(c, addr)); break;
    case 0xa2: c->x = mos_zn(c, mos_rd(c, c->pc++)); break;
    case 0xa6: c->x = mos_zn(c, mos_rd(c, mos_rd(c, c->pc++))); break;
    case 0xae: addr = mos_rd16(c, c->pc); c->pc += 2u; c->x = mos_zn(c, mos_rd(c, addr)); break;
    case 0xbe: addr = (uint16_t)(mos_rd16(c, c->pc) + c->y); c->pc += 2u; c->x = mos_zn(c, mos_rd(c, addr)); break;
    case 0xa0: c->y = mos_zn(c, mos_rd(c, c->pc++)); break;
    case 0xa4: c->y = mos_zn(c, mos_rd(c, mos_rd(c, c->pc++))); break;
    case 0xb4: c->y = mos_zn(c, mos_rd(c, (uint8_t)(mos_rd(c, c->pc++) + c->x))); break;
    case 0xac: addr = mos_rd16(c, c->pc); c->pc += 2u; c->y = mos_zn(c, mos_rd(c, addr)); break;
    case 0xbc: addr = (uint16_t)(mos_rd16(c, c->pc) + c->x); c->pc += 2u; c->y = mos_zn(c, mos_rd(c, addr)); break;
    /* Stores */
    case 0x85: mos_wr(c, mos_rd(c, c->pc++), c->a); break;
    case 0x95: mos_wr(c, (uint8_t)(mos_rd(c, c->pc++) + c->x), c->a); break;
    case 0x8d: addr = mos_rd16(c, c->pc); c->pc += 2u; mos_wr(c, addr, c->a); break;
    case 0x9d: addr = (uint16_t)(mos_rd16(c, c->pc) + c->x); c->pc += 2u; mos_wr(c, addr, c->a); break;
    case 0x99: addr = (uint16_t)(mos_rd16(c, c->pc) + c->y); c->pc += 2u; mos_wr(c, addr, c->a); break;
    case 0x91: addr = (uint16_t)(mos_zp16(c, mos_rd(c, c->pc++)) + c->y); mos_wr(c, addr, c->a); break;
    case 0x86: mos_wr(c, mos_rd(c, c->pc++), c->x); break;
    case 0x96: mos_wr(c, (uint8_t)(mos_rd(c, c->pc++) + c->y), c->x); break;
    case 0x8e: addr = mos_rd16(c, c->pc); c->pc += 2u; mos_wr(c, addr, c->x); break;
    case 0x84: mos_wr(c, mos_rd(c, c->pc++), c->y); break;
    case 0x94: mos_wr(c, (uint8_t)(mos_rd(c, c->pc++) + c->x), c->y); break;
    case 0x8c: addr = mos_rd16(c, c->pc); c->pc += 2u; mos_wr(c, addr, c->y); break;
    /* Transfers & stack */
    case 0xaa: c->x = mos_zn(c, c->a); break;
    case 0x8a: c->a = mos_zn(c, c->x); break;
    case 0xa8: c->y = mos_zn(c, c->a); break;
    case 0x98: c->a = mos_zn(c, c->y); break;
    case 0x9a: c->sp = c->x; break;
    case 0xba: c->x = mos_zn(c, c->sp); break;
    case 0x48: mos_push(c, c->a); break;
    case 0x68: c->a = mos_zn(c, mos_pop(c)); break;
    case 0x08: mos_push(c, (uint8_t)(c->p | MOS_B | MOS_U)); break;
    case 0x28: c->p = (uint8_t)((mos_pop(c) & (uint8_t)~MOS_B) | MOS_U); break;
    /* Inc / Dec */
    case 0xe8: c->x = mos_zn(c, (uint8_t)(c->x + 1u)); break;
    case 0xca: c->x = mos_zn(c, (uint8_t)(c->x - 1u)); break;
    case 0xc8: c->y = mos_zn(c, (uint8_t)(c->y + 1u)); break;
    case 0x88: c->y = mos_zn(c, (uint8_t)(c->y - 1u)); break;
    case 0xe6: addr = mos_rd(c, c->pc++); mos_wr(c, addr, mos_zn(c, (uint8_t)(mos_rd(c, addr) + 1u))); break;
    case 0xf6: addr = (uint8_t)(mos_rd(c, c->pc++) + c->x); mos_wr(c, addr, mos_zn(c, (uint8_t)(mos_rd(c, addr) + 1u))); break;
    case 0xc6: addr = mos_rd(c, c->pc++); mos_wr(c, addr, mos_zn(c, (uint8_t)(mos_rd(c, addr) - 1u))); break;
    case 0xd6: addr = (uint8_t)(mos_rd(c, c->pc++) + c->x); mos_wr(c, addr, mos_zn(c, (uint8_t)(mos_rd(c, addr) - 1u))); break;
    case 0xee: addr = mos_rd16(c, c->pc); c->pc += 2u; mos_wr(c, addr, mos_zn(c, (uint8_t)(mos_rd(c, addr) + 1u))); break;
    case 0xfe: addr = (uint16_t)(mos_rd16(c, c->pc) + c->x); c->pc += 2u; mos_wr(c, addr, mos_zn(c, (uint8_t)(mos_rd(c, addr) + 1u))); break;
    case 0xce: addr = mos_rd16(c, c->pc); c->pc += 2u; mos_wr(c, addr, mos_zn(c, (uint8_t)(mos_rd(c, addr) - 1u))); break;
    case 0xde: addr = (uint16_t)(mos_rd16(c, c->pc) + c->x); c->pc += 2u; mos_wr(c, addr, mos_zn(c, (uint8_t)(mos_rd(c, addr) - 1u))); break;
    /* Logic & BIT */
    case 0x29: c->a = mos_zn(c, (uint8_t)(c->a & mos_rd(c, c->pc++))); break;
    case 0x25: c->a = mos_zn(c, (uint8_t)(c->a & mos_rd(c, mos_rd(c, c->pc++)))); break;
    case 0x35: c->a = mos_zn(c, (uint8_t)(c->a & mos_rd(c, (uint8_t)(mos_rd(c, c->pc++) + c->x)))); break;
    case 0x2d: addr = mos_rd16(c, c->pc); c->pc += 2u; c->a = mos_zn(c, (uint8_t)(c->a & mos_rd(c, addr))); break;
    case 0x3d: addr = (uint16_t)(mos_rd16(c, c->pc) + c->x); c->pc += 2u; c->a = mos_zn(c, (uint8_t)(c->a & mos_rd(c, addr))); break;
    case 0x39: addr = (uint16_t)(mos_rd16(c, c->pc) + c->y); c->pc += 2u; c->a = mos_zn(c, (uint8_t)(c->a & mos_rd(c, addr))); break;
    case 0x31: addr = (uint16_t)(mos_zp16(c, mos_rd(c, c->pc++)) + c->y); c->a = mos_zn(c, (uint8_t)(c->a & mos_rd(c, addr))); break;
    case 0x09: c->a = mos_zn(c, (uint8_t)(c->a | mos_rd(c, c->pc++))); break;
    case 0x05: c->a = mos_zn(c, (uint8_t)(c->a | mos_rd(c, mos_rd(c, c->pc++)))); break;
    case 0x15: c->a = mos_zn(c, (uint8_t)(c->a | mos_rd(c, (uint8_t)(mos_rd(c, c->pc++) + c->x)))); break;
    case 0x0d: addr = mos_rd16(c, c->pc); c->pc += 2u; c->a = mos_zn(c, (uint8_t)(c->a | mos_rd(c, addr))); break;
    case 0x1d: addr = (uint16_t)(mos_rd16(c, c->pc) + c->x); c->pc += 2u; c->a = mos_zn(c, (uint8_t)(c->a | mos_rd(c, addr))); break;
    case 0x19: addr = (uint16_t)(mos_rd16(c, c->pc) + c->y); c->pc += 2u; c->a = mos_zn(c, (uint8_t)(c->a | mos_rd(c, addr))); break;
    case 0x11: addr = (uint16_t)(mos_zp16(c, mos_rd(c, c->pc++)) + c->y); c->a = mos_zn(c, (uint8_t)(c->a | mos_rd(c, addr))); break;
    case 0x49: c->a = mos_zn(c, (uint8_t)(c->a ^ mos_rd(c, c->pc++))); break;
    case 0x45: c->a = mos_zn(c, (uint8_t)(c->a ^ mos_rd(c, mos_rd(c, c->pc++)))); break;
    case 0x55: c->a = mos_zn(c, (uint8_t)(c->a ^ mos_rd(c, (uint8_t)(mos_rd(c, c->pc++) + c->x)))); break;
    case 0x4d: addr = mos_rd16(c, c->pc); c->pc += 2u; c->a = mos_zn(c, (uint8_t)(c->a ^ mos_rd(c, addr))); break;
    case 0x5d: addr = (uint16_t)(mos_rd16(c, c->pc) + c->x); c->pc += 2u; c->a = mos_zn(c, (uint8_t)(c->a ^ mos_rd(c, addr))); break;
    case 0x59: addr = (uint16_t)(mos_rd16(c, c->pc) + c->y); c->pc += 2u; c->a = mos_zn(c, (uint8_t)(c->a ^ mos_rd(c, addr))); break;
    case 0x51: addr = (uint16_t)(mos_zp16(c, mos_rd(c, c->pc++)) + c->y); c->a = mos_zn(c, (uint8_t)(c->a ^ mos_rd(c, addr))); break;
    case 0x24:
        v = mos_rd(c, mos_rd(c, c->pc++));
        c->p = (uint8_t)((c->p & (uint8_t)~(MOS_Z | MOS_N | MOS_V)) |
                         ((c->a & v) == 0u ? MOS_Z : 0u) | (v & (MOS_N | MOS_V)));
        break;
    case 0x2c:
        addr = mos_rd16(c, c->pc); c->pc += 2u;
        v = mos_rd(c, addr);
        c->p = (uint8_t)((c->p & (uint8_t)~(MOS_Z | MOS_N | MOS_V)) |
                         ((c->a & v) == 0u ? MOS_Z : 0u) | (v & (MOS_N | MOS_V)));
        break;
    /* Arithmetic & Compare */
    case 0x69: mos_adc(c, mos_rd(c, c->pc++)); break;
    case 0x65: mos_adc(c, mos_rd(c, mos_rd(c, c->pc++))); break;
    case 0x75: mos_adc(c, mos_rd(c, (uint8_t)(mos_rd(c, c->pc++) + c->x))); break;
    case 0x6d: addr = mos_rd16(c, c->pc); c->pc += 2u; mos_adc(c, mos_rd(c, addr)); break;
    case 0x7d: addr = (uint16_t)(mos_rd16(c, c->pc) + c->x); c->pc += 2u; mos_adc(c, mos_rd(c, addr)); break;
    case 0x79: addr = (uint16_t)(mos_rd16(c, c->pc) + c->y); c->pc += 2u; mos_adc(c, mos_rd(c, addr)); break;
    case 0x71: addr = (uint16_t)(mos_zp16(c, mos_rd(c, c->pc++)) + c->y); mos_adc(c, mos_rd(c, addr)); break;
    case 0xe9: mos_sbc(c, mos_rd(c, c->pc++)); break;
    case 0xe5: mos_sbc(c, mos_rd(c, mos_rd(c, c->pc++))); break;
    case 0xf5: mos_sbc(c, mos_rd(c, (uint8_t)(mos_rd(c, c->pc++) + c->x))); break;
    case 0xed: addr = mos_rd16(c, c->pc); c->pc += 2u; mos_sbc(c, mos_rd(c, addr)); break;
    case 0xfd: addr = (uint16_t)(mos_rd16(c, c->pc) + c->x); c->pc += 2u; mos_sbc(c, mos_rd(c, addr)); break;
    case 0xf9: addr = (uint16_t)(mos_rd16(c, c->pc) + c->y); c->pc += 2u; mos_sbc(c, mos_rd(c, addr)); break;
    case 0xf1: addr = (uint16_t)(mos_zp16(c, mos_rd(c, c->pc++)) + c->y); mos_sbc(c, mos_rd(c, addr)); break;
    case 0xc9: mos_cmp(c, c->a, mos_rd(c, c->pc++)); break;
    case 0xc5: mos_cmp(c, c->a, mos_rd(c, mos_rd(c, c->pc++))); break;
    case 0xd5: mos_cmp(c, c->a, mos_rd(c, (uint8_t)(mos_rd(c, c->pc++) + c->x))); break;
    case 0xcd: addr = mos_rd16(c, c->pc); c->pc += 2u; mos_cmp(c, c->a, mos_rd(c, addr)); break;
    case 0xdd: addr = (uint16_t)(mos_rd16(c, c->pc) + c->x); c->pc += 2u; mos_cmp(c, c->a, mos_rd(c, addr)); break;
    case 0xd9: addr = (uint16_t)(mos_rd16(c, c->pc) + c->y); c->pc += 2u; mos_cmp(c, c->a, mos_rd(c, addr)); break;
    case 0xd1: addr = (uint16_t)(mos_zp16(c, mos_rd(c, c->pc++)) + c->y); mos_cmp(c, c->a, mos_rd(c, addr)); break;
    case 0xe0: mos_cmp(c, c->x, mos_rd(c, c->pc++)); break;
    case 0xe4: mos_cmp(c, c->x, mos_rd(c, mos_rd(c, c->pc++))); break;
    case 0xc0: mos_cmp(c, c->y, mos_rd(c, c->pc++)); break;
    case 0xc4: mos_cmp(c, c->y, mos_rd(c, mos_rd(c, c->pc++))); break;
    /* Shifts & Rotates */
    case 0x0a:
        c->p = (uint8_t)((c->p & (uint8_t)~MOS_C) | ((c->a >> 7) & MOS_C));
        c->a = mos_zn(c, (uint8_t)(c->a << 1));
        break;
    case 0x06:
        addr = mos_rd(c, c->pc++); v = mos_rd(c, addr);
        c->p = (uint8_t)((c->p & (uint8_t)~MOS_C) | ((v >> 7) & MOS_C));
        mos_wr(c, addr, mos_zn(c, (uint8_t)(v << 1)));
        break;
    case 0x16:
        addr = (uint8_t)(mos_rd(c, c->pc++) + c->x); v = mos_rd(c, addr);
        c->p = (uint8_t)((c->p & (uint8_t)~MOS_C) | ((v >> 7) & MOS_C));
        mos_wr(c, addr, mos_zn(c, (uint8_t)(v << 1)));
        break;
    case 0x0e:
        addr = mos_rd16(c, c->pc); c->pc += 2u; v = mos_rd(c, addr);
        c->p = (uint8_t)((c->p & (uint8_t)~MOS_C) | ((v >> 7) & MOS_C));
        mos_wr(c, addr, mos_zn(c, (uint8_t)(v << 1)));
        break;
    case 0x1e:
        addr = (uint16_t)(mos_rd16(c, c->pc) + c->x); c->pc += 2u; v = mos_rd(c, addr);
        c->p = (uint8_t)((c->p & (uint8_t)~MOS_C) | ((v >> 7) & MOS_C));
        mos_wr(c, addr, mos_zn(c, (uint8_t)(v << 1)));
        break;
    case 0x4a:
        c->p = (uint8_t)((c->p & (uint8_t)~MOS_C) | (c->a & MOS_C));
        c->a = mos_zn(c, (uint8_t)(c->a >> 1));
        break;
    case 0x46:
        addr = mos_rd(c, c->pc++); v = mos_rd(c, addr);
        c->p = (uint8_t)((c->p & (uint8_t)~MOS_C) | (v & MOS_C));
        mos_wr(c, addr, mos_zn(c, (uint8_t)(v >> 1)));
        break;
    case 0x56:
        addr = (uint8_t)(mos_rd(c, c->pc++) + c->x); v = mos_rd(c, addr);
        c->p = (uint8_t)((c->p & (uint8_t)~MOS_C) | (v & MOS_C));
        mos_wr(c, addr, mos_zn(c, (uint8_t)(v >> 1)));
        break;
    case 0x4e:
        addr = mos_rd16(c, c->pc); c->pc += 2u; v = mos_rd(c, addr);
        c->p = (uint8_t)((c->p & (uint8_t)~MOS_C) | (v & MOS_C));
        mos_wr(c, addr, mos_zn(c, (uint8_t)(v >> 1)));
        break;
    case 0x5e:
        addr = (uint16_t)(mos_rd16(c, c->pc) + c->x); c->pc += 2u; v = mos_rd(c, addr);
        c->p = (uint8_t)((c->p & (uint8_t)~MOS_C) | (v & MOS_C));
        mos_wr(c, addr, mos_zn(c, (uint8_t)(v >> 1)));
        break;
    case 0x2a:
        carry = (uint8_t)(c->p & MOS_C);
        c->p = (uint8_t)((c->p & (uint8_t)~MOS_C) | ((c->a >> 7) & MOS_C));
        c->a = mos_zn(c, (uint8_t)((c->a << 1) | carry));
        break;
    case 0x26:
        addr = mos_rd(c, c->pc++); v = mos_rd(c, addr); carry = (uint8_t)(c->p & MOS_C);
        c->p = (uint8_t)((c->p & (uint8_t)~MOS_C) | ((v >> 7) & MOS_C));
        mos_wr(c, addr, mos_zn(c, (uint8_t)((v << 1) | carry)));
        break;
    case 0x36:
        addr = (uint8_t)(mos_rd(c, c->pc++) + c->x); v = mos_rd(c, addr); carry = (uint8_t)(c->p & MOS_C);
        c->p = (uint8_t)((c->p & (uint8_t)~MOS_C) | ((v >> 7) & MOS_C));
        mos_wr(c, addr, mos_zn(c, (uint8_t)((v << 1) | carry)));
        break;
    case 0x2e:
        addr = mos_rd16(c, c->pc); c->pc += 2u; v = mos_rd(c, addr); carry = (uint8_t)(c->p & MOS_C);
        c->p = (uint8_t)((c->p & (uint8_t)~MOS_C) | ((v >> 7) & MOS_C));
        mos_wr(c, addr, mos_zn(c, (uint8_t)((v << 1) | carry)));
        break;
    case 0x3e:
        addr = (uint16_t)(mos_rd16(c, c->pc) + c->x); c->pc += 2u; v = mos_rd(c, addr); carry = (uint8_t)(c->p & MOS_C);
        c->p = (uint8_t)((c->p & (uint8_t)~MOS_C) | ((v >> 7) & MOS_C));
        mos_wr(c, addr, mos_zn(c, (uint8_t)((v << 1) | carry)));
        break;
    case 0x6a:
        carry = (uint8_t)(c->p & MOS_C);
        c->p = (uint8_t)((c->p & (uint8_t)~MOS_C) | (c->a & MOS_C));
        c->a = mos_zn(c, (uint8_t)((c->a >> 1) | (carry << 7)));
        break;
    case 0x66:
        addr = mos_rd(c, c->pc++); v = mos_rd(c, addr); carry = (uint8_t)(c->p & MOS_C);
        c->p = (uint8_t)((c->p & (uint8_t)~MOS_C) | (v & MOS_C));
        mos_wr(c, addr, mos_zn(c, (uint8_t)((v >> 1) | (carry << 7))));
        break;
    case 0x76:
        addr = (uint8_t)(mos_rd(c, c->pc++) + c->x); v = mos_rd(c, addr); carry = (uint8_t)(c->p & MOS_C);
        c->p = (uint8_t)((c->p & (uint8_t)~MOS_C) | (v & MOS_C));
        mos_wr(c, addr, mos_zn(c, (uint8_t)((v >> 1) | (carry << 7))));
        break;
    case 0x6e:
        addr = mos_rd16(c, c->pc); c->pc += 2u; v = mos_rd(c, addr); carry = (uint8_t)(c->p & MOS_C);
        c->p = (uint8_t)((c->p & (uint8_t)~MOS_C) | (v & MOS_C));
        mos_wr(c, addr, mos_zn(c, (uint8_t)((v >> 1) | (carry << 7))));
        break;
    case 0x7e:
        addr = (uint16_t)(mos_rd16(c, c->pc) + c->x); c->pc += 2u; v = mos_rd(c, addr); carry = (uint8_t)(c->p & MOS_C);
        c->p = (uint8_t)((c->p & (uint8_t)~MOS_C) | (v & MOS_C));
        mos_wr(c, addr, mos_zn(c, (uint8_t)((v >> 1) | (carry << 7))));
        break;
    /* Flags */
    case 0x18: c->p &= (uint8_t)~MOS_C; break;
    case 0x38: c->p |= MOS_C; break;
    case 0x58: c->p &= (uint8_t)~MOS_I; break;
    case 0x78: c->p |= MOS_I; break;
    case 0xd8: c->p &= (uint8_t)~MOS_D; break;
    case 0xf8: c->p |= MOS_D; break;
    case 0xb8: c->p &= (uint8_t)~MOS_V; break;
    /* Branches */
    case 0x10: mos_branch(c, (c->p & MOS_N) == 0u); break;
    case 0x30: mos_branch(c, (c->p & MOS_N) != 0u); break;
    case 0x50: mos_branch(c, (c->p & MOS_V) == 0u); break;
    case 0x70: mos_branch(c, (c->p & MOS_V) != 0u); break;
    case 0x90: mos_branch(c, (c->p & MOS_C) == 0u); break;
    case 0xb0: mos_branch(c, (c->p & MOS_C) != 0u); break;
    case 0xd0: mos_branch(c, (c->p & MOS_Z) == 0u); break;
    case 0xf0: mos_branch(c, (c->p & MOS_Z) != 0u); break;
    /* Control flow */
    case 0x4c: c->pc = mos_rd16(c, c->pc); break;
    case 0x20:
        addr = mos_rd16(c, c->pc);
        c->pc = (uint16_t)(c->pc + 1u);
        mos_push(c, (uint8_t)(c->pc >> 8));
        mos_push(c, (uint8_t)c->pc);
        c->pc = addr;
        break;
    case 0x60: {
        uint8_t lo = mos_pop(c);
        uint8_t hi = mos_pop(c);
        c->pc = (uint16_t)(((uint16_t)hi << 8) | lo) + 1u;
        break;
    }
    case 0x40: {
        uint8_t flags = mos_pop(c);
        uint8_t lo = mos_pop(c);
        uint8_t hi = mos_pop(c);
        c->p = (uint8_t)((flags & (uint8_t)~MOS_B) | MOS_U);
        c->pc = (uint16_t)(((uint16_t)hi << 8) | lo);
        break;
    }
    case 0xea: break;
    default:
        assert(0 && "Unhandled NMOS 6502 opcode");
    }
}

/* Call a 6502 subroutine at entry and run until synthetic RTS to $FFFE. */
static void mos_call(mos6502_t *c, uint16_t entry, uint32_t limit)
{
    uint16_t ret = 0xfffdu; /* RTS adds 1 -> $FFFE sentinel */
    mos_push(c, (uint8_t)(ret >> 8));
    mos_push(c, (uint8_t)ret);
    c->pc = entry;
    c->steps = 0u;
    while (c->pc != 0xfffeu) {
        assert(c->steps < limit);
        mos_step(c);
    }
}

/* Invoke an IRQ handler at entry (pushing PC=$FFFE and P) until RTI. */
static void mos_irq(mos6502_t *c, uint16_t entry, uint32_t limit)
{
    mos_push(c, 0xffu);
    mos_push(c, 0xfeu);
    mos_push(c, (uint8_t)(c->p & (uint8_t)~MOS_B));
    c->pc = entry;
    c->steps = 0u;
    while (c->pc != 0xfffeu) {
        assert(c->steps < limit);
        mos_step(c);
    }
}

#endif
