#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void runtime_video_write(uint16_t address, uint8_t value);
static void runtime_color_write(uint16_t address, uint8_t value);
#define ARCADE_VIDEO_WRITE(address,value) runtime_video_write((address),(value))
#define ARCADE_COLOR_WRITE(address,value) runtime_color_write((address),(value))
#ifndef ARCADE_RUNTIME_CORE
#define ARCADE_RUNTIME_CORE "../pacman_arcade.c"
#endif
#include ARCADE_RUNTIME_CORE
#include "../../../tests/support/z80_subset.h"
#include "runtime_reference.h"
static z80_t cpu;
static uint32_t checks, calls;
static uint32_t isa_checks;
static uint8_t saved_game[sizeof arcade_game], saved_ram[0x300];
typedef struct { uint16_t address; uint8_t value, color; } runtime_access_t;
static runtime_access_t expected_access[512], actual_access[512];
static unsigned expected_count, actual_count;
static uint8_t capture_access;
static void runtime_capture(runtime_access_t *out, unsigned *count, uint16_t address, uint8_t value, uint8_t color)
{
    if (*count >= 512u) { fputs("runtime trace overflow\n",stderr);exit(1); }
    out[*count].address=address;out[*count].value=value;out[*count].color=color;++*count;
}
static void runtime_video_write(uint16_t address,uint8_t value)
{
    if(capture_access)runtime_capture(actual_access,&actual_count,address,value,0u);
    if(address>=0x4000u&&address<0x4400u)arcade_video_tiles[address-0x4000u]=value;
}
static void runtime_color_write(uint16_t address,uint8_t value)
{
    if(capture_access)runtime_capture(actual_access,&actual_count,address,value,1u);
    if(address>=0x4400u&&address<0x4800u)arcade_video_colors[address-0x4400u]=value;
}

/* Test-only instruction additions. The production core never executes or
 * interprets Z80 instructions. P/V and undocumented flags are outside this
 * oracle's contract, just as in z80_subset.h. */
static void runtime_step(z80_t *machine)
{
    uint8_t opcode = machine->memory[machine->pc];
    uint8_t next = machine->memory[(uint16_t)(machine->pc + 1u)];
    if (opcode == 0xcbu && next == 0x7eu) {
        uint8_t value;
        (void)z80_fetch(machine);
        (void)z80_fetch(machine);
        value = (uint8_t)(machine->memory[z80_hl(machine)] & 128u);
        machine->f = (uint8_t)((machine->f & Z80_C) | Z80_H |
                              (value != 0u ? Z80_S : Z80_Z));
        ++machine->instructions;
    } else if ((opcode == 0xddu || opcode == 0xfdu) && next == 0x77u) {
        uint8_t displacement;
        uint16_t index = opcode == 0xddu ? machine->ix : machine->iy;
        uint16_t address;
        (void)z80_fetch(machine);
        (void)z80_fetch(machine);
        displacement = z80_fetch(machine);
        address = (uint16_t)(index + (displacement < 128u ?
                                     displacement : displacement - 256));
        machine->memory[address] = machine->a;
        ++machine->instructions;
    } else if (opcode == 0xedu && next == 0xb1u) {
        uint16_t remaining = z80_bc(machine), address = z80_hl(machine);
        uint8_t value, result, carry = (uint8_t)(machine->f & Z80_C);
        (void)z80_fetch(machine);
        (void)z80_fetch(machine);
        do {
            value = machine->memory[address];
            address = (uint16_t)(address + 1u);
            remaining = (uint16_t)(remaining - 1u);
            result = (uint8_t)(machine->a - value);
        } while (remaining != 0u && result != 0u);
        z80_set_hl(machine, address);
        z80_set_bc(machine, remaining);
        machine->f = (uint8_t)(carry | Z80_N | (result & Z80_S) |
            (result == 0u ? Z80_Z : 0u) |
            ((machine->a & 15u) < (value & 15u) ? Z80_H : 0u));
        ++machine->instructions;
    } else {
        z80_step(machine);
    }
}

static void isa_require(uint8_t condition, const char *operation)
{
    ++isa_checks;
    if (condition == 0u) {
        fprintf(stderr, "runtime oracle ISA failure: %s case %lu\n",
                operation, (unsigned long)isa_checks);
        exit(1);
    }
}

static void instruction_tests(void)
{
    static z80_t machine;
    uint16_t a, value, flags, displacement;
    uint8_t bank;
    static const uint16_t bases[] = {0u, 1u, 127u, 128u, 255u,
                                    256u, 0x7fffu, 0xff80u, 0xffffu};
    static const uint16_t lengths[] = {0u, 1u, 2u, 3u, 15u, 16u,
                                      255u, 256u, 257u, 65535u};
    unsigned int b, n, position;
    memset(&machine, 0, sizeof machine);
    memset(machine.executable + 0x7000u, 1, 3u);
    machine.memory[0x7000u] = 0xcbu;
    machine.memory[0x7001u] = 0x7eu;
    for (value = 0u; value < 256u; ++value) {
        for (flags = 0u; flags < 256u; ++flags) {
            machine.pc = 0x7000u;
            machine.f = (uint8_t)flags;
            machine.a = 0x39u;
            z80_set_hl(&machine, 0x8000u);
            machine.memory[0x8000u] = (uint8_t)value;
            runtime_step(&machine);
            isa_require((uint8_t)(machine.f == ((flags & 1u) | 16u |
                (value >= 128u ? 128u : 64u)) && machine.a == 0x39u &&
                machine.memory[0x8000u] == value && machine.pc == 0x7002u),
                "BIT 7,(HL), all values and flags");
        }
    }
    for (bank = 0u; bank < 2u; ++bank) {
        for (b = 0u; b < sizeof bases / sizeof bases[0]; ++b) {
            for (displacement = 0u; displacement < 256u; ++displacement) {
                for (a = 0u; a < 256u; ++a) {
                    uint16_t target = (uint16_t)((int32_t)bases[b] +
                        (displacement < 128u ? (int32_t)displacement :
                                               (int32_t)displacement - 256));
                    machine.pc = 0x7000u;
                    machine.memory[0x7000u] = bank == 0u ? 0xddu : 0xfdu;
                    machine.memory[0x7001u] = 0x77u;
                    machine.memory[0x7002u] = (uint8_t)displacement;
                    machine.ix = bases[b]; machine.iy = bases[b];
                    machine.a = (uint8_t)a; machine.f = (uint8_t)(a ^ displacement);
                    runtime_step(&machine);
                    isa_require((uint8_t)(machine.memory[target] == a &&
                        machine.a == a && machine.f == (uint8_t)(a ^ displacement) &&
                        machine.ix == bases[b] && machine.iy == bases[b] &&
                        machine.pc == 0x7003u), "indexed store value/displacement/wrap");
                }
            }
        }
    }
    machine.memory[0x7000u] = 0xedu;
    machine.memory[0x7001u] = 0xb1u;
    for (a = 0u; a < 256u; ++a) {
        for (value = 0u; value < 256u; ++value) {
            for (flags = 0u; flags < 2u; ++flags) {
                int result = (int)a - (int)value;
                uint8_t expected = (uint8_t)(flags | 2u |
                    (((uint8_t)result >= 128u) ? 128u : 0u) |
                    (result == 0 ? 64u : 0u) |
                    ((a % 16u) < (value % 16u) ? 16u : 0u));
                machine.pc = 0x7000u; machine.a = (uint8_t)a;
                machine.f = (uint8_t)(0xfeu | flags);
                z80_set_bc(&machine, 1u); z80_set_hl(&machine, 0xffffu);
                machine.memory[0xffffu] = (uint8_t)value;
                runtime_step(&machine);
                isa_require((uint8_t)(machine.a == a && machine.f == expected &&
                    z80_bc(&machine) == 0u && z80_hl(&machine) == 0u &&
                    machine.pc == 0x7002u), "CPIR all subtraction operands/carry");
            }
        }
    }
    for (n = 0u; n < sizeof lengths / sizeof lengths[0]; ++n) {
        uint32_t count = lengths[n] == 0u ? 65536u : lengths[n];
        for (b = 0u; b < sizeof bases / sizeof bases[0]; ++b) {
            for (position = 0u; position < 4u; ++position) {
                uint32_t visited = position == 0u ? 1u :
                    position == 1u ? (count / 2u + 1u) : count;
                uint8_t found = (uint8_t)(position != 3u);
                memset(machine.memory, 0x55, sizeof machine.memory);
                machine.pc = 0x7000u; machine.a = 0xaau; machine.f = 0xffu;
                machine.memory[0x7000u] = 0xedu; machine.memory[0x7001u] = 0xb1u;
                z80_set_bc(&machine, lengths[n]); z80_set_hl(&machine, bases[b]);
                /* Instruction bytes are part of memory; choose search starts
                 * so match insertion never overwrites the instruction. */
                if (found != 0u) {
                    uint16_t target = (uint16_t)(bases[b] + visited - 1u);
                    if (target == 0x7000u || target == 0x7001u) continue;
                    machine.memory[target] = 0xaau;
                }
                runtime_step(&machine);
                isa_require((uint8_t)(machine.a == 0xaau &&
                    z80_hl(&machine) == (uint16_t)(bases[b] + visited) &&
                    z80_bc(&machine) == (uint16_t)(lengths[n] - visited) &&
                    (machine.f & (Z80_C | Z80_N | Z80_Z)) ==
                        (uint8_t)(Z80_C | Z80_N | (found != 0u ? Z80_Z : 0u)) &&
                    machine.pc == 0x7002u), "CPIR stop/count/word wrap");
            }
        }
    }
    printf("Runtime ISA extensions: %lu independent checks\n", (unsigned long)isa_checks);
}
static void require(uint8_t ok, const char *label, uint16_t entry, uint16_t addr) {
    ++checks;
    if (!ok) { fprintf(stderr,"%s entry%04x address%04x original%02x C%02x case%lu\n",label,entry,addr,cpu.memory[addr],addr<0x4400u?arcade_video_tiles[addr-0x4000u]:arcade_video_colors[addr-0x4400u],(unsigned long)calls);exit(1); }
}
static void begin(uint8_t salt) {
    uint16_t i;
    memset(&arcade_game,0,sizeof arcade_game);
    for (i = 0u; i < sizeof saved_ram; ++i)
        cpu.memory[0x4c00u + i] = (uint8_t)(salt + i * 19u);
    for(i=0;i<2048u;++i) {
        uint8_t v=(uint8_t)(i*37u+salt);
        cpu.memory[0x4000u+i]=v;
        cpu.memory[0xc000u+i]=v;
        if(i<1024u)arcade_video_tiles[i]=v;
        else arcade_video_colors[i-1024u]=v;
    }
}
static void call(uint16_t entry) {
    memcpy(saved_game, &arcade_game, sizeof saved_game);
    memcpy(saved_ram, cpu.memory + 0x4c00u, sizeof saved_ram);
    cpu.sp=0x6000u;z80_push(&cpu,0xffffu);cpu.pc=entry;cpu.instructions=0u;
    while(cpu.pc!=0xffffu) {
        uint16_t mirrored_store = 0u;
        if (cpu.instructions >= 100000u) require(0u,"bounded routine",entry,0x4000u);
        /* Color/text writes use A15 as text-orientation metadata. The
         * original video hardware ignores that address line. Decode it at
         * the memory boundary, preserving the actual IX register and every
         * original instruction byte. These four stores all have offset 0. */
        if (cpu.pc==0x2c89u || cpu.pc==0x2cb1u || cpu.pc==0x2c9bu || cpu.pc==0x2ca4u) {
            if (cpu.ix >= 0xc000u && cpu.ix < 0xc800u) mirrored_store = cpu.ix;
        }
        if(capture_access&&(cpu.pc==0x2c89u||cpu.pc==0x2cb1u||cpu.pc==0x2c9bu||cpu.pc==0x2ca4u))
            runtime_capture(expected_access,&expected_count,mirrored_store!=0u?(uint16_t)(cpu.ix&0x7fffu):cpu.ix,cpu.pc==0x2cb1u?0x40u:cpu.a,
                            (uint8_t)(cpu.pc==0x2c9bu||cpu.pc==0x2ca4u));
        runtime_step(&cpu);
        if (mirrored_store != 0u)
            cpu.memory[mirrored_store & 0x7fffu] = cpu.memory[mirrored_store];
    }
    ++calls;
}
static void compare(uint16_t entry) {
    uint16_t i;
    for(i=0;i<1024u;++i) {
        require(cpu.memory[0x4000u+i]==arcade_video_tiles[i],"tiles",entry,0x4000u+i);
        require(cpu.memory[0x4400u+i]==arcade_video_colors[i],"colors",entry,0x4400u+i);
    }
    require((uint8_t)(memcmp(saved_game, &arcade_game, sizeof saved_game) == 0),
            "unchanged canonical state", entry, 0x4000u);
    require((uint8_t)(memcmp(saved_ram, cpu.memory + 0x4c00u, sizeof saved_ram) == 0),
            "unchanged original state", entry, 0x4000u);
}
int main(void) {
    uint16_t i,j,salt;
    (void)z80_call; /* This harness supplies its own bounded instruction loop. */
    instruction_tests();
    memcpy(cpu.memory,reference,sizeof reference);
    for(i=0;i<sizeof code_ranges/sizeof code_ranges[0];++i)
        memset(cpu.executable+code_ranges[i][0],1,code_ranges[i][1]-code_ranges[i][0]);
    /* $23ED dispatches through two words, so only parameters 0/1 belong to
     * this translated entry's verified domain. */
    for(i=0;i<2;++i) {begin((uint8_t)i);cpu.b=(uint8_t)i;call(0x23ed);arcade_screen_clear((uint8_t)i);compare(0x23ed);}
    begin(17);call(0x240d);arcade_colors_clear();compare(0x240d);
    for(i=0;i<256;++i) {begin((uint8_t)i);cpu.b=(uint8_t)i;call(0x24d7);arcade_maze_colors((uint8_t)i);compare(0x24d7);}
    for(j=0;j<4;++j)for(i=0;i<256;++i) {
        begin((uint8_t)i);cpu.memory[0x4e00]=(uint8_t)j;cpu.memory[0x4e15]=(uint8_t)i;
        arcade_game.game_mode=(uint8_t)j;arcade_game.displayed_lives=(uint8_t)i;
        call(0x2b6a);arcade_lives_display();compare(0x2b6a);
    }
    for(j=0;j<4;++j)for(i=0;i<255;++i) {
        begin((uint8_t)i);cpu.memory[0x4e00]=(uint8_t)j;cpu.memory[0x4e13]=(uint8_t)i;
        arcade_game.game_mode=(uint8_t)j;arcade_game.level=(uint8_t)i;
        call(0x2bea);arcade_fruit_row();compare(0x2bea);
    }
    for(salt=0;salt<4;++salt)for(j=0;j<2;++j)for(i=0;i<55u;++i) {
        uint8_t id=(uint8_t)(i|(j?128u:0u));
        unsigned access;
        if(i>=0x18u&&i<=0x1au)continue;
        begin((uint8_t)(id+salt*71u));cpu.b=id;
        expected_count=0u;actual_count=0u;capture_access=1u;
        call(0x2c5e);arcade_message(id);capture_access=0u;compare(0x2c5e);
        require((uint8_t)(expected_count==actual_count),"ordered message access count",0x2c5eu,id);
        for(access=0u;access<expected_count;++access)
            require((uint8_t)(expected_access[access].address==actual_access[access].address&&
                expected_access[access].value==actual_access[access].value&&
                expected_access[access].color==actual_access[access].color),"ordered message tile/color access",0x2c5eu,id);
    }
    /* Mode 1 returns before the level-255 data dependency. Other modes stop
     * at an explicit source boundary; they do not guess split-screen data. */
    begin(255u); cpu.memory[0x4e00u] = 1u; cpu.memory[0x4e13u] = 255u;
    arcade_game.game_mode = 1u; arcade_game.level = 255u;
    call(0x2beau); arcade_fruit_row(); compare(0x2beau);
    printf("Runtime video: %lu comparisons, %lu original calls\n",(unsigned long)checks,(unsigned long)calls);
    return 0;
}
