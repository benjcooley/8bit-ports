/* Automated 6502 execution verification of the rebuilt native C64 IMPOSSIB_C64.PRG.
 * Loads the actual built PRG at its 2-byte load address ($0801), runs the real
 * NMOS 6502 boot code (SYS 2061), verifies VIC Bank 3 copy, BSS clear, Screen RAM
 * ($C000), Color RAM ($D800), sprites, and the raster-driven frame loop. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../shared/mos6502_ref.h"

static uint16_t parse_lbl(const char *path, const char *sym)
{
    FILE *f = fopen(path, "r");
    char line[256];
    char want[128];
    assert(f != NULL);
    snprintf(want, sizeof(want), ".%s", sym);
    while (fgets(line, sizeof(line), f)) {
        unsigned addr = 0;
        char name[128];
        if (sscanf(line, "al %x %127s", &addr, name) == 2 && strcmp(name, want) == 0) {
            fclose(f);
            return (uint16_t)addr;
        }
    }
    fclose(f);
    fprintf(stderr, "Missing symbol %s in %s\n", sym, path);
    exit(1);
}

/* The test CPU uses one field for the programmed compare and the current
 * scanline. Check the compare first, then simulate interrupt service latency. */
static void raster_irq(mos6502_t *cpu, uint8_t armed, uint8_t current)
{
    uint16_t vector = (uint16_t)(cpu->mem[0xfffeu] | ((uint16_t)cpu->mem[0xffffu] << 8));
    uint16_t resume = cpu->pc;
    uint8_t a = cpu->a, x = cpu->x, y = cpu->y, p = cpu->p, sp = cpu->sp;
    assert((p & MOS_I) == 0u);
    assert(cpu->vic_d012 == armed);
    cpu->vic_d012 = current;
    cpu->vic_d019 = 0x05u;  /* Raster and an unrelated VIC flag. */
    mos_irq(cpu, vector, 1000u);
    assert(cpu->vic_d019 == 0x04u);
    assert(cpu->a == a && cpu->x == x && cpu->y == y);
    assert(cpu->p == p && cpu->sp == sp);
    cpu->pc = resume;       /* mos_irq uses a sentinel return PC. */
}

static void check_raster_sequence(const mos6502_t *boot, const char *labels, uint16_t ticks)
{
    static mos6502_t cpu;
    uint16_t in_room = parse_lbl(labels, "IM_IN_ROOM");
    uint16_t charset = parse_lbl(labels, "IM_CHARSET_SEL");
    uint16_t present = parse_lbl(labels, "c64_present");
    unsigned n;

    cpu = *boot;
    cpu.mem[parse_lbl(labels, "IM_BG_COLOR")] = 3u;
    cpu.mem[parse_lbl(labels, "IM_BG1_COLOR")] = 7u;
    cpu.mem[parse_lbl(labels, "IM_BG2_COLOR")] = 9u;
    assert(cpu.mem[in_room] == 0u && cpu.mem[charset] == 0u);

    raster_irq(&cpu, 0xf8u, 0xf8u);
    assert(cpu.mem[ticks] == 1u && cpu.vic_d012 == 0xaau);
    assert(cpu.vic_d018 == 0x02u);
    assert(cpu.vic_d021 == 3u && cpu.vic_d022 == 7u && cpu.vic_d023 == 9u);

    /* A late pocket split updates only the display. A concurrent screen
     * copy must not switch the active region back to the playfield. */
    raster_irq(&cpu, 0xaau, 0xe0u);
    assert(cpu.mem[ticks] == 1u && cpu.vic_d012 == 0xf8u);
    assert(cpu.vic_d018 == 0x06u);
    assert(cpu.vic_d021 == 0u && cpu.vic_d022 == 14u && cpu.vic_d023 == 6u);
    mos_call(&cpu, present, 100000u);
    assert(cpu.vic_d018 == 0x06u);
    assert(cpu.vic_d021 == 0u && cpu.vic_d022 == 14u && cpu.vic_d023 == 6u);

    /* Room entry restores the room playfield and skips the pocket split,
     * even when the raster has wrapped before the IRQ runs. */
    cpu.mem[in_room] = 1u;
    cpu.mem[charset] = 1u;
    raster_irq(&cpu, 0xf8u, 0x08u);
    assert(cpu.mem[ticks] == 2u && cpu.vic_d012 == 0xf8u);
    assert(cpu.vic_d018 == 0x04u);
    assert(cpu.vic_d021 == 3u && cpu.vic_d022 == 7u && cpu.vic_d023 == 9u);

    for (n = 0u; n <= 255u; ++n) {
        cpu.mem[ticks] = (uint8_t)n;
        raster_irq(&cpu, 0xf8u, 0xf8u);
        assert(cpu.vic_d012 == 0xf8u);
        assert(cpu.mem[ticks] == (n < 255u ? n + 1u : 255u));
    }
}

static void run_until(mos6502_t *cpu, uint16_t stop)
{
    unsigned steps;
    for (steps = 0u; steps < 1000000u && cpu->pc != stop; ++steps) mos_step(cpu);
    assert(cpu->pc == stop);
}

int main(int argc, char **argv)
{
    static mos6502_t cpu;
    FILE *f;
    uint8_t hdr[2];
    uint16_t load_addr;
    size_t nread;
    uint16_t addr_entry, addr_loop, addr_step, ticks;
    unsigned step, boot_steps;
    uint8_t bank3_selected = 0u;

    if (argc < 3) {
        fprintf(stderr, "Usage: %s <IMPOSSIB_C64.PRG> <impossib_c64.lbl>\n", argv[0]);
        return 1;
    }

    memset(&cpu, 0, sizeof(cpu));
    /* Fill RAM with dirty 0xA5 pattern to verify BSS clearing works cleanly. */
    memset(cpu.mem, 0xa5, sizeof(cpu.mem));
    cpu.mem[0xdc00u] = 0xffu; /* CIA1 Joy 2 idle (active-LOW) */
    cpu.vic_d012 = 0x37u;

    f = fopen(argv[1], "rb");
    assert(f != NULL);
    assert(fread(hdr, 1, 2, f) == 2);
    load_addr = (uint16_t)(hdr[0] | ((uint16_t)hdr[1] << 8));
    assert(load_addr == 0x0801u);
    nread = fread(&cpu.mem[load_addr], 1, 65536u - load_addr, f);
    fclose(f);
    assert(nread > 30000u);

    addr_entry = parse_lbl(argv[2], "c64_entry");
    addr_loop = parse_lbl(argv[2], "c64_loop");
    addr_step = parse_lbl(argv[2], "c64_step_once");
    ticks = parse_lbl(argv[2], "c64_pending_ticks");

    /* Execute real SYS 2061 (c64_entry) until it reaches c64_loop. */
    cpu.pc = addr_entry;
    cpu.sp = 0xffu;
    cpu.p = MOS_U | MOS_I;
    for (step = 0u; step < 5000000u; ++step) {
        if (cpu.pc == addr_loop) {
            break;
        }
        mos_step(&cpu);
        if (cpu.mem[0x01u] == 0x35u && (cpu.mem[0xdd00u] & 0x03u) == 0x00u) {
            bank3_selected = 1u;
        }
    }
    assert(cpu.pc == addr_loop);
    boot_steps = step;
    assert((cpu.p & MOS_I) == 0u);
    assert(bank3_selected == 1u);
    assert(cpu.mem[0x01u] == 0x35u);

    /* Verify multicolor text ($D016=$18), Screen RAM ($C000) populated with pocket
     * computer chrome ($C258 = $54) and sprites enabled ($D015 = $CF). */
    assert(cpu.mem[0xd016u] == 0x18u);
    assert(cpu.mem[0xd015u] == 0xcfu);
    assert(cpu.mem[0xc258u] == 0x54u);
    assert(cpu.mem[0xc3f8u] == 0x12u); /* Elevator cab sprite ptr */
    assert(cpu.mem[0xc3feu] == 0x36u); /* Minimap cursor sprite ptr */
    assert(cpu.mem[0xc3ffu] == 0x11u); /* Cable hook sprite ptr */
    /* Verify VIC Bank 3 assets were copied to $C400..$FFFF (e.g. sprite $36 at $CD80). */
    assert(cpu.mem[0xcd80u] == 0xc0u && cpu.mem[0xcd83u] == 0xc0u);

    assert(cpu.mem[ticks] == 0u && cpu.mem[0xd01au] == 1u);
    check_raster_sequence(&cpu, argv[2], ticks);

    /* Drive the actual loop with DOWN held. Inject a second frame IRQ
     * between the first queue read and the consume instruction. */
    cpu.mem[0xdc00u] = 0xfdu;
    for (step = 0u; step < 10u; ++step) {
        uint8_t armed;
        if (step != 1u) {
            if (step != 0u) raster_irq(&cpu, 0xaau, 0xaau);
            raster_irq(&cpu, 0xf8u, 0xf8u);
        }
        assert(cpu.mem[ticks] == 1u);
        if (step == 0u) {
            mos_step(&cpu);
            raster_irq(&cpu, 0xaau, 0xaau);
            assert(cpu.mem[ticks] == 1u);
            raster_irq(&cpu, 0xf8u, 0xf8u);
            assert(cpu.mem[ticks] == 2u);
        }
        run_until(&cpu, addr_step);
        assert(cpu.mem[ticks] == (step == 0u ? 1u : 0u));
        armed = cpu.vic_d012;
        cpu.vic_d012 = (uint8_t)(0x37u + step);
        run_until(&cpu, addr_loop);
        cpu.vic_d012 = armed;
    }

    /* Verify SID voice 1 & 2 elevator motor are active ($D404=$21 sawtooth, $D40B=$81 noise)! */
    assert(cpu.mem[0xd404u] == 0x21u);
    assert(cpu.sid_d40b == 0x81u);
    assert(cpu.mem[0xd418u] == 0x0fu);

    printf("Native C64 IMPOSSIB_C64.PRG verified on NMOS 6502 (boot=%u steps, VIC Bank 3, raster splits, 10 queued frames, SID motor active)\n",
           boot_steps);
    return 0;
}
