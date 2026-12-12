/* Independent tests of the instruction oracle, with hand-written byte streams
 * and arithmetic expectations. No translated Pac-Man routine is included.
 * Scope: the C/Z/S/H/N subset used by this translation batch. Zilog's
 * Z80 CPU User Manual specifies the instructions and unaffected flags:
 * https://www.zilog.com/docs/z80/um0080.pdf
 */
#include <inttypes.h>
#include "z80_subset.h"

static z80_t cpu;
static uint32_t checks;

static void check(uint8_t condition, const char *message, uint32_t a, uint32_t b)
{
    ++checks;
    if (condition == 0u) {
        fprintf(stderr, "Z80 selftest %s: %" PRIu32 ", %" PRIu32 "\n", message, a, b);
        exit(1);
    }
}

static void code(uint16_t address, const uint8_t *bytes, uint8_t length)
{
    uint8_t i;
    for (i = 0u; i < length; ++i) {
        uint16_t at = (uint16_t)(address + i);
        cpu.memory[at] = bytes[i];
        cpu.executable[at] = 1u;
    }
}

static void step(void)
{
    cpu.pc = 0x8000u;
    z80_step(&cpu);
}

static uint16_t hl(void)
{
    return (uint16_t)(((uint16_t)cpu.h << 8) | cpu.l);
}

static uint8_t csz(uint32_t result, uint32_t mask, uint8_t carry)
{
    return (uint8_t)(((result & mask) == 0u ? 0x40u : 0u) |
                     ((result & ((mask + 1u) / 2u)) != 0u ? 0x80u : 0u) | carry);
}

static uint8_t byte_add_flags(uint16_t left, uint16_t right, uint8_t carry)
{
    uint16_t sum = (uint16_t)(left + right + carry);
    return (uint8_t)(csz(sum, 255u, (uint8_t)(sum >= 256u)) |
        ((left % 16u) + (right % 16u) + carry >= 16u ? 0x10u : 0u));
}

static uint8_t byte_sub_flags(uint16_t left, uint16_t right)
{
    return (uint8_t)(csz(left + 256u - right, 255u, (uint8_t)(left < right)) |
        0x02u | (left % 16u < right % 16u ? 0x10u : 0u));
}

static uint8_t increment_flags(uint16_t before, uint8_t carry, uint8_t decrement)
{
    uint16_t result = (uint16_t)(before + (decrement != 0u ? 255u : 1u));
    return (uint8_t)(csz(result, 255u, carry) |
        (decrement != 0u ? (0x02u | (before % 16u == 0u ? 0x10u : 0u)) :
                           (before % 16u == 15u ? 0x10u : 0u)));
}

static void arithmetic_bytes(void)
{
    uint16_t a, b;
    uint8_t incoming, operation;
    static const uint8_t opcodes[] = { 0xc6u, 0xd6u, 0xfeu };
    for (operation = 0u; operation < 3u; ++operation) {
        uint8_t bytes[2] = { opcodes[operation], 0u };
        code(0x8000u, bytes, 2u);
        for (a = 0u; a < 256u; ++a) {
            for (b = 0u; b < 256u; ++b) {
                uint32_t result = operation == 0u ? (uint32_t)a + b :
                    (uint32_t)a + 256u - b;
                uint8_t expected = operation == 0u ? byte_add_flags(a, b, 0u) : byte_sub_flags(a, b);
                cpu.memory[0x8001u] = (uint8_t)b;
                for (incoming = 0u; incoming < 8u; ++incoming) {
                    cpu.a = (uint8_t)a;
                    cpu.f = (uint8_t)(((incoming & 1u) != 0u ? 1u : 0u) |
                                     ((incoming & 2u) != 0u ? 64u : 0u) |
                                     ((incoming & 4u) != 0u ? 128u : 0u) | 0x12u);
                    step();
                    check((uint8_t)(cpu.a == (operation == 2u ? (uint8_t)a : (uint8_t)result)),
                          "ADD/SUB/CP value", a, b);
                    check((uint8_t)((cpu.f & 0xd3u) == expected),
                          "ADD/SUB/CP C/Z/S/H/N (incoming C/H/N ignored)", a, b);
                }
            }
        }
    }
}

static void arithmetic_words(void)
{
    static const uint16_t operands[] = { 0u, 1u, 255u, 256u, 32767u, 32768u, 65535u };
    static const uint8_t operations[][2] = {
        { 0x09u, 0u }, { 0x19u, 0u }, { 0x29u, 0u },
        { 0xddu, 0x19u }, { 0xfdu, 0x19u }, { 0xedu, 0x52u }, { 0xedu, 0x42u }
    };
    uint32_t a;
    uint8_t index, operation, incoming;
    for (operation = 0u; operation < 7u; ++operation) {
        code(0x8000u, operations[operation], operation < 3u ? 1u : 2u);
        for (a = 0u; a < 65536u; ++a) {
            for (index = 0u; index < sizeof operands / sizeof operands[0]; ++index) {
                uint32_t b = operation == 2u ? a : operands[index];
                for (incoming = 0u; incoming < 8u; ++incoming) {
                    uint8_t carry_in = (uint8_t)(incoming & 1u);
                    uint8_t zero_in = (uint8_t)(((incoming & 2u) != 0u ? 64u : 0u) |
                                                ((incoming & 4u) != 0u ? 128u : 0u));
                    uint32_t result = operation >= 5u ? a + 65536u - b - carry_in : a + b;
                    uint8_t expected = operation >= 5u ?
                        (uint8_t)(csz(result, 65535u, (uint8_t)(a < b + carry_in)) | 0x02u |
                                  (a % 4096u < b % 4096u + carry_in ? 0x10u : 0u)) :
                        (uint8_t)(zero_in | (a + b > 65535u ? 1u : 0u) |
                                  (a % 4096u + b % 4096u >= 4096u ? 0x10u : 0u));
                    cpu.h = (uint8_t)(a >> 8); cpu.l = (uint8_t)a;
                    cpu.b = (uint8_t)(b >> 8); cpu.c = (uint8_t)b;
                    cpu.d = (uint8_t)(b >> 8); cpu.e = (uint8_t)b;
                    if (operation == 6u) { cpu.d ^= 0xffu; cpu.e ^= 0xffu; }
                    cpu.ix = (uint16_t)a; cpu.iy = (uint16_t)a;
                    cpu.f = (uint8_t)(carry_in | zero_in | 0x12u);
                    step();
                    check((uint8_t)((operation == 3u ? cpu.ix : operation == 4u ? cpu.iy : hl()) == (uint16_t)result),
                          "word arithmetic value", a, b);
                    check((uint8_t)((cpu.f & 0xd3u) == expected),
                          "word ADD/SBC C/Z/S/H/N", a, b);
                    if (operation == 6u) check((uint8_t)(z80_bc(&cpu) == b &&
                        z80_de(&cpu) == (uint16_t)(b ^ 0xffffu)),
                        "SBC HL,BC reads BC and preserves both source pairs", a, b);
                }
            }
        }
    }
}

static void shifts_bits_and_increment(void)
{
    static const uint8_t shifts[][2] = { {0xcbu,0x24u}, {0xcbu,0x3fu}, {0xcbu,0x10u}, {0xcbu,0x47u} };
    uint16_t value;
    uint8_t carry, operation;
    for (operation = 0u; operation < 4u; ++operation) {
        code(0x8000u, shifts[operation], 2u);
        for (value = 0u; value < 256u; ++value) {
            for (carry = 0u; carry < 2u; ++carry) {
                uint16_t result = operation == 0u ? (uint16_t)(value * 2u) :
                    operation == 1u ? (uint16_t)(value / 2u) :
                    operation == 2u ? (uint16_t)(value * 2u + carry) : value;
                uint8_t expected_c = operation == 1u ? (uint8_t)(value % 2u) :
                    operation == 3u ? carry : (uint8_t)(value >= 128u);
                uint8_t expected_z = (uint8_t)((operation == 3u ? value % 2u == 0u : (uint8_t)result == 0u) ? 64u : 0u);
                uint8_t expected_s = (uint8_t)(operation != 3u && ((uint8_t)result & 128u) != 0u ? 128u : 0u);
                cpu.h = cpu.a = cpu.b = (uint8_t)value;
                cpu.f = (uint8_t)(carry | 64u | 128u | 0x12u);
                step();
                check((uint8_t)((operation == 0u ? cpu.h : operation == 2u ? cpu.b : cpu.a) == (uint8_t)result),
                      "SLA/SRL/RL/BIT value", operation, value);
                check((uint8_t)((cpu.f & (operation == 3u ? 0x53u : 0xd3u)) ==
                               (uint8_t)(expected_s | expected_z | expected_c | (operation == 3u ? 0x10u : 0u))),
                      "SLA/SRL/RL/BIT flags", operation, value);
            }
        }
    }
    for (operation = 0u; operation < 2u; ++operation) {
        uint8_t opcode = operation == 0u ? 0x0du : 0x34u;
        code(0x8000u, &opcode, 1u);
        for (value = 0u; value < 256u; ++value) {
            for (carry = 0u; carry < 2u; ++carry) {
                uint8_t result = (uint8_t)(operation == 0u ? value + 255u : value + 1u);
                cpu.h = 0x90u; cpu.l = 0u;
                cpu.c = (uint8_t)value; cpu.memory[0x9000u] = (uint8_t)value;
                cpu.f = (uint8_t)(carry | 64u | 128u);
                step();
                check((uint8_t)((operation == 0u ? cpu.c : cpu.memory[0x9000u]) == result &&
                    (cpu.f & 0xd3u) == increment_flags(value, carry, (uint8_t)(operation == 0u))),
                    "INC/DEC C/Z/S/H/N", operation, value);
            }
        }
    }
}

static void branches(void)
{
    static const uint16_t origins[] = { 0x8000u, 0x00feu, 0xfffeu };
    static const uint8_t jumps[] = { 0xc2u, 0xcau, 0xd2u, 0xdau };
    uint16_t flags, offset;
    uint8_t index, operation;
    for (index = 0u; index < sizeof origins / sizeof origins[0]; ++index) {
        for (operation = 0u; operation < 2u; ++operation) {
            for (offset = 0u; offset < 256u; ++offset) {
                uint8_t bytes[2] = { operation == 0u ? 0x20u : 0x28u, (uint8_t)offset };
                int32_t delta = offset < 128u ? (int32_t)offset : -(int32_t)(256u - offset);
                code(origins[index], bytes, 2u);
                for (flags = 0u; flags < 256u; ++flags) {
                    uint8_t take = (uint8_t)((operation == 1u) == ((flags & 64u) != 0u));
                    uint16_t expected = (uint16_t)((int32_t)origins[index] + 2 + (take != 0u ? delta : 0));
                    cpu.pc = origins[index]; cpu.f = (uint8_t)flags;
                    z80_step(&cpu);
                    check((uint8_t)(cpu.pc == expected && cpu.f == flags), "JR signed post-fetch offset", offset, flags);
                }
            }
        }
    }
    for (operation = 0u; operation < 4u; ++operation) {
        uint8_t bytes[3] = { jumps[operation], 0x34u, 0x12u };
        code(0x8000u, bytes, 3u);
        for (flags = 0u; flags < 256u; ++flags) {
            uint8_t flag = operation < 2u ? (uint8_t)(flags & 64u) : (uint8_t)(flags & 1u);
            uint8_t take = (uint8_t)((operation & 1u) != 0u ? flag != 0u : flag == 0u);
            cpu.f = (uint8_t)flags; step();
            check((uint8_t)(cpu.pc == (take != 0u ? 0x1234u : 0x8003u) && cpu.f == flags),
                  "JP C/Z condition and flags", operation, flags);
        }
    }
}

static void indexed_operands(void)
{
    static const uint16_t bases[] = { 0u, 1u, 127u, 255u, 256u, 32767u, 65408u, 65535u };
    static const uint8_t loads[] = { 0x46u, 0x4eu, 0x56u, 0x5eu, 0x66u, 0x6eu, 0x7eu };
    uint8_t bank, index, destination;
    uint16_t displacement;
    for (bank = 0u; bank < 2u; ++bank) {
        for (index = 0u; index < sizeof bases / sizeof bases[0]; ++index) {
            for (displacement = 0u; displacement < 256u; ++displacement) {
                int32_t delta = displacement < 128u ? (int32_t)displacement : -(int32_t)(256u - displacement);
                uint16_t address = (uint16_t)((int32_t)bases[index] + delta);
                uint8_t value = (uint8_t)(displacement * 17u + 0x53u);
                /* Keep test instruction storage separate from its data. */
                if (address >= 0x8000u && address <= 0x8002u) continue;
                for (destination = 0u; destination < sizeof loads; ++destination) {
                    uint8_t bytes[3] = { bank == 0u ? 0xddu : 0xfdu, loads[destination], (uint8_t)displacement };
                    uint8_t *registers[] = { &cpu.b, &cpu.c, &cpu.d, &cpu.e, &cpu.h, &cpu.l, &cpu.a };
                    code(0x8000u, bytes, 3u);
                    cpu.ix = cpu.iy = bases[index]; cpu.f = 0xa5u;
                    cpu.b = cpu.c = cpu.d = cpu.e = cpu.h = cpu.l = cpu.a = 0x11u;
                    cpu.memory[address] = value;
                    step();
                    check((uint8_t)(*registers[destination] == value && cpu.ix == bases[index] &&
                        cpu.iy == bases[index] && cpu.f == 0xa5u && cpu.pc == 0x8003u),
                        "indexed load (H/L are real H/L)", destination, displacement);
                }
                {
                    uint8_t bytes[3] = { bank == 0u ? 0xddu : 0xfdu, 0x86u, (uint8_t)displacement };
                    code(0x8000u, bytes, 3u);
                    cpu.ix = cpu.iy = bases[index]; cpu.a = 0xf1u; cpu.f = 0x41u;
                    cpu.memory[address] = value; step();
                    check((uint8_t)(cpu.a == (uint8_t)(241u + value) &&
                        (cpu.f & 0xd3u) == byte_add_flags(241u, value, 0u)),
                        "indexed ADD", displacement, value);
                }
            }
        }
    }
}

static void stack_calls_and_exchange(void)
{
    static const uint16_t stacks[] = { 0u, 1u, 0xffffu, 0x6000u };
    static const uint8_t pushes[][2] = { {0xc5u,0u}, {0xe5u,0u}, {0xf5u,0u}, {0xddu,0xe5u}, {0xfdu,0xe5u} };
    static const uint8_t pops[][2] = { {0xc1u,0u}, {0xe1u,0u}, {0xf1u,0u}, {0xddu,0xe1u}, {0xfdu,0xe1u} };
    uint32_t value;
    uint8_t index, operation;
    for (operation = 0u; operation < 5u; ++operation) {
        uint8_t size = operation < 3u ? 1u : 2u;
        code(0x8000u, pushes[operation], size);
        code(0x8010u, pops[operation], size);
        for (index = 0u; index < sizeof stacks / sizeof stacks[0]; ++index) {
            for (value = 0u; value < 65536u; ++value) {
                uint16_t low_address = (uint16_t)(stacks[index] - 2u);
                cpu.b = cpu.h = cpu.a = (uint8_t)(value >> 8);
                cpu.c = cpu.l = cpu.f = (uint8_t)value;
                cpu.ix = cpu.iy = (uint16_t)value; cpu.sp = stacks[index];
                step();
                check((uint8_t)(cpu.sp == low_address && cpu.memory[low_address] == (uint8_t)value &&
                    cpu.memory[(uint16_t)(stacks[index] - 1u)] == (uint8_t)(value >> 8)),
                    "PUSH layout and wrapping SP", value, stacks[index]);
                cpu.a = cpu.b = cpu.h = 0u; cpu.f = cpu.c = cpu.l = 0u;
                cpu.ix = cpu.iy = 0u; cpu.pc = 0x8010u; z80_step(&cpu);
                check((uint8_t)(cpu.sp == stacks[index] &&
                    (operation == 0u ? (uint16_t)(((uint16_t)cpu.b << 8) | cpu.c) :
                     operation == 1u ? hl() : operation == 2u ? (uint16_t)(((uint16_t)cpu.a << 8) | cpu.f) :
                     operation == 3u ? cpu.ix : cpu.iy) == value), "POP word/AF/index", value, operation);
            }
        }
    }
    {
        static const uint8_t outer[] = { 0xcdu, 0x10u, 0x80u, 0x3eu, 0x17u, 0xc9u };
        static const uint8_t inner[] = { 0x3eu, 0x25u, 0xc9u };
        code(0x8000u, outer, sizeof outer); code(0x8010u, inner, sizeof inner);
        cpu.sp = 0x6000u; step();
        check((uint8_t)(cpu.pc == 0x8010u && cpu.sp == 0x5ffeu && cpu.memory[0x5ffeu] == 3u &&
            cpu.memory[0x5fffu] == 0x80u), "CALL pushes next instruction", 0u, 0u);
        z80_call(&cpu, 0x8000u);
        check((uint8_t)(cpu.a == 0x17u && cpu.pc == 0xffffu && cpu.sp == 0x6000u), "nested CALL/RET", 0u, 0u);
    }
    {
        uint8_t opcode = 0xebu;
        code(0x8000u, &opcode, 1u);
        cpu.h = 0x12u; cpu.l = 0x34u; cpu.d = 0xabu; cpu.e = 0xcdu; cpu.f = 0xa5u;
        cpu.b = 0x56u; cpu.c = 0x78u; cpu.ix = 0x9810u; cpu.iy = 0x7654u;
        step();
        check((uint8_t)(hl() == 0xabcdu && cpu.d == 0x12u && cpu.e == 0x34u && cpu.b == 0x56u &&
            cpu.c == 0x78u && cpu.ix == 0x9810u && cpu.iy == 0x7654u && cpu.f == 0xa5u),
            "EX DE,HL is not EXX", 0u, 0u);
    }
}

/* Instructions newly consumed by the scheduler. These are ISA expectations,
 * independent of the game clock, ring layout, and timer dispatch formulas. */
static void scheduler_instructions(void)
{
    uint16_t value, flags, offset;
    uint8_t operation;
    static const uint8_t increments[] = { 0x0cu, 0x1cu, 0x2cu, 0x3cu, 0x35u };
    {
        uint16_t addend;
        uint8_t carry;
        uint8_t opcode = 0x8cu; /* ADC A,H in the RST10 table lookup. */
        code(0x8000u, &opcode, 1u);
        for (value = 0u; value < 256u; ++value) {
            for (addend = 0u; addend < 256u; ++addend) {
                for (carry = 0u; carry < 2u; ++carry) {
                    uint16_t result = (uint16_t)(value + addend + carry);
                    cpu.a = (uint8_t)value; cpu.h = (uint8_t)addend;
                    cpu.f = (uint8_t)(0xd2u | carry); step();
                    check((uint8_t)(cpu.a == (uint8_t)result && cpu.h == addend &&
                                   (cpu.f & 0xd3u) == byte_add_flags(value, addend, carry)),
                          "ADC A,H includes incoming carry", value, addend);
                }
            }
        }
    }
    for (operation = 0u; operation < sizeof increments; ++operation) {
        code(0x8000u, &increments[operation], 1u);
        for (value = 0u; value < 256u; ++value) {
            for (flags = 0u; flags < 256u; ++flags) {
                uint8_t expected = (uint8_t)(value + (operation == 4u ? 255u : 1u));
                cpu.h = 0x90u; cpu.l = (uint8_t)value;
                cpu.c = cpu.e = cpu.a = (uint8_t)value;
                cpu.memory[0x9000u + value] = (uint8_t)value;
                cpu.f = (uint8_t)flags;
                step();
                check((uint8_t)((operation == 0u ? cpu.c : operation == 1u ? cpu.e :
                                operation == 2u ? cpu.l : operation == 3u ? cpu.a :
                                cpu.memory[0x9000u + value]) == expected &&
                               (cpu.f & 0xd3u) == increment_flags(value, (uint8_t)(flags & 1u), (uint8_t)(operation == 4u))),
                      "scheduler INC/DEC value and C/Z/S/H/N", operation, value);
                check((uint8_t)(cpu.h == 0x90u), "INC L never carries into H", operation, value);
            }
        }
    }
    {
        uint8_t opcode = 0x07u;
        code(0x8000u, &opcode, 1u);
        for (value = 0u; value < 256u; ++value) {
            for (flags = 0u; flags < 256u; ++flags) {
                cpu.a = (uint8_t)value; cpu.f = (uint8_t)flags; step();
                check((uint8_t)(cpu.a == (uint8_t)(value * 2u + value / 128u) &&
                               (cpu.f & 0xd3u) == (uint8_t)((flags & 0xc0u) | (value / 128u))),
                      "RLCA rotates and preserves S/Z", value, flags);
            }
        }
    }
    for (operation = 0u; operation < 3u; ++operation) {
        /* JR unconditional, JR NC, and DJNZ all use signed post-fetch offsets;
         * none changes any flag. DJNZ starting from B=0 runs with B=255. */
        for (offset = 0u; offset < 256u; ++offset) {
            uint8_t bytes[2] = { operation == 0u ? 0x18u : operation == 1u ? 0x30u : 0x10u,
                                 (uint8_t)offset };
            int32_t delta = offset < 128u ? (int32_t)offset : -(int32_t)(256u - offset);
            code(0x8000u, bytes, 2u);
            for (value = 0u; value < 256u; ++value) {
                uint8_t before = (uint8_t)value;
                uint8_t taken = (uint8_t)(operation == 0u ||
                    (operation == 1u ? (before & 1u) == 0u : before != 1u));
                cpu.b = before; cpu.f = before; step();
                check((uint8_t)(cpu.pc == (uint16_t)(0x8002 + (taken != 0u ? delta : 0)) &&
                               cpu.f == before && cpu.b == (operation == 2u ? (uint8_t)(before - 1u) : before)),
                      "scheduler relative branch", operation, value);
            }
        }
    }
    {
        static const uint8_t negative[] = { 0xfau, 0x34u, 0x12u };
        code(0x8000u, negative, sizeof negative);
        for (flags = 0u; flags < 256u; ++flags) {
            cpu.f = (uint8_t)flags; step();
            check((uint8_t)(cpu.pc == ((flags & 128u) != 0u ? 0x1234u : 0x8003u) && cpu.f == flags),
                  "JP M reads sign, not carry or zero", flags, 0u);
        }
    }
    for (operation = 0u; operation < 5u; ++operation) {
        uint8_t vector = (uint8_t)((operation + 1u) * 8u);
        uint8_t opcode = (uint8_t)(0xc7u | vector);
        code(0x8000u, &opcode, 1u);
        cpu.sp = 1u; cpu.f = 0xa5u; step();
        check((uint8_t)(cpu.pc == vector && cpu.sp == 0xffffu &&
                       cpu.memory[0xffffu] == 1u && cpu.memory[0u] == 0x80u && cpu.f == 0xa5u),
              "RST pushes continuation and preserves flags", vector, 0u);
    }
    /* RST30 is the timed-insertion entry; the loop above ends at RST28. */
    {
        uint8_t opcode = 0xf7u;
        code(0x8000u, &opcode, 1u);
        cpu.sp = 0x6000u; cpu.f = 0xc1u; step();
        check((uint8_t)(cpu.pc == 0x30u && cpu.sp == 0x5ffeu &&
                       cpu.memory[0x5ffeu] == 1u && cpu.memory[0x5fffu] == 0x80u && cpu.f == 0xc1u),
              "RST30", 0u, 0u);
    }
}

/* Movement-mask rotation needs the sign/zero/carry result of ADC HL,HL;
 * unlike ADD HL,HL, its S/Z flags describe the complete 16-bit result. */
static void movement_instructions(void)
{
    static const uint8_t adc[] = { 0xedu, 0x6au };
    static const uint8_t returns[] = { 0xc0u, 0xc8u, 0xd0u, 0xd8u };
    static const uint16_t stacks[] = { 0u, 1u, 0x6000u, 0xfffeu, 0xffffu };
    static const uint16_t origins[] = { 0x8000u, 0x00feu, 0xfffeu };
    uint32_t value;
    uint16_t flags, offset;
    uint8_t operation, index;
    code(0x8000u, adc, sizeof adc);
    for (value = 0u; value < 65536u; ++value) {
        for (index = 0u; index < 8u; ++index) {
            uint32_t expected = value * 2u + (index & 1u);
            cpu.h = (uint8_t)(value >> 8); cpu.l = (uint8_t)value;
            cpu.f = (uint8_t)((index & 1u) | ((index & 2u) != 0u ? 64u : 0u) |
                              ((index & 4u) != 0u ? 128u : 0u) | 0x12u);
            step();
            check((uint8_t)(hl() == (uint16_t)expected &&
                           (cpu.f & 0xd3u) == (uint8_t)(csz(expected, 65535u,
                               (uint8_t)(expected > 65535u)) |
                               ((value % 4096u) * 2u + (index & 1u) >= 4096u ? 0x10u : 0u))),
                  "ADC HL,HL full-word flags and carry", value, index);
        }
    }
    for (operation = 0u; operation < 2u; ++operation) {
        uint8_t opcode = operation == 0u ? 0x37u : 0xafu;
        code(0x8000u, &opcode, 1u);
        for (value = 0u; value < 256u; ++value) {
            for (flags = 0u; flags < 256u; ++flags) {
                cpu.a = (uint8_t)value; cpu.f = (uint8_t)flags; step();
                check((uint8_t)(cpu.a == (operation == 0u ? value : 0u) &&
                    (cpu.f & 0xd3u) == (operation == 0u ? ((flags & 0xc0u) | 1u) : 64u)),
                      "SCF preserves S/Z; XOR A clears carry", value, flags);
            }
        }
    }
    for (operation = 0u; operation < sizeof returns; ++operation) {
        code(0x8000u, &returns[operation], 1u);
        for (index = 0u; index < sizeof stacks / sizeof stacks[0]; ++index) {
            for (flags = 0u; flags < 256u; ++flags) {
                uint8_t bit = operation < 2u ? 64u : 1u;
                uint8_t taken = (uint8_t)(((flags & bit) != 0u) == ((operation & 1u) != 0u));
                uint16_t sp = stacks[index];
                cpu.memory[sp] = 0x34u;
                cpu.memory[(uint16_t)(sp + 1u)] = 0x12u;
                cpu.sp = sp; cpu.f = (uint8_t)flags; step();
                check((uint8_t)(cpu.pc == (taken != 0u ? 0x1234u : 0x8001u) &&
                    cpu.sp == (uint16_t)(sp + (taken != 0u ? 2u : 0u)) && cpu.f == flags),
                      "conditional RET stack and flags", operation, flags);
            }
        }
    }
    for (index = 0u; index < sizeof origins / sizeof origins[0]; ++index) {
        for (offset = 0u; offset < 256u; ++offset) {
            uint8_t bytes[2] = { 0x38u, (uint8_t)offset };
            int32_t delta = offset < 128u ? (int32_t)offset : -(int32_t)(256u - offset);
            code(origins[index], bytes, sizeof bytes);
            for (flags = 0u; flags < 256u; ++flags) {
                uint16_t expected = (uint16_t)((int32_t)origins[index] + 2 +
                    ((flags & 1u) != 0u ? delta : 0));
                cpu.pc = origins[index]; cpu.f = (uint8_t)flags; z80_step(&cpu);
                check((uint8_t)(cpu.pc == expected && cpu.f == flags),
                      "JR C displacement, page and address wrap", offset, flags);
            }
        }
    }
    for (value = 0u; value < 65536u; ++value) {
        uint8_t opcode = 0x02u;
        uint8_t data = (uint8_t)(value ^ (value >> 8) ^ 0xa5u);
        cpu.memory[value] = (uint8_t)~data;
        code(0x8000u, &opcode, 1u);
        cpu.b = (uint8_t)(value >> 8); cpu.c = (uint8_t)value;
        cpu.a = data; cpu.f = (uint8_t)value; step();
        check((uint8_t)(cpu.memory[value] == data && cpu.a == data &&
                       cpu.b == (uint8_t)(value >> 8) && cpu.c == (uint8_t)value &&
                       cpu.f == (uint8_t)value && cpu.pc == 0x8001u),
              "LD (BC),A full address and preserved registers", value, data);
    }
}

/* Player input and collision instructions use deliberately asymmetric byte
 * arithmetic. Test the ISA independently, including indexed address wrap and
 * flag preservation; no movement/collision formulas are copied here. */
static void player_instructions(void)
{
    static const uint16_t bases[] = { 0u, 1u, 127u, 255u, 256u, 32767u, 65408u, 65535u };
    uint16_t value, operand, flags, displacement;
    uint8_t operation, bank, index;
    {
        uint8_t opcode = 0x0fu;
        code(0x8000u, &opcode, 1u);
        for (value = 0u; value < 256u; ++value) {
            for (flags = 0u; flags < 256u; ++flags) {
                cpu.a = (uint8_t)value; cpu.f = (uint8_t)flags; step();
                check((uint8_t)(cpu.a == value / 2u + (value % 2u) * 128u &&
                    (cpu.f & 0xd3u) == ((flags & 0xc0u) | (value % 2u)) && cpu.pc == 0x8001u),
                    "RRCA rotates bit0 into bit7/C, preserves S/Z", value, flags);
            }
        }
    }
    {
        uint8_t opcode = 0xa1u;
        code(0x8000u, &opcode, 1u);
        for (value = 0u; value < 256u; ++value) {
            for (operand = 0u; operand < 256u; ++operand) {
                for (flags = 0u; flags < 8u; ++flags) {
                    uint8_t result = (uint8_t)(value & operand);
                    cpu.a = (uint8_t)value; cpu.c = (uint8_t)operand;
                    cpu.f = (uint8_t)((flags & 1u) | ((flags & 2u) != 0u ? 64u : 0u) |
                                     ((flags & 4u) != 0u ? 128u : 0u));
                    step();
                    check((uint8_t)(cpu.a == result && cpu.c == operand &&
                        (cpu.f & 0xd3u) == (uint8_t)(csz(result, 255u, 0u) | 0x10u)),
                        "AND C clears C/N and sets H and result S/Z", value, operand);
                }
            }
        }
    }
    for (operation = 0u; operation < 4u; ++operation) {
        uint8_t bytes[2] = { 0xcbu, (uint8_t)(0x47u + operation * 8u) };
        code(0x8000u, bytes, sizeof bytes);
        for (value = 0u; value < 256u; ++value) {
            for (flags = 0u; flags < 256u; ++flags) {
                uint8_t tested = (uint8_t)((value / (1u << operation)) % 2u);
                cpu.a = (uint8_t)value; cpu.f = (uint8_t)flags; step();
                /* The manual leaves S unspecified for BIT; the original
                 * routines observe only Z (and the preserved carry). */
                check((uint8_t)(cpu.a == value && (cpu.f & 0x53u) ==
                    ((flags & 1u) | (tested == 0u ? 64u : 0u) | 0x10u)),
                    "BIT 0..3,A preserves value/C and sets Z/H/N", operation, value);
            }
        }
    }
    {
        static const uint8_t bytes[] = { 0xcbu, 0xdeu };
        code(0x8000u, bytes, sizeof bytes);
        for (value = 0u; value < 256u; ++value) {
            for (flags = 0u; flags < 256u; ++flags) {
                cpu.h = 0x90u; cpu.l = 0u; cpu.memory[0x9000u] = (uint8_t)value;
                cpu.a = 0x5au; cpu.f = (uint8_t)flags; step();
                check((uint8_t)(cpu.memory[0x9000u] == (uint8_t)(value | 8u) &&
                    hl() == 0x9000u && cpu.a == 0x5au && cpu.f == flags),
                    "SET 3,(HL) changes only selected bit, preserves flags", value, flags);
            }
        }
    }
    for (operation = 0u; operation < 2u; ++operation) {
        uint8_t opcode = operation == 0u ? 0x24u : 0x25u;
        code(0x8000u, &opcode, 1u);
        for (value = 0u; value < 256u; ++value) {
            for (flags = 0u; flags < 256u; ++flags) {
                uint8_t result = (uint8_t)(value + (operation == 0u ? 1u : 255u));
                cpu.h = (uint8_t)value; cpu.l = 0xa5u; cpu.f = (uint8_t)flags; step();
                check((uint8_t)(cpu.h == result && cpu.l == 0xa5u &&
                    (cpu.f & 0xd3u) == increment_flags(value, (uint8_t)(flags & 1u), operation)),
                    "INC/DEC H preserves L and carry", operation, value);
            }
        }
    }
    for (bank = 0u; bank < 2u; ++bank) {
        uint8_t bytes[3] = { bank == 0u ? 0xddu : 0xfdu, 0x96u, 0u };
        code(0x8000u, bytes, sizeof bytes);
        for (value = 0u; value < 256u; ++value) {
            for (operand = 0u; operand < 256u; ++operand) {
                for (flags = 0u; flags < 8u; ++flags) {
                    cpu.ix = cpu.iy = 0x9000u; cpu.memory[0x9000u] = (uint8_t)operand;
                    cpu.a = (uint8_t)value;
                    cpu.f = (uint8_t)((flags & 1u) | ((flags & 2u) != 0u ? 64u : 0u) |
                                     ((flags & 4u) != 0u ? 128u : 0u));
                    step();
                    check((uint8_t)(cpu.a == (uint8_t)(value + 256u - operand) &&
                        (cpu.f & 0xd3u) == byte_sub_flags(value, operand) &&
                        cpu.memory[0x9000u] == operand && cpu.ix == 0x9000u && cpu.iy == 0x9000u),
                        "indexed SUB ignores incoming carry", value, operand);
                }
            }
        }
        for (index = 0u; index < sizeof bases / sizeof bases[0]; ++index) {
            for (displacement = 0u; displacement < 256u; ++displacement) {
                int32_t delta = displacement < 128u ? (int32_t)displacement : -(int32_t)(256u - displacement);
                uint16_t address = (uint16_t)((int32_t)bases[index] + delta);
                if (address >= 0x8000u && address <= 0x8003u) continue;
                for (value = 0u; value < 256u; ++value) {
                    uint8_t stream[4] = { bank == 0u ? 0xddu : 0xfdu, 0x36u,
                                          (uint8_t)displacement, (uint8_t)value };
                    code(0x8000u, stream, sizeof stream);
                    cpu.ix = cpu.iy = bases[index]; cpu.a = 0x53u; cpu.f = (uint8_t)value;
                    cpu.memory[address] = (uint8_t)~value; step();
                    check((uint8_t)(cpu.memory[address] == value && cpu.a == 0x53u &&
                        cpu.ix == bases[index] && cpu.iy == bases[index] &&
                        cpu.f == value && cpu.pc == 0x8004u),
                        "indexed immediate store signed displacement and flags", displacement, value);
                    stream[1] = 0x96u; code(0x8000u, stream, 3u);
                    step();
                    check((uint8_t)(cpu.a == (uint8_t)(83u + 256u - value) &&
                        (cpu.f & 0xd3u) == byte_sub_flags(83u, value) &&
                        cpu.ix == bases[index] && cpu.iy == bases[index] && cpu.pc == 0x8003u),
                        "indexed SUB signed displacement and address wrap", displacement, value);
                }
            }
        }
        /* Store into the immediate byte itself: it must be fetched before the
         * write, even when the destination overlaps the instruction stream. */
        {
            uint8_t stream[4] = { bank == 0u ? 0xddu : 0xfdu, 0x36u, 0xffu, 0xa5u };
            code(0x8000u, stream, sizeof stream);
            cpu.ix = cpu.iy = 0x8004u; cpu.f = 0xc1u; step();
            check((uint8_t)(cpu.memory[0x8003u] == 0xa5u && cpu.pc == 0x8004u && cpu.f == 0xc1u),
                  "indexed store fetches immediate before writing", bank, 0u);
        }
    }
}

static void interaction_instructions(void)
{
    static const uint8_t opcodes[8]={0xc6u,0xceu,0xd6u,0xdeu,0xeeu,0x86u,0x8eu,0xbeu};
    static const uint8_t bits[8]={1u,2u,4u,8u,32u,1u,2u,128u};
    static const uint16_t bases[7]={0u,1u,0x7fu,0x80u,0xff7fu,0xffffu,0x9000u};
    uint32_t value,flags,which,bank,base,displacement;
    for(which=0u;which<8u;++which) for(value=0u;value<256u;++value)
        for(flags=0u;flags<256u;++flags) {
            uint8_t stream[2]={0xcbu,opcodes[which]};
            uint8_t expected=which<5u?(uint8_t)(value|bits[which]):(uint8_t)(value&(uint8_t)~bits[which]);
            code(0x8000u,stream,2u);z80_set_hl(&cpu,0x9000u);
            cpu.a=0xa5u;cpu.f=(uint8_t)flags;cpu.memory[0x9000u]=(uint8_t)value;step();
            check((uint8_t)(cpu.memory[0x9000u]==expected&&cpu.a==0xa5u&&cpu.f==flags&&
                  hl()==0x9000u&&cpu.pc==0x8002u),"interaction SET/RES preserves all flags",which,value);
        }
    for(bank=0u;bank<2u;++bank) {
        for(value=0u;value<256u;++value) for(flags=0u;flags<256u;++flags) {
            uint8_t stream[3]={bank==0u?0xddu:0xfdu,0x34u,0u};
            code(0x8000u,stream,3u);cpu.ix=cpu.iy=0x9000u;
            cpu.a=0x5au;cpu.f=(uint8_t)flags;cpu.memory[0x9000u]=(uint8_t)value;step();
            check((uint8_t)(cpu.memory[0x9000u]==(uint8_t)(value+1u)&&cpu.a==0x5au&&
                cpu.ix==0x9000u&&cpu.iy==0x9000u&&cpu.pc==0x8003u&&
                cpu.f==increment_flags((uint16_t)value,(uint8_t)(flags&1u),0u)),
                "indexed INC preserves carry and sets S/Z/H/N",value,flags);
        }
        for(base=0u;base<7u;++base) for(displacement=0u;displacement<256u;++displacement)
            for(value=0u;value<256u;++value) {
                int32_t delta=displacement<128u?(int32_t)displacement:-(int32_t)(256u-displacement);
                uint16_t address=(uint16_t)((int32_t)bases[base]+delta);
                uint8_t stream[3]={bank==0u?0xddu:0xfdu,0x34u,(uint8_t)displacement};
                if(address>=0x8000u&&address<=0x8002u) continue;
                code(0x8000u,stream,3u);cpu.ix=cpu.iy=bases[base];
                cpu.a=0x69u;cpu.f=1u;cpu.memory[address]=(uint8_t)value;step();
                check((uint8_t)(cpu.memory[address]==(uint8_t)(value+1u)&&cpu.a==0x69u&&
                    cpu.ix==bases[base]&&cpu.iy==bases[base]&&cpu.pc==0x8003u&&
                    cpu.f==increment_flags((uint16_t)value,1u,0u)),"indexed INC displacement/wrap",base,displacement);
            }
        {
            uint8_t stream[3]={bank==0u?0xddu:0xfdu,0x34u,0xffu};
            code(0x8000u,stream,3u);cpu.ix=cpu.iy=0x8003u;cpu.f=1u;step();
            check((uint8_t)(cpu.memory[0x8002u]==0u&&cpu.pc==0x8003u&&cpu.f==0x51u),
                  "indexed INC fetches displacement before writing it",bank,0u);
        }
    }
}

/* DAA expected values come from the nine correction rows and separate C/H
 * tables in Sean Young, The Undocumented Z80 Documented v0.6, section 4.7,
 * credited there to Stefano Donati/Ramsoft:
 * https://sam.speccy.cz/asm/undoc_z80_documented.pdf (printed page 16).
 * This deliberately does not use the oracle's two correction predicates or
 * its old-A XOR new-A half-carry expression. Zilog UM0080 supplies the
 * documented flag contract; its valid-BCD table alone is not exhaustive.
 */
static uint8_t decimal_table(uint8_t before, uint8_t flags, uint8_t *after)
{
    static const uint8_t rows[][7] = {
        /* C, high minimum/maximum, H (2 means either), low min/max, correction */
        {0u,  0u,  9u, 0u,  0u,  9u, 0x00u},
        {0u,  0u,  9u, 1u,  0u,  9u, 0x06u},
        {0u,  0u,  8u, 2u, 10u, 15u, 0x06u},
        {0u, 10u, 15u, 0u,  0u,  9u, 0x60u},
        {1u,  0u, 15u, 0u,  0u,  9u, 0x60u},
        {1u,  0u, 15u, 1u,  0u,  9u, 0x66u},
        {1u,  0u, 15u, 2u, 10u, 15u, 0x66u},
        {0u,  9u, 15u, 2u, 10u, 15u, 0x66u},
        {0u, 10u, 15u, 1u,  0u,  9u, 0x66u}
    };
    uint8_t high = (uint8_t)(before / 16u), low = (uint8_t)(before % 16u);
    uint8_t carry = (uint8_t)(flags & 1u), half = (uint8_t)((flags / 16u) & 1u);
    uint8_t negative = (uint8_t)((flags / 2u) & 1u);
    uint8_t correction = 0u, matches = 0u, index, result_c, result_h;
    for (index = 0u; index < sizeof rows / sizeof rows[0]; ++index) {
        const uint8_t *row = rows[index];
        if (carry == row[0] && high >= row[1] && high <= row[2] &&
            (row[3] == 2u || half == row[3]) && low >= row[4] && low <= row[5]) {
            correction = row[6]; ++matches;
        }
    }
    check((uint8_t)(matches == 1u), "DAA reference table covers each input once", before, flags);
    *after = (uint8_t)(negative != 0u ? before + 256u - correction : before + correction);
    if (carry != 0u) result_c = 1u;
    else if (low <= 9u) result_c = (uint8_t)(high >= 10u);
    else result_c = (uint8_t)(high >= 9u);
    if (negative == 0u) result_h = (uint8_t)(low >= 10u);
    else if (half == 0u) result_h = 0u;
    else result_h = (uint8_t)(low <= 5u);
    return (uint8_t)(csz(*after, 255u, result_c) | (negative * 2u) | (result_h * 16u));
}

static void scoring_decimal_instructions(void)
{
    uint16_t left, right, flags;
    uint8_t operation, carry;
    uint8_t opcode = 0x27u;
    code(0x8000u, &opcode, 1u);
    /* All 2,048 A/C/H/N cases, each with all 32 combinations of other bits. */
    for (left = 0u; left < 256u; ++left) {
        for (flags = 0u; flags < 256u; ++flags) {
            uint8_t expected_a;
            uint8_t expected_f = decimal_table((uint8_t)left, (uint8_t)flags, &expected_a);
            cpu.a = (uint8_t)left; cpu.f = (uint8_t)flags; step();
            check((uint8_t)(cpu.a == expected_a && (cpu.f & 0xd3u) == expected_f && cpu.pc == 0x8001u),
                  "DAA exhaustive A/C/H/N, independent of other flags", left, flags);
        }
    }
    for (operation = 0u; operation < 2u; ++operation) {
        uint8_t stream[2] = { operation == 0u ? 0x86u : 0x8eu, 0x27u };
        code(0x8000u, stream, sizeof stream);
        for (left = 0u; left < 256u; ++left) {
            for (right = 0u; right < 256u; ++right) {
                for (carry = 0u; carry < 2u; ++carry) {
                    uint8_t included_carry = operation == 0u ? 0u : carry;
                    uint8_t raw = (uint8_t)(left + right + included_carry);
                    uint8_t binary_f = byte_add_flags(left, right, included_carry);
                    uint8_t expected_a;
                    uint8_t expected_f = decimal_table(raw, binary_f, &expected_a);
                    z80_set_hl(&cpu, 0x9000u); cpu.memory[0x9000u] = (uint8_t)right;
                    cpu.a = (uint8_t)left; cpu.f = (uint8_t)(0xfeu | carry); step();
                    check((uint8_t)(cpu.a == raw && (cpu.f & 0xd3u) == binary_f),
                          "ADD/ADC A,(HL) binary flags feeding DAA", left, right);
                    z80_step(&cpu);
                    check((uint8_t)(cpu.a == expected_a && (cpu.f & 0xd3u) == expected_f &&
                          hl() == 0x9000u && cpu.memory[0x9000u] == right && cpu.pc == 0x8002u),
                          "ADD/ADC then DAA, all raw operand bytes", left, right);
                }
            }
        }
    }
    /* A separate decimal-number expectation checks ordinary BCD arithmetic
     * without using either the DAA table or the oracle adjustment formula. */
    for (operation = 0u; operation < 2u; ++operation) {
        uint8_t stream[2] = { operation == 0u ? 0x8eu : 0x96u, 0x27u };
        code(0x8000u, stream, sizeof stream);
        for (left = 0u; left < 100u; ++left) {
            for (right = 0u; right < 100u; ++right) {
                for (carry = 0u; carry < 2u; ++carry) {
                    uint16_t number = operation == 0u ? (uint16_t)(left + right + carry) :
                                                       (uint16_t)(left + 100u - right);
                    uint8_t expected_c = (uint8_t)(operation == 0u ? number >= 100u : left < right);
                    uint8_t expected_a = (uint8_t)(((number % 100u) / 10u) * 16u + number % 10u);
                    z80_set_hl(&cpu, 0x9000u);
                    cpu.memory[0x9000u] = (uint8_t)((right / 10u) * 16u + right % 10u);
                    cpu.a = (uint8_t)((left / 10u) * 16u + left % 10u); cpu.f = (uint8_t)(0xfeu | carry);
                    step(); z80_step(&cpu);
                    check((uint8_t)(cpu.a == expected_a && (cpu.f & 1u) == expected_c &&
                          (cpu.f & 2u) == (operation == 0u ? 0u : 2u)),
                          "valid packed BCD agrees with decimal arithmetic", left, right);
                }
            }
        }
    }
}

/* Newly observed H/N must also be correct on older supported paths. The
 * existing arithmetic/rotate/shift/BIT tests above now check those bits;
 * these cover the remaining immediate logical operations and AND A. */
static void logical_half_subtract_flags(void)
{
    uint16_t value, operand;
    uint8_t operation, incoming;
    for (operation = 0u; operation < 3u; ++operation) {
        uint8_t stream[2] = { operation == 0u ? 0xe6u : operation == 1u ? 0xeeu : 0xa7u, 0u };
        code(0x8000u, stream, operation == 2u ? 1u : 2u);
        for (value = 0u; value < 256u; ++value) {
            for (operand = 0u; operand < (operation == 2u ? 1u : 256u); ++operand) {
                uint8_t result = operation == 0u ? (uint8_t)(value & operand) :
                                 operation == 1u ? (uint8_t)(value ^ operand) : (uint8_t)value;
                uint8_t expected = (uint8_t)(csz(result, 255u, 0u) | (operation == 1u ? 0u : 0x10u));
                cpu.memory[0x8001u] = (uint8_t)operand;
                for (incoming = 0u; incoming < 4u; ++incoming) {
                    cpu.a = (uint8_t)value;
                    cpu.f = (uint8_t)(0xc1u | ((incoming & 1u) != 0u ? 0x10u : 0u) |
                                     ((incoming & 2u) != 0u ? 0x02u : 0u));
                    step();
                    check((uint8_t)(cpu.a == result && (cpu.f & 0xd3u) == expected),
                          "AND/XOR C/Z/S/H/N independent of incoming H/N", operation, value);
                }
            }
        }
    }
}

static void scoring_control_instructions(void)
{
    static const uint16_t stacks[] = { 0u, 1u, 0x6000u, 0xfffeu, 0xffffu };
    uint32_t value;
    uint16_t flags;
    uint8_t operation, index;
    for (operation = 0u; operation < 2u; ++operation) {
        uint8_t opcode = operation == 0u ? 0x1bu : 0x2bu;
        code(0x8000u, &opcode, 1u);
        for (value = 0u; value < 65536u; ++value) {
            z80_set_de(&cpu, (uint16_t)value); z80_set_hl(&cpu, (uint16_t)value);
            cpu.f = (uint8_t)value; step();
            check((uint8_t)((operation == 0u ? z80_de(&cpu) : hl()) == (uint16_t)(value - 1u) &&
                  (operation == 0u ? hl() : z80_de(&cpu)) == value && cpu.f == (uint8_t)value),
                  "DEC DE/HL wraps and preserves all flags", operation, value);
        }
    }
    for (index = 0u; index < sizeof stacks / sizeof stacks[0]; ++index) {
        static const uint8_t push_de = 0xd5u, pop_de = 0xd1u;
        code(0x8000u, &push_de, 1u); code(0x8010u, &pop_de, 1u);
        for (value = 0u; value < 65536u; ++value) {
            uint16_t low_address = (uint16_t)(stacks[index] - 2u);
            z80_set_de(&cpu, (uint16_t)value); cpu.sp = stacks[index]; cpu.f = (uint8_t)value; step();
            check((uint8_t)(cpu.sp == low_address && cpu.memory[low_address] == (uint8_t)value &&
                  cpu.memory[(uint16_t)(low_address + 1u)] == (uint8_t)(value >> 8) && cpu.f == (uint8_t)value),
                  "PUSH DE byte order, wrap, flags", value, stacks[index]);
            z80_set_de(&cpu, 0u); cpu.pc = 0x8010u; z80_step(&cpu);
            check((uint8_t)(z80_de(&cpu) == value && cpu.sp == stacks[index] && cpu.f == (uint8_t)value),
                  "POP DE byte order, wrap, flags", value, stacks[index]);
        }
    }
    for (index = 0u; index < sizeof stacks / sizeof stacks[0]; ++index) {
        for (flags = 0u; flags < 256u; ++flags) {
            static const uint8_t call[] = { 0xdcu, 0x34u, 0x12u };
            static const uint8_t ret = 0xf8u;
            uint8_t carry = (uint8_t)(flags & 1u), negative = (uint8_t)((flags & 128u) != 0u);
            uint16_t sp = stacks[index], low_address = (uint16_t)(sp - 2u);
            code(0x8000u, call, sizeof call);
            cpu.memory[low_address] = 0x5au; cpu.memory[(uint16_t)(low_address + 1u)] = 0xa5u;
            cpu.sp = sp; cpu.f = (uint8_t)flags; step();
            check((uint8_t)(cpu.pc == (carry != 0u ? 0x1234u : 0x8003u) &&
                  cpu.sp == (carry != 0u ? low_address : sp) && cpu.f == flags &&
                  cpu.memory[low_address] == (carry != 0u ? 3u : 0x5au) &&
                  cpu.memory[(uint16_t)(low_address + 1u)] == (carry != 0u ? 0x80u : 0xa5u)),
                  "CALL C consumes C only and conditionally pushes continuation", flags, sp);
            code(0x8000u, &ret, 1u);
            cpu.memory[sp] = 0x78u; cpu.memory[(uint16_t)(sp + 1u)] = 0x56u;
            cpu.sp = sp; cpu.f = (uint8_t)flags; step();
            check((uint8_t)(cpu.pc == (negative != 0u ? 0x5678u : 0x8001u) &&
                  cpu.sp == (uint16_t)(sp + (negative != 0u ? 2u : 0u)) && cpu.f == flags),
                  "RET M consumes S only and conditionally pops", flags, sp);
        }
    }
    {
        static const uint8_t bit[] = { 0xcbu, 0x46u };
        code(0x8000u, bit, sizeof bit);
        for (value = 0u; value < 256u; ++value) {
            for (flags = 0u; flags < 256u; ++flags) {
                z80_set_hl(&cpu, 0x9000u); cpu.memory[0x9000u] = (uint8_t)value;
                cpu.a = 0xa5u; cpu.f = (uint8_t)flags; step();
                check((uint8_t)(cpu.memory[0x9000u] == value && hl() == 0x9000u && cpu.a == 0xa5u &&
                      (cpu.f & 0x53u) == (uint8_t)((flags & 1u) | 0x10u | (value % 2u == 0u ? 64u : 0u))),
                      "BIT 0,(HL) preserves value/C and sets Z/H/N", value, flags);
            }
        }
    }
}

static void block_transfer_instructions(void)
{
    static const uint8_t ldir[] = { 0xedu, 0xb0u };
    static const uint16_t counts[] = { 1u, 2u, 3u, 255u, 256u };
    static const uint16_t sources[] = { 0x9000u, 0xffffu, 0x9100u, 0x9100u, 0x9000u };
    static const uint16_t destinations[] = { 0xa000u, 0xb000u, 0x90ffu, 0x9101u, 0xffffu };
    static uint8_t expected_memory[65536];
    uint32_t offset, iterations;
    uint16_t flags;
    uint8_t which, count_index;
    for (which = 0u; which < sizeof sources / sizeof sources[0]; ++which) {
        for (count_index = 0u; count_index < sizeof counts / sizeof counts[0]; ++count_index) {
            uint16_t count = counts[count_index], source = sources[which], destination = destinations[which];
            for (flags = 0u; flags < 256u; ++flags) {
                for (offset = 0u; offset < count; ++offset) {
                    cpu.memory[(uint16_t)(source + offset)] = (uint8_t)(offset * 37u + 19u);
                    cpu.memory[(uint16_t)(destination + offset)] = 0xa5u;
                }
                code(0x8000u, ldir, sizeof ldir);
                memcpy(expected_memory, cpu.memory, sizeof expected_memory);
                /* Sequential byte assignment is essential for overlapping copies. */
                for (offset = 0u; offset < count; ++offset) {
                    expected_memory[(uint16_t)(destination + offset)] = expected_memory[(uint16_t)(source + offset)];
                }
                z80_set_hl(&cpu, source); z80_set_de(&cpu, destination); z80_set_bc(&cpu, count);
                cpu.a = 0x5au; cpu.f = (uint8_t)flags; cpu.pc = 0x8000u;
                for (iterations = 0u; iterations < count; ++iterations) {
                    z80_step(&cpu);
                    check((uint8_t)(cpu.pc == (iterations + 1u == count ? 0x8002u : 0x8000u) &&
                          z80_bc(&cpu) == count - iterations - 1u && (cpu.f & 0xd3u) == (flags & 0xc1u)),
                          "LDIR repeats actual ED B0 fetch and clears H/N", count, iterations);
                }
                check((uint8_t)(hl() == (uint16_t)(source + count) && z80_de(&cpu) == (uint16_t)(destination + count) &&
                      cpu.a == 0x5au && memcmp(cpu.memory, expected_memory, sizeof expected_memory) == 0),
                      "LDIR sequential bytes, overlap, address wrap, flags", which, count);
            }
        }
    }
    /* BC=0 transfers 65,536 bytes. Self-copy preserves the instruction bytes
     * even when HL/DE traverse the code address and wrap through zero. */
    code(0x8000u, ldir, sizeof ldir);
    memcpy(expected_memory, cpu.memory, sizeof expected_memory);
    z80_set_hl(&cpu, 0xffffu); z80_set_de(&cpu, 0xffffu); z80_set_bc(&cpu, 0u);
    cpu.f = 0xffu; cpu.pc = 0x8000u;
    for (iterations = 0u; iterations < 65536u; ++iterations) z80_step(&cpu);
    check((uint8_t)(cpu.pc == 0x8002u && hl() == 0xffffu && z80_de(&cpu) == 0xffffu &&
          z80_bc(&cpu) == 0u && (cpu.f & 0xd3u) == 0xc1u &&
          memcmp(cpu.memory, expected_memory, sizeof expected_memory) == 0),
          "LDIR initial BC=0 completes a full address-space self-copy", iterations, 0u);
}

static void lifecycle_instructions(void)
{
    static const uint8_t initial_flags[] = { 0u, 1u, 0x12u, 0x40u, 0x80u, 0xd3u, 0xffu };
    static const uint16_t stack_positions[] = { 0u, 1u, 2u, 0x6000u, 0xffffu };
    static const uint16_t bases[] = { 0u, 1u, 0xffffu, 0x9000u };
    static const uint8_t offsets[] = { 0u, 1u, 0x7fu, 0x80u, 0xffu };
    uint32_t value;
    uint16_t flags;
    uint8_t i, bank, base, offset;
    for (bank = 0u; bank < 3u; ++bank) {
        uint8_t stream[3] = { 0xb5u, 0u, 0u };
        if (bank != 0u) { stream[0] = bank == 1u ? 0xddu : 0xfdu; stream[1] = 0xb6u; stream[2] = 0xffu; }
        code(0x8000u, stream, bank == 0u ? 1u : 3u);
        for (value = 0u; value < 65536u; ++value) {
            uint8_t left = (uint8_t)value, right = (uint8_t)(value >> 8);
            uint8_t result = (uint8_t)(left | right);
            for (i = 0u; i < sizeof initial_flags; ++i) {
                cpu.a = left; cpu.l = right; cpu.ix = cpu.iy = 0x9001u;
                cpu.memory[0x9000u] = right; cpu.f = initial_flags[i]; step();
                check((uint8_t)(cpu.a == result && cpu.f == (uint8_t)((result & 128u) |
                      (result == 0u ? 64u : 0u)) && cpu.l == right && cpu.memory[0x9000u] == right &&
                      cpu.pc == (bank == 0u ? 0x8001u : 0x8003u)),
                      "OR L/indexed OR preserve operands and clear H/N/C", value, bank);
            }
        }
    }
    for (bank = 0u; bank < 2u; ++bank) for (base = 0u; base < sizeof bases / sizeof bases[0]; ++base) {
        for (offset = 0u; offset < sizeof offsets; ++offset) {
            uint8_t stream[3] = { bank == 0u ? 0xddu : 0xfdu, 0xb6u, offsets[offset] };
            uint16_t address = (uint16_t)(bases[base] + (offsets[offset] < 128u ?
                offsets[offset] : offsets[offset] - 256));
            code(0x8000u, stream, sizeof stream); cpu.ix = cpu.iy = bases[base];
            cpu.memory[address] = 0x81u; cpu.a = 0x42u; cpu.f = 0xffu; step();
            check((uint8_t)(cpu.a == 0xc3u && cpu.f == 128u && cpu.memory[address] == 0x81u &&
                  cpu.ix == bases[base] && cpu.iy == bases[base]),
                  "indexed OR signed displacement and address wrap", base, offset);
        }
    }
    {
        static const uint8_t stream[] = { 0xcbu, 0xaeu };
        code(0x8000u, stream, sizeof stream);
        for (value = 0u; value < 256u; ++value) for (flags = 0u; flags < 256u; ++flags) {
            z80_set_hl(&cpu, 0x9000u); cpu.memory[0x9000u] = (uint8_t)value;
            cpu.a = 0x5au; cpu.f = (uint8_t)flags; step();
            check((uint8_t)(cpu.memory[0x9000u] == (uint8_t)(value & 0xdfu) && cpu.f == flags &&
                  cpu.a == 0x5au && hl() == 0x9000u), "RES 5,(HL) preserves all flags", value, flags);
        }
    }
    {
        static const uint8_t stream[] = { 0xccu, 0x34u, 0x12u };
        for (flags = 0u; flags < 256u; ++flags) for (i = 0u; i < sizeof stack_positions / sizeof stack_positions[0]; ++i) {
            uint16_t sp = stack_positions[i], low = (uint16_t)(sp - 2u);
            uint8_t taken = (uint8_t)((flags & 64u) != 0u);
            code(0x8000u, stream, sizeof stream);
            cpu.memory[low] = 0x5au; cpu.memory[(uint16_t)(low + 1u)] = 0xa5u;
            cpu.sp = sp; cpu.f = (uint8_t)flags; step();
            check((uint8_t)(cpu.pc == (taken != 0u ? 0x1234u : 0x8003u) &&
                  cpu.sp == (taken != 0u ? low : sp) && cpu.f == flags &&
                  cpu.memory[low] == (taken != 0u ? 3u : 0x5au) &&
                  cpu.memory[(uint16_t)(low + 1u)] == (taken != 0u ? 0x80u : 0xa5u)),
                  "CALL Z consumes Z only, preserves flags and wraps stack", flags, sp);
        }
    }
}

static int reject_mode(const char *mode)
{
    uint8_t bytes[3] = { 0u, 0u, 0u };
    if (strcmp(mode, "unmapped") == 0) { cpu.pc = 0x8000u; z80_step(&cpu); return 0; }
    if (strcmp(mode, "operand") == 0) {
        bytes[0] = 0x21u; code(0x8000u, bytes, 1u); step(); return 0;
    }
    if (strcmp(mode, "dd_halt") == 0) { bytes[0] = 0xddu; bytes[1] = 0x76u; }
    else if (strcmp(mode, "fd_halt") == 0) { bytes[0] = 0xfdu; bytes[1] = 0x76u; }
    else if (strcmp(mode, "exx") == 0) bytes[0] = 0xd9u;
    else if (strcmp(mode, "adc") == 0) bytes[0] = 0x88u;
    else if (strcmp(mode, "sbc_a") == 0) bytes[0] = 0x98u;
    else return 2;
    code(0x8000u, bytes, 3u); step();
    return 0; /* Returning means the deliberately unsupported case slipped through. */
}


/* Zilog UM008011-0816 pp88,130,178,198,221–222: LD A,(BC), LDI,
 * CCF, INC ss and RL m. Each modeled S/Z/H/N/C bit is checked. The game
 * routines are not included; expectations below are individual ISA rules. */
static void maze_instructions(void)
{
    static const uint8_t inc_bc[]={0x03u},load_bc[]={0x0au},ccf[]={0x3fu};
    static const uint8_t ldi[]={0xedu,0xa0u};
    static const uint16_t sources[]={0x9000u,0xffffu,0x9000u,0x9000u,0x8001u};
    static const uint16_t destinations[]={0xa000u,0xffffu,0x9000u,0x8001u,0x9000u};
    static const uint16_t counts[]={0u,1u,255u,65535u};
    uint32_t value;
    uint16_t flags,displacement;
    uint8_t bank,which,n;
    for(value=0u;value<65536u;++value) {
        for(flags=0u;flags<32u;++flags) {
            uint8_t f=(uint8_t)((flags&3u)|((flags&4u)<<2)|((flags&24u)<<3));
            code(0x8000u,inc_bc,sizeof inc_bc);z80_set_bc(&cpu,(uint16_t)value);
            cpu.a=0x5au;cpu.f=f;step();
            check((uint8_t)(z80_bc(&cpu)==(uint16_t)(value+1u)&&cpu.f==f&&cpu.a==0x5au&&cpu.pc==0x8001u),
                "INC BC wraps word and preserves every modeled flag",value,flags);
        }
        cpu.memory[(uint16_t)value]=(uint8_t)(value^(value>>8));
        code(0x8000u,load_bc,sizeof load_bc);z80_set_bc(&cpu,(uint16_t)value);cpu.f=0xd3u;step();
        check((uint8_t)(cpu.a==(value==0x8000u?0x0au:(uint8_t)(value^(value>>8)))&&
            z80_bc(&cpu)==value&&cpu.f==0xd3u&&cpu.pc==0x8001u),"LD A,(BC) address and flags",value,0u);
    }
    for(value=0u;value<256u;++value) for(flags=0u;flags<256u;++flags) {
        uint8_t expected=(uint8_t)((flags&0xc0u)|((flags&1u)!=0u?0x10u:1u));
        code(0x8000u,ccf,sizeof ccf);cpu.a=(uint8_t)value;cpu.f=(uint8_t)flags;step();
        check((uint8_t)(cpu.a==value&&(cpu.f&0xd3u)==expected),"CCF copies old C to H, clears N, preserves S/Z",value,flags);
    }
    for(bank=0u;bank<2u;++bank) {
        uint8_t instruction[]={bank==0u?0xddu:0xfdu,0xcbu,0x80u,0x16u};
        for(value=0u;value<256u;++value) for(flags=0u;flags<256u;++flags) {
            uint8_t result=(uint8_t)((value*2u)+(flags&1u));
            uint8_t expected=(uint8_t)((result==0u?0x40u:0u)|(result&0x80u)|(value>=128u));
            code(0x8000u,instruction,sizeof instruction);cpu.ix=0x0080u;cpu.iy=0x0080u;
            cpu.memory[0]= (uint8_t)value;cpu.f=(uint8_t)flags;cpu.a=0x5au;
            z80_set_bc(&cpu,0x1234u);z80_set_de(&cpu,0x5678u);z80_set_hl(&cpu,0x9abcu);step();
            check((uint8_t)(cpu.memory[0]==result&&(cpu.f&0xd3u)==expected&&cpu.a==0x5au&&
                z80_bc(&cpu)==0x1234u&&z80_de(&cpu)==0x5678u&&hl()==0x9abcu&&
                cpu.ix==0x80u&&cpu.iy==0x80u&&cpu.pc==0x8004u),"indexed RL memory and flags, no register copy",value,flags);
        }
        for(displacement=0u;displacement<256u;++displacement) for(which=0u;which<2u;++which) {
            uint16_t base=which==0u?0u:65535u;
            uint16_t address=(uint16_t)(base+(displacement<128u?displacement:displacement-256));
            instruction[2]=(uint8_t)displacement;code(0x8000u,instruction,sizeof instruction);
            cpu.ix=base;cpu.iy=base;cpu.memory[address]=0x80u;cpu.f=0xd3u;step();
            check((uint8_t)(cpu.memory[address]==1u&&(cpu.f&0xd3u)==1u),"indexed RL signed displacement and word wrap",bank,displacement);
        }
        instruction[2]=0u;code(0x8000u,instruction,sizeof instruction);cpu.ix=0x8003u;cpu.iy=0x8003u;cpu.f=1u;step();
        check((uint8_t)(cpu.memory[0x8003u]==0x2du&&cpu.pc==0x8004u),"indexed RL fetches opcode before aliased write",bank,0u);
    }
    for(which=0u;which<5u;++which) for(n=0u;n<4u;++n) for(flags=0u;flags<256u;++flags) {
        uint16_t source=sources[which],destination=destinations[which];
        uint8_t original=source==0x8001u?0xa0u:0x5au;
        cpu.memory[source]=0x5au;cpu.memory[destination]=0x99u;
        if(source==destination)cpu.memory[source]=0x5au;
        code(0x8000u,ldi,sizeof ldi);
        z80_set_hl(&cpu,source);z80_set_de(&cpu,destination);z80_set_bc(&cpu,counts[n]);
        cpu.a=0xc3u;cpu.f=(uint8_t)flags;step();
        check((uint8_t)(cpu.memory[destination]==original&&hl()==(uint16_t)(source+1u)&&
            z80_de(&cpu)==(uint16_t)(destination+1u)&&z80_bc(&cpu)==(uint16_t)(counts[n]-1u)&&
            cpu.a==0xc3u&&(cpu.f&0xd3u)==(flags&0xc1u)&&cpu.pc==0x8002u),
            "LDI one byte only, overlapping/wrapped addresses, BC0, preserved S/Z/C",which,flags);
    }
}

int main(int argc, char **argv)
{
    if (argc == 2) return reject_mode(argv[1]);
    if (argc != 1) return 2;
    arithmetic_bytes(); arithmetic_words(); shifts_bits_and_increment();
    branches(); indexed_operands(); stack_calls_and_exchange(); scheduler_instructions();
    movement_instructions(); player_instructions(); interaction_instructions();
    scoring_decimal_instructions(); logical_half_subtract_flags();
    scoring_control_instructions(); block_transfer_instructions(); lifecycle_instructions();
    maze_instructions();
    printf("PASS: %" PRIu32 " independent Z80 instruction checks\n", checks);
    return 0;
}
