/* Run a complete PRG with x16emu's 65C02 and a small synthetic KERNAL.
 * The adapter owns the frame loop. Tests supply keyboard transitions and
 * compare game state at the next vertical blank. This harness models the
 * line waits and captures sequential PSG writes, without doing scanout. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "registers.h"
#include "fake6502.h"
#include "labels.h"

extern struct regs regs;
static uint8_t ram[65536], banks[9][8192], keys[4];
static unsigned key_index, tick, start_cycles;
static int playing;
static uint8_t pad_first = 255, pad_second = 255;
static unsigned psg_addr;
static uint8_t psg[64];
/* The two line compares can publish different tones within one frame. */
static uint8_t sound_updates[2][64];
static unsigned update_count;

uint8_t memory_get_ram_bank(void) { return ram[0]; }
uint8_t memory_get_rom_bank(void) { return ram[1]; }
void stop6502(uint16_t pc, uint8_t bank) { abort(); }
void vp6502(void) { abort(); }

uint8_t read6502(uint16_t addr, uint8_t bank)
{
    if (addr >= 0xa000 && addr < 0xc000) {
        assert(ram[0] < 9);
        return banks[ram[0]][addr - 0xa000];
    }
    if (addr == 0x9f27 && playing) {
        /* One 800-pixel row is 256 CPU clocks. Skip only the busy
         * waits at BIT ISR, keeping the renderer and sequencer costs. */
        unsigned line = ram[0x9f28] + ((ram[0x9f26] & 128u) << 1);
        unsigned due = (45 + line) * 256;
        unsigned elapsed = clockticks6502 - start_cycles;
        if (line && !(ram[addr] & 2) && elapsed < due)
            clockticks6502 += due - elapsed;
        /* A busy update may cross a compare before its first poll.
         * In that case the latch is already set. */
        if (line) ram[addr] |= 2;
        if (clockticks6502 - start_cycles >= 134400) ram[addr] |= 1;
    }
    return ram[addr];
}

void write6502(uint16_t addr, uint8_t bank, uint8_t value)
{
    if (addr >= 0xa000 && addr < 0xc000) {
        assert(!playing && ram[0] && ram[0] <= 8);
        banks[ram[0]][addr - 0xa000] = value;
    } else if (addr == 0x9f27) {
        ram[addr] &= (uint8_t)~value;
    } else {
        ram[addr] = value;
        if (addr == 0x9f22) {
            psg_addr = ram[0x9f20] + 256u * ram[0x9f21] + ((value & 1u) << 16);
        } else if (addr == 0x9f23 && (ram[0x9f22] >> 4) == 1) {
            if (psg_addr >= 0x1f9c0 && psg_addr < 0x1fa00)
                psg[psg_addr - 0x1f9c0] = value;
            if (playing && psg_addr == 0x1f9cf) {
                assert(update_count < 2);
                memcpy(sound_updates[update_count++], psg, sizeof psg);
            }
            ++psg_addr;
        }
    }
}

static void run_until_ready(void)
{
    while (regs.pc != at_ready) {
        assert(regs.pc && clockticks6502 - start_cycles < (playing ? 300000 : 20000000));
        /* Synthetic KERNAL replies. Charge 12,000 clocks per poll,
         * covering the measured four-event test with a connected pad. */
        if (regs.pc == 0xfec6) {
            assert(!ram[0] && key_index < 4);
            regs.a = keys[key_index++];
            regs.status &= ~FLAG_CARRY;
        } else if (regs.pc == 0xff56) {
            regs.a = pad_first;
            regs.x = pad_second;
            clockticks6502 += 12000;
        }
        step6502();
    }
    assert(regs.sp == 0x1ff);
}

#define COMPARE(name) do { \
    if (memcmp(ram + at_##name, &name, sizeof name)) { \
        fprintf(stderr, "Mismatch at tick %u in %s\n", tick, #name); \
        abort(); \
    } \
} while (0)

static void load_prg(const char *filename)
{
    memset(ram, 0xa5, sizeof ram);
    memset(banks, 0x5a, sizeof banks);
    FILE *f = fopen(filename, "rb");
    assert(f && fgetc(f) == 1 && fgetc(f) == 8);
    assert(fread(ram + 0x801, 1, 0x9f00 - 0x801, f) > 12 && fgetc(f) == EOF);
    fclose(f);
    ram[0] = ram[1] = ram[0x9f28] = 0;
    ram[0xfec6] = ram[0xff53] = ram[0xff56] = 0x60;  /* RTS */
    reset6502(false);
    regs.pc = 0x080d;
    run_until_ready();
    playing = 1;
}

static unsigned run_frame(void)
{
    key_index = update_count = 0;
    start_cycles = clockticks6502;
    regs.pc = at_frame;
    run_until_ready();
    memset(keys, 0, sizeof keys);
    return clockticks6502 - start_cycles;
}
