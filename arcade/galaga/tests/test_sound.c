/* Compare the adapter's note events with the local sound processor's NMI.
 * The register check reads the chip's four-bit input at each address. */
#include <assert.h>
#include "../sound.h"
#include "../../../tests/support/z80_subset.h"

static z80_t chip;
static unsigned comparisons;

static void sound_nmi(void)
{
    chip.pc = 0x66;
    chip.sp = 0x9b00;
    chip.instructions = 0;
    z80_push(&chip, 0xffff);
    while (chip.pc != 0xffff) {
        assert(chip.instructions < 5000);
        uint8_t op = chip.memory[chip.pc];
        uint8_t next = chip.memory[chip.pc + 1];
        /* Instructions used by the frequency and envelope calculations. */
        if (op == 0xcbu && next == 0x19u) {
            uint8_t before = chip.c;
            chip.c = (before >> 1) | ((chip.f & Z80_C) << 7);
            z80_flags(&chip, chip.c, before & 1);
            chip.pc += 2;
        } else if (op == 0x2fu) {
            chip.a ^= 0xff;
            chip.f |= Z80_H | Z80_N;
            ++chip.pc;
        } else if (op == 0xedu && next == 0x44u) {
            uint8_t old = chip.a;
            chip.a = 0;
            z80_sub_a(&chip, old, 0);
            chip.pc += 2;
        } else {
            z80_step(&chip);
            continue;
        }
        ++chip.instructions;
    }
    assert(chip.sp == 0x9b00);
}

static void compare(unsigned cue, unsigned tick)
{
    for (unsigned i = 0; i < 3; ++i) {
        unsigned base = 0x6811 + 5 * i;
        unsigned volume = chip.memory[base + 4] & 15;
        unsigned step = 0;
        for (unsigned n = 0; n < 4; ++n)
            step |= (chip.memory[base + n] & 15) << (n * 4);
        unsigned wave = chip.memory[0x6805 + 5 * i] & 7;
        unsigned pitch = sound_word(PHASE_STEPS + 2 * audio_pitch[i]);
        if (volume != audio_volume[i] ||
            (volume && ((step && wave != audio_instrument[i]) || step != pitch))) {
            fprintf(stderr, "cue %u tick %u voice %u WSG %u/%u/%u C %u/%u/%u\n",
                    cue, tick, i, volume, step, wave, audio_volume[i], pitch, audio_instrument[i]);
            exit(1);
        }
        ++comparisons;
    }
}

/* Deliver the actual game requests to both implementations. Main
 * $03df..03fd holds the reset line while it clears the playfield. The
 * portable core completes both writes in one call, so sample the high
 * pulse once before releasing it and starting the first chord. */
static unsigned starts, badges;
static void game_request(uint8_t cue, uint8_t value)
{
    chip.memory[cue == 24 ? 0x9a79 : 0x9aa0 + cue] = value;
    if (cue == 23 && value) sound_nmi();
    if (cue == 11 && value) ++starts;
    if (cue == 21 && value) ++badges;
    sound_request(cue, value);
}
#undef EB_HW_AUDIO_COMMAND
#define EB_HW_AUDIO_COMMAND(cue, value) game_request(cue, value)
#include "../galaga_arcade.c"

/* Start during and after the credit jingle, covering every phase of the
 * 32-frame game clock. The badge must leave all three music parts intact. */
static void opening(const uint8_t *messages, unsigned delay)
{
    sound_reset();
    memset(chip.memory + 0x6800, 0, 32);
    memset(chip.memory + 0x9a00, 0, 256);
    galaga_reset();
    starts = badges = 0;
    for (unsigned frame = 0; frame < delay + 420; ++frame) {
        galaga_frame(messages, frame < delay, 0);
        for (unsigned half = 0; half < 2; ++half) {
            sound_nmi();
            sound_tick();
            compare(GALAGA_SOUND_START, 2 * frame + half);
        }
    }
    assert(starts == 1 && badges == 1);
    assert(!audio_volume[0] && !audio_volume[1] && !audio_volume[2]);
}

int main(void)
{
    static const uint8_t requests[] = {1, 2, 3, 4, 7, 24, 10, 11, 13, 14, 15, 17, 19, 20, 21, 22, 0};
    (void)z80_call;
    assert(fread(chip.memory, 4096, 1, stdin) == 1);
    assert(fread(sound_data, sizeof sound_data, 1, stdin) == 1);
    memset(chip.executable, 1, 0x6da);
    for (unsigned j = 0; j < sizeof requests; ++j) {
        uint8_t cue = requests[j];
        sound_reset();
        memset(chip.memory + 0x6800, 0, 32);
        memset(chip.memory + 0x9a00, 0, 256);
        chip.memory[cue == 24 ? 0x9a79 : 0x9aa0 + cue] = 1;
        sound_request(cue, 1);
        for (unsigned tick = 1; tick <= 900; ++tick) {
            if (cue == 0) {
                chip.memory[0x9211] = (tick - 1) & 256 ? 0xff : 1;
                if (tick == 800) {
                    chip.memory[0x9aa0] = 0;
                    sound_request(0, 0);
                }
            }
            sound_nmi();
            sound_tick();
            compare(cue, tick);
        }
    }
    printf("%u isolated sound voice comparisons passed\n", comparisons);
    uint8_t messages[GALAGA_MESSAGE_BYTES];
    assert(fread(messages, sizeof messages, 1, stdin) == 1);
    comparisons = 0;
    for (unsigned delay = 1; delay <= 64; ++delay) opening(messages, delay);
    printf("%u opening voice comparisons passed for 64 coin-to-start delays\n", comparisons);
    return 0;
}
