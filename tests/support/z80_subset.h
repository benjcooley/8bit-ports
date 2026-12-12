/* Test-only instruction oracle. It executes bytes extracted from the checked-in
 * disassembly; no translated gameplay formulas live here. Only S/Z/H/N/C flags
 * and opcodes consumed by this batch are implemented. P/V and undocumented
 * flags are not modeled. Unsupported opcodes abort.
 * This is not linked into pacman_arcade.c and is not a general Z80 emulator.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { Z80_C = 1, Z80_N = 2, Z80_H = 16, Z80_Z = 64, Z80_S = 128 };
typedef struct {
    uint8_t a, f, b, c, d, e, h, l;
    uint16_t ix, iy, sp, pc;
    uint8_t memory[65536];
    uint8_t executable[65536];
    uint32_t instructions;
} z80_t;

static uint16_t z80_word(const z80_t *cpu, uint16_t address)
{
    return (uint16_t)((uint16_t)cpu->memory[address] |
        ((uint16_t)cpu->memory[(uint16_t)(address + 1u)] << 8));
}

static void z80_store_word(z80_t *cpu, uint16_t address, uint16_t value)
{
    cpu->memory[address] = (uint8_t)value;
    cpu->memory[(uint16_t)(address + 1u)] = (uint8_t)(value >> 8);
}

static uint16_t z80_hl(const z80_t *cpu)
{
    return (uint16_t)((uint16_t)cpu->l | ((uint16_t)cpu->h << 8));
}

static uint16_t z80_de(const z80_t *cpu)
{
    return (uint16_t)((uint16_t)cpu->e | ((uint16_t)cpu->d << 8));
}

static uint16_t z80_bc(const z80_t *cpu)
{
    return (uint16_t)((uint16_t)cpu->c | ((uint16_t)cpu->b << 8));
}

static void z80_set_hl(z80_t *cpu, uint16_t value)
{
    cpu->l = (uint8_t)value;
    cpu->h = (uint8_t)(value >> 8);
}

static void z80_set_de(z80_t *cpu, uint16_t value)
{
    cpu->e = (uint8_t)value;
    cpu->d = (uint8_t)(value >> 8);
}

static void z80_set_bc(z80_t *cpu, uint16_t value)
{
    cpu->c = (uint8_t)value;
    cpu->b = (uint8_t)(value >> 8);
}

static uint8_t z80_fetch(z80_t *cpu)
{
    uint8_t value;
    if (cpu->executable[cpu->pc] == 0u) {
        fprintf(stderr, "oracle instruction fetch outside verified code at %04x\n", cpu->pc);
        abort();
    }
    value = cpu->memory[cpu->pc];
    cpu->pc = (uint16_t)(cpu->pc + 1u);
    return value;
}

static uint16_t z80_fetch_word(z80_t *cpu)
{
    uint16_t low = z80_fetch(cpu);
    uint16_t high = z80_fetch(cpu);
    return (uint16_t)(low | (high << 8));
}

static void z80_push(z80_t *cpu, uint16_t value)
{
    cpu->sp = (uint16_t)(cpu->sp - 2u);
    z80_store_word(cpu, cpu->sp, value);
}

static uint16_t z80_pop(z80_t *cpu)
{
    uint16_t value = z80_word(cpu, cpu->sp);
    cpu->sp = (uint16_t)(cpu->sp + 2u);
    return value;
}

static uint8_t *z80_reg(z80_t *cpu, uint8_t reg)
{
    switch (reg & 7u) {
    case 0: return &cpu->b;
    case 1: return &cpu->c;
    case 2: return &cpu->d;
    case 3: return &cpu->e;
    case 4: return &cpu->h;
    case 5: return &cpu->l;
    case 6: return &cpu->memory[z80_hl(cpu)];
    default: return &cpu->a;
    }
}

static void z80_flags(z80_t *cpu, uint8_t value, uint8_t carry)
{
    cpu->f = (uint8_t)((value & Z80_S) | (value == 0u ? Z80_Z : 0u) | carry);
}

static void z80_add_a_carry(z80_t *cpu, uint8_t value, uint8_t carry)
{
    uint8_t previous = cpu->a;
    uint16_t sum = (uint16_t)previous + value + carry;
    cpu->a = (uint8_t)sum;
    z80_flags(cpu, cpu->a, (uint8_t)(sum > 255u));
    if ((previous & 15u) + (value & 15u) + carry > 15u) cpu->f |= Z80_H;
}

static void z80_add_a(z80_t *cpu, uint8_t value)
{
    z80_add_a_carry(cpu, value, 0u);
}

static void z80_sub_a(z80_t *cpu, uint8_t value, uint8_t compare)
{
    uint8_t previous = cpu->a;
    uint8_t result = (uint8_t)(previous - value);
    z80_flags(cpu, result, (uint8_t)(previous < value));
    cpu->f |= (uint8_t)(Z80_N | ((previous & 15u) < (value & 15u) ? Z80_H : 0u));
    if (compare == 0u) cpu->a = result;
}

static void z80_add_hl(z80_t *cpu, uint16_t value)
{
    uint16_t previous = z80_hl(cpu);
    uint32_t sum = (uint32_t)previous + value;
    z80_set_hl(cpu, (uint16_t)sum);
    cpu->f = (uint8_t)((cpu->f & (Z80_S | Z80_Z)) | (sum > 65535u ? Z80_C : 0u) |
        ((previous & 4095u) + (value & 4095u) > 4095u ? Z80_H : 0u));
}

static void z80_increment(z80_t *cpu, uint8_t *reg, uint8_t decrement)
{
    uint8_t previous = *reg;
    *reg = (uint8_t)(previous + (decrement != 0u ? -1 : 1));
    z80_flags(cpu, *reg, (uint8_t)(cpu->f & Z80_C));
    if (decrement != 0u) {
        cpu->f |= (uint8_t)(Z80_N | ((previous & 15u) == 0u ? Z80_H : 0u));
    } else if ((previous & 15u) == 15u) cpu->f |= Z80_H;
}

static void z80_daa(z80_t *cpu)
{
    /* Zilog UM0080, DAA: S/Z from the result, N unchanged, H/C adjusted.
     * The official valid-BCD table is completed for every A/C/H/N input by
     * https://worldofspectrum.org/faq/reference/z80reference.htm (DAA).
     * Both correction decisions use the original A, including malformed BCD.
     * Independent selftests use Young/Donati/Ramsoft's piecewise tables.
     */
    uint8_t previous = cpu->a;
    uint8_t negative = (uint8_t)(cpu->f & Z80_N);
    uint8_t carry = (uint8_t)(previous > 0x99u || (cpu->f & Z80_C) != 0u);
    uint8_t correction = carry != 0u ? 0x60u : 0u;
    if ((previous & 15u) > 9u || (cpu->f & Z80_H) != 0u) correction |= 6u;
    cpu->a = (uint8_t)(negative != 0u ? previous - correction : previous + correction);
    z80_flags(cpu, cpu->a, carry);
    cpu->f |= (uint8_t)(negative | ((previous ^ cpu->a) & Z80_H));
}

static void z80_bad(const z80_t *cpu, uint16_t start, uint8_t opcode)
{
    fprintf(stderr, "unsupported oracle opcode %02x at %04x (pc=%04x)\n",
            opcode, start, cpu->pc);
    abort();
}

static void z80_step(z80_t *cpu)
{
    uint16_t start = cpu->pc;
    uint8_t opcode = z80_fetch(cpu);
    uint16_t address, value;
    uint8_t *reg, byte;
    ++cpu->instructions;

    if (opcode >= 0x40u && opcode <= 0x7fu && opcode != 0x76u) {
        byte = *z80_reg(cpu, (uint8_t)(opcode & 7u));
        *z80_reg(cpu, (uint8_t)((opcode >> 3) & 7u)) = byte;
        return;
    }
    if (opcode >= 0x80u && opcode <= 0x87u) {
        z80_add_a(cpu, *z80_reg(cpu, (uint8_t)(opcode & 7u)));
        return;
    }
    if (opcode >= 0x90u && opcode <= 0x97u) {
        z80_sub_a(cpu, *z80_reg(cpu, (uint8_t)(opcode & 7u)), 0u);
        return;
    }
    if (opcode >= 0xb8u && opcode <= 0xbfu) {
        z80_sub_a(cpu, *z80_reg(cpu, (uint8_t)(opcode & 7u)), 1u);
        return;
    }
    if ((opcode & 0xc7u) == 0x04u || (opcode & 0xc7u) == 0x05u) {
        reg = z80_reg(cpu, (uint8_t)((opcode >> 3) & 7u));
        z80_increment(cpu, reg, (uint8_t)(opcode & 1u));
        return;
    }
    if ((opcode & 0xc7u) == 0xc7u) {
        z80_push(cpu, cpu->pc);
        cpu->pc = (uint16_t)(opcode & 0x38u);
        return;
    }
    switch (opcode) {
    case 0x00: return;
    case 0x01: z80_set_bc(cpu, z80_fetch_word(cpu)); return;
    case 0x02: cpu->memory[z80_bc(cpu)] = cpu->a; return;
    case 0x03: z80_set_bc(cpu, (uint16_t)(z80_bc(cpu) + 1u)); return;
    case 0x06: cpu->b = z80_fetch(cpu); return;
    case 0x07:
        byte = cpu->a;
        cpu->a = (uint8_t)((byte << 1) | (byte >> 7));
        cpu->f = (uint8_t)((cpu->f & (Z80_S | Z80_Z)) | (byte >> 7)); return;
    case 0x09: z80_add_hl(cpu, z80_bc(cpu)); return;
    case 0x0a: cpu->a = cpu->memory[z80_bc(cpu)]; return;
    case 0x0e: cpu->c = z80_fetch(cpu); return;
    case 0x0f:
        byte = cpu->a;
        cpu->a = (uint8_t)((byte >> 1) | (byte << 7));
        cpu->f = (uint8_t)((cpu->f & (Z80_S | Z80_Z)) | (byte & 1u)); return;
    case 0x10:
        byte = z80_fetch(cpu); cpu->b = (uint8_t)(cpu->b - 1u);
        if (cpu->b != 0u) cpu->pc = (uint16_t)(cpu->pc + (byte < 128u ? byte : byte - 256));
        return;
    case 0x11: z80_set_de(cpu, z80_fetch_word(cpu)); return;
    case 0x12: cpu->memory[z80_de(cpu)] = cpu->a; return;
    case 0x13: z80_set_de(cpu, (uint16_t)(z80_de(cpu) + 1u)); return;
    case 0x16: cpu->d = z80_fetch(cpu); return;
    case 0x19: z80_add_hl(cpu, z80_de(cpu)); return;
    case 0x1a: cpu->a = cpu->memory[z80_de(cpu)]; return;
    case 0x1b: z80_set_de(cpu, (uint16_t)(z80_de(cpu) - 1u)); return;
    case 0x18: case 0x20: case 0x28: case 0x30: case 0x38:
        byte = z80_fetch(cpu);
        if (opcode == 0x18u ||
            (opcode == 0x20u && (cpu->f & Z80_Z) == 0u) ||
            (opcode == 0x28u && (cpu->f & Z80_Z) != 0u) ||
            (opcode == 0x30u && (cpu->f & Z80_C) == 0u) ||
            (opcode == 0x38u && (cpu->f & Z80_C) != 0u)) {
            /* Explicit displacement avoids implementation-defined signed cast. */
            cpu->pc = (uint16_t)(cpu->pc + (byte < 128u ? byte : byte - 256));
        }
        return;
    case 0x21: z80_set_hl(cpu, z80_fetch_word(cpu)); return;
    case 0x22:
        address = z80_fetch_word(cpu); z80_store_word(cpu, address, z80_hl(cpu));
        return;
    case 0x23: z80_set_hl(cpu, (uint16_t)(z80_hl(cpu) + 1u)); return;
    case 0x26: cpu->h = z80_fetch(cpu); return;
    case 0x27: z80_daa(cpu); return;
    case 0x29: z80_add_hl(cpu, z80_hl(cpu)); return;
    case 0x2a: address = z80_fetch_word(cpu); z80_set_hl(cpu, z80_word(cpu, address)); return;
    case 0x2b: z80_set_hl(cpu, (uint16_t)(z80_hl(cpu) - 1u)); return;
    case 0x2e: cpu->l = z80_fetch(cpu); return;
    case 0x32: address = z80_fetch_word(cpu); cpu->memory[address] = cpu->a; return;
    case 0x36: byte = z80_fetch(cpu); cpu->memory[z80_hl(cpu)] = byte; return;
    case 0x37: cpu->f = (uint8_t)((cpu->f & (Z80_S | Z80_Z)) | Z80_C); return;
    case 0x3a: address = z80_fetch_word(cpu); cpu->a = cpu->memory[address]; return;
    case 0x3e: cpu->a = z80_fetch(cpu); return;
    case 0x3f: /* CCF: old C becomes H, C is complemented; N clears. */
        byte = (uint8_t)(cpu->f & Z80_C);
        cpu->f = (uint8_t)((cpu->f & (Z80_S | Z80_Z)) |
            (byte != 0u ? Z80_H : Z80_C)); return;
    case 0x8c: case 0x8e: /* ADC A,H / ADC A,(HL). */
        z80_add_a_carry(cpu, *z80_reg(cpu, (uint8_t)(opcode & 7u)), (uint8_t)(cpu->f & Z80_C)); return;
    case 0xa1: cpu->a &= cpu->c; z80_flags(cpu, cpu->a, Z80_H); return;
    case 0xa7: z80_flags(cpu, cpu->a, Z80_H); return;
    case 0xaf: cpu->a = 0u; z80_flags(cpu, 0u, 0u); return;
    case 0xb5: cpu->a |= cpu->l; z80_flags(cpu, cpu->a, 0u); return;
    case 0xbe: z80_sub_a(cpu, cpu->memory[z80_hl(cpu)], 1u); return;
    case 0xc1: z80_set_bc(cpu, z80_pop(cpu)); return;
    case 0xc2: case 0xca: case 0xd2: case 0xda: case 0xfa:
        address = z80_fetch_word(cpu);
        if ((opcode == 0xc2u && (cpu->f & Z80_Z) == 0u) ||
            (opcode == 0xcau && (cpu->f & Z80_Z) != 0u) ||
            (opcode == 0xd2u && (cpu->f & Z80_C) == 0u) ||
            (opcode == 0xdau && (cpu->f & Z80_C) != 0u) ||
            (opcode == 0xfau && (cpu->f & Z80_S) != 0u)) cpu->pc = address;
        return;
    case 0xc3: cpu->pc = z80_fetch_word(cpu); return;
    case 0xc5: z80_push(cpu, z80_bc(cpu)); return;
    case 0xc6: z80_add_a(cpu, z80_fetch(cpu)); return;
    case 0xc9: cpu->pc = z80_pop(cpu); return;
    case 0xc0: case 0xc8: case 0xd0: case 0xd8: case 0xf8:
        if ((opcode == 0xc0u && (cpu->f & Z80_Z) == 0u) ||
            (opcode == 0xc8u && (cpu->f & Z80_Z) != 0u) ||
            (opcode == 0xd0u && (cpu->f & Z80_C) == 0u) ||
            (opcode == 0xd8u && (cpu->f & Z80_C) != 0u) ||
            (opcode == 0xf8u && (cpu->f & Z80_S) != 0u)) cpu->pc = z80_pop(cpu);
        return;
    case 0xcd:
        address = z80_fetch_word(cpu); z80_push(cpu, cpu->pc); cpu->pc = address;
        return;
    case 0xd1: z80_set_de(cpu, z80_pop(cpu)); return;
    case 0xd5: z80_push(cpu, z80_de(cpu)); return;
    case 0xd6: z80_sub_a(cpu, z80_fetch(cpu), 0u); return;
    case 0xcc: case 0xdc:
        address = z80_fetch_word(cpu);
        if ((cpu->f & (opcode == 0xccu ? Z80_Z : Z80_C)) != 0u) {
            z80_push(cpu, cpu->pc); cpu->pc = address;
        }
        return;
    case 0xe1: z80_set_hl(cpu, z80_pop(cpu)); return;
    case 0xe5: z80_push(cpu, z80_hl(cpu)); return;
    case 0xe6:
        cpu->a &= z80_fetch(cpu); z80_flags(cpu, cpu->a, Z80_H); return;
    case 0xe9: cpu->pc = z80_hl(cpu); return;
    case 0xeb:
        value = z80_hl(cpu); z80_set_hl(cpu, z80_de(cpu)); z80_set_de(cpu, value);
        return;
    case 0xee:
        cpu->a ^= z80_fetch(cpu); z80_flags(cpu, cpu->a, 0u); return;
    case 0xf1:
        value = z80_pop(cpu); cpu->a = (uint8_t)(value >> 8); cpu->f = (uint8_t)value;
        return;
    case 0xf5: z80_push(cpu, (uint16_t)(((uint16_t)cpu->a << 8) | cpu->f)); return;
    case 0xfe: z80_sub_a(cpu, z80_fetch(cpu), 1u); return;
    case 0xcb:
        opcode = z80_fetch(cpu);
        reg = z80_reg(cpu, (uint8_t)(opcode & 7u));
        byte = *reg;
        if (opcode == 0x46u || opcode == 0x47u || opcode == 0x4fu || opcode == 0x57u || opcode == 0x5fu) {
            /* BIT 0,(HL) / BIT 0..3,A: S is unobserved here and unspecified
             * in Zilog's manual, so this subset chooses zero. */
            uint8_t mask = (uint8_t)(1u << ((opcode >> 3) & 7u));
            cpu->f = (uint8_t)((cpu->f & Z80_C) | Z80_H | ((byte & mask) == 0u ? Z80_Z : 0u));
        } else if (opcode == 0xc6u || opcode == 0xceu || opcode == 0xd6u ||
                   opcode == 0xdeu || opcode == 0xeeu) {
            /* SET 0/1/2/3/5,(HL), with every flag unchanged. */
            *reg = (uint8_t)(byte | (uint8_t)(1u << ((opcode >> 3) & 7u)));
        } else if (opcode == 0x86u || opcode == 0x8eu || opcode == 0xaeu || opcode == 0xbeu) {
            /* RES 0/1/5/7,(HL), also leaves every flag unchanged. */
            *reg = (uint8_t)(byte & (uint8_t)~(uint8_t)(1u << ((opcode >> 3) & 7u)));
        } else if ((opcode & 0xf8u) == 0x20u) { /* SLA r */
            *reg = (uint8_t)(byte << 1); z80_flags(cpu, *reg, (uint8_t)(byte >> 7));
        } else if ((opcode & 0xf8u) == 0x38u) { /* SRL r */
            *reg = (uint8_t)(byte >> 1); z80_flags(cpu, *reg, (uint8_t)(byte & 1u));
        } else if ((opcode & 0xf8u) == 0x10u) { /* RL r */
            *reg = (uint8_t)((byte << 1) | (cpu->f & Z80_C));
            z80_flags(cpu, *reg, (uint8_t)(byte >> 7));
        } else z80_bad(cpu, start, opcode);
        return;
    case 0xdd: case 0xfd: {
        uint16_t *index = opcode == 0xddu ? &cpu->ix : &cpu->iy;
        opcode = z80_fetch(cpu);
        if (opcode == 0x21u) { *index = z80_fetch_word(cpu); return; }
        if (opcode == 0x23u) { *index = (uint16_t)(*index + 1u); return; }
        if (opcode == 0x19u) {
            uint16_t previous = *index;
            uint32_t sum = (uint32_t)previous + z80_de(cpu);
            *index = (uint16_t)sum;
            cpu->f = (uint8_t)((cpu->f & (Z80_S | Z80_Z)) | (sum > 65535u ? Z80_C : 0u) |
                ((previous & 4095u) + (z80_de(cpu) & 4095u) > 4095u ? Z80_H : 0u));
            return;
        }
        if (opcode == 0xe5u) { z80_push(cpu, *index); return; }
        if (opcode == 0xe1u) { *index = z80_pop(cpu); return; }
        byte = z80_fetch(cpu);
        address = (uint16_t)(*index + (byte < 128u ? byte : byte - 256));
        if (opcode == 0xcbu) {
            opcode = z80_fetch(cpu);
            if (opcode != 0x16u) { z80_bad(cpu, start, opcode); return; }
            /* Documented RL (IX/IY+d): memory only, no register copy. */
            byte = cpu->memory[address];
            cpu->memory[address] = (uint8_t)((byte << 1) | (cpu->f & Z80_C));
            z80_flags(cpu, cpu->memory[address], (uint8_t)(byte >> 7));
        } else if ((opcode & 0xc7u) == 0x46u && opcode != 0x76u) {
            *z80_reg(cpu, (uint8_t)((opcode >> 3) & 7u)) = cpu->memory[address];
        } else if (opcode == 0x34u) {
            z80_increment(cpu, &cpu->memory[address], 0u);
        } else if (opcode == 0x36u) cpu->memory[address] = z80_fetch(cpu);
        else if (opcode == 0x86u) z80_add_a(cpu, cpu->memory[address]);
        else if (opcode == 0x96u) z80_sub_a(cpu, cpu->memory[address], 0u);
        else if (opcode == 0xb6u) {
            cpu->a |= cpu->memory[address]; z80_flags(cpu, cpu->a, 0u);
        }
        else z80_bad(cpu, start, opcode);
        return;
    }
    case 0xed:
        opcode = z80_fetch(cpu);
        if (opcode == 0x6au) { /* ADC HL,HL: rotate a movement-pattern word. */
            uint16_t previous = z80_hl(cpu);
            uint8_t carry = (uint8_t)(cpu->f & Z80_C);
            uint32_t sum = (uint32_t)previous * 2u + carry;
            value = (uint16_t)sum;
            z80_set_hl(cpu, value);
            cpu->f = (uint8_t)(((value >> 8) & Z80_S) |
                (value == 0u ? Z80_Z : 0u) | (sum > 65535u ? Z80_C : 0u) |
                ((previous & 4095u) * 2u + carry > 4095u ? Z80_H : 0u));
            return;
        }
        if (opcode == 0x42u || opcode == 0x52u) {
            uint32_t lhs = z80_hl(cpu);
            uint32_t carry = cpu->f & Z80_C;
            uint16_t operand = opcode == 0x42u ? z80_bc(cpu) : z80_de(cpu);
            uint32_t rhs = (uint32_t)operand + carry;
            uint8_t half = (uint8_t)((lhs & 4095u) < (operand & 4095u) + carry ? Z80_H : 0u);
            value = (uint16_t)(lhs - rhs);
            z80_set_hl(cpu, value);
            cpu->f = (uint8_t)(((value >> 8) & Z80_S) |
                (value == 0u ? Z80_Z : 0u) | (lhs < rhs ? Z80_C : 0u) | half | Z80_N);
            return;
        }
        if (opcode == 0xa0u || opcode == 0xb0u) { /* LDI, or one repeating LDIR byte. */
            cpu->memory[z80_de(cpu)] = cpu->memory[z80_hl(cpu)];
            z80_set_hl(cpu, (uint16_t)(z80_hl(cpu) + 1u));
            z80_set_de(cpu, (uint16_t)(z80_de(cpu) + 1u));
            z80_set_bc(cpu, (uint16_t)(z80_bc(cpu) - 1u));
            cpu->f &= (Z80_S | Z80_Z | Z80_C);
            if (opcode == 0xb0u && z80_bc(cpu) != 0u) cpu->pc = (uint16_t)(cpu->pc - 2u);
            return;
        }
        address = z80_fetch_word(cpu);
        if (opcode == 0x4bu) z80_set_bc(cpu, z80_word(cpu, address));
        else if (opcode == 0x5bu) z80_set_de(cpu, z80_word(cpu, address));
        else if (opcode == 0x53u) z80_store_word(cpu, address, z80_de(cpu));
        else z80_bad(cpu, start, opcode);
        return;
    default: z80_bad(cpu, start, opcode);
    }
}

static void z80_run_until(z80_t *cpu, uint16_t entry, uint16_t end)
{
    cpu->pc = entry;
    cpu->instructions = 0u;
    while (cpu->pc != end) {
        if (cpu->instructions > 5000u) {
            fprintf(stderr, "oracle step budget at %04x, entry %04x\n", cpu->pc, entry);
            abort();
        }
        z80_step(cpu);
    }
}

static void z80_call(z80_t *cpu, uint16_t entry)
{
    cpu->sp = 0x6000u;
    z80_push(cpu, 0xffffu);
    z80_run_until(cpu, entry, 0xffffu);
    if (cpu->sp != 0x6000u) abort();
}
