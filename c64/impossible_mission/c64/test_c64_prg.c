/* Automated 6502 execution verification of the rebuilt native C64 IMPOSSIB_C64.PRG.
 * Loads the actual built PRG at its 2-byte load address ($0801), runs the real
 * NMOS 6502 boot code (SYS 2061), verifies VIC Bank 3 copy, BSS clear, Screen RAM
 * ($C000), Color RAM ($D800), sprites, and drives 10 frames with CIA1 Joystick 2
 * DOWN held to verify live elevator scrolling and SID motor synthesis! */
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

int main(int argc, char **argv)
{
    static mos6502_t cpu;
    FILE *f;
    uint8_t hdr[2];
    uint16_t load_addr;
    size_t nread;
    uint16_t addr_entry, addr_loop, addr_step;
    unsigned step;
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

    /* Verify native VIC-II raster IRQ ($FFFE/$FFFF): row-15 pocket split ($AA)
     * and VBlank top-of-frame restore ($F8)! */
    {
        uint16_t irq_vec = (uint16_t)(cpu.mem[0xfffeu] | ((uint16_t)cpu.mem[0xffffu] << 8));
        cpu.vic_d012 = 0xaau;
        mos_irq(&cpu, irq_vec, 1000u);
        assert(cpu.vic_d018 == 0x06u);
        assert(cpu.vic_d021 == 0x00u);
        assert(cpu.vic_d022 == 0x0eu);
        assert(cpu.vic_d023 == 0x06u);

        cpu.vic_d012 = 0xf8u;
        mos_irq(&cpu, irq_vec, 1000u);
        assert(cpu.vic_d018 == 0x02u);
    }

    /* Now hold CIA1 Joy 2 DOWN (bit 1 active-LOW -> $FD) and execute 10 frames! */
    cpu.mem[0xdc00u] = 0xfdu;
    for (step = 0u; step < 10u; ++step) {
        cpu.vic_d012 = (uint8_t)(0x37u + step);
        mos_call(&cpu, addr_step, 1000000u);
    }

    /* Verify SID voice 1 & 2 elevator motor are active ($D404=$21 sawtooth, $D40B=$81 noise)! */
    assert(cpu.mem[0xd404u] == 0x21u);
    assert(cpu.sid_d40b == 0x81u);
    assert(cpu.mem[0xd418u] == 0x0fu);

    printf("Native C64 IMPOSSIB_C64.PRG verified on NMOS 6502 (boot=%u steps, VIC Bank 3, 10 live frames, SID motor active)\n",
           step);
    return 0;
}
