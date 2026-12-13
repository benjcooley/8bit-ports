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

static void reset_game(void)
{
    sound_reset();
    memset(chip.memory + 0x6800, 0, 32);
    memset(chip.memory + 0x9a00, 0, 256);
    galaga_reset();
    starts = badges = 0;
}

static void compare_frame(unsigned cue, unsigned frame)
{
    for (unsigned half = 0; half < 2; ++half) {
        sound_nmi();
        sound_tick();
        compare(cue, 2 * frame + half);
    }
}

/* Start during and after the credit jingle, covering every phase of the
 * 32-frame game clock. Extra coins temporarily take all three voices.
 * Compare the entire tune so a pause or a restart also fails. */
static void opening(const uint8_t *messages, unsigned delay, unsigned coin, unsigned count)
{
    reset_game();
    uint8_t credits = 1;
    for (unsigned frame = 0; frame < delay + 420; ++frame) {
        if (frame == delay) credits = 0;
        if (frame >= delay + coin && frame < delay + coin + count) ++credits;
        galaga_frame(messages, credits, 0);
        compare_frame(GALAGA_SOUND_START, frame);
    }
    assert(starts == 1 && badges == 1);
    assert(!audio_volume[0] && !audio_volume[1] && !audio_volume[2]);
}

/* The fighter can shoot during the stage-three heading. Fire uses the
 * third voice, but the music has priority until its terminating tick.
 * A late shot should still be audible when the heading tune finishes. */
static void challenge_fire(const uint8_t *messages, unsigned delay)
{
    reset_game();
    galaga_front.mode = GALAGA_PLAYING;
    galaga_spawn_fighter(0);
    galaga_start.player_one[GALAGA_STAGE_NUMBER] = 2;
    galaga_next_stage(messages);
    assert(galaga_front.requests[GALAGA_SOUND_CHALLENGE]);
    for (unsigned frame = 0; frame < 96; ++frame) {
        galaga_frame(messages, 0, frame == delay ? EB_ACTION_PRIMARY : 0);
        compare_frame(GALAGA_SOUND_CHALLENGE, frame);
    }
    assert(galaga_front.requests[GALAGA_SOUND_FIRE]);
    assert(!audio_volume[0] && !audio_volume[1] && !audio_volume[2]);
}

/* The final hit can cross 20,000 just as the result music starts.
 * The extra fighter takes priority, then the canon becomes audible
 * on the note it would have reached without the award. */
static void challenge_award(const uint8_t *messages, uint8_t hits)
{
    reset_game();
    galaga_front.mode = GALAGA_PLAYING;
    galaga_init_scores(2);
    assert(galaga_finish_start(messages, 2));
    galaga_start.player_one[GALAGA_STAGE_NUMBER] = 3;
    galaga_start.player_one[GALAGA_STAGE_PHASE] = 0;
    galaga_session.phase = GALAGA_STAGE_CLEAR;
    galaga_hits.airborne = hits;
    galaga_start.score_events[GALAGA_HUNDREDS] = 200;
    unsigned cue = hits == 40 ? 20 : 14;
    for (unsigned frame = 0; frame < 420; ++frame) {
        galaga_frame(messages, 0, 0);
        compare_frame(cue, frame);
    }
    assert(galaga_front.requests[10] && galaga_front.requests[cue]);
}

/* $3040,$3047 and $054b..0562. The editor writes the rank to one of
 * two request bytes. All five places may be interrupted by another coin.
 * The credit chord masks the tune without altering its completion time. */
static void ranking_music(void)
{
    for (unsigned rank = 2; rank <= 5; ++rank) {
        reset_game();
        game_request(16, rank);
        unsigned stop = 768 + rank - 2;
        for (unsigned tick = 0; tick < stop + 40; ++tick) {
            if (tick == 480) game_request(24, 1);
            if (tick == stop) game_request(16, 0);
            sound_nmi();
            sound_tick();
            compare(16, tick);
        }
        assert(!audio_volume[0] && !audio_volume[1] && !audio_volume[2]);
    }
    /* Two NMIs per refresh and a 641-NMI period visit every possible
     * exit phase in 641 refreshes. Include the same-interrupt flourish
     * at the end of the second pass and its overlap with the next tune. */
    for (unsigned frame = 0; frame <= 642; ++frame) {
        reset_game();
        game_request(12, 255);
        unsigned release = 2 * frame;
        unsigned end = release + 641 - release % 641 + 30;
        for (unsigned tick = 0; tick < end + 2; ++tick) {
            if (tick == release) game_request(12, 1);
            if (frame == 642 && tick == 1260) game_request(24, 1);
            sound_nmi();
            sound_tick();
            compare(12, tick);
            assert(chip.memory[0x9aac] == first_place_loops);
            assert(!!chip.memory[0x9ab6] == (audio_cue[0] == 22));
            assert(!!(chip.memory[0x9aac] | chip.memory[0x9ab6]) == (tick + 1 < end));
        }
        assert(!audio_volume[0] && !audio_volume[1] && !audio_volume[2]);
    }
}

int main(void)
{
    static const uint8_t requests[] = {1, 2, 3, 4, 5, 6, 7, 9, 24, 10, 11, 12, 13, 14, 15, 16, 17, 19, 20, 21, 22, 0};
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
    comparisons = 0;
    ranking_music();
    printf("%u ranking voice comparisons passed for five places and all exit phases\n", comparisons);
    uint8_t messages[GALAGA_MESSAGE_BYTES];
    assert(fread(messages, sizeof messages, 1, stdin) == 1);
    comparisons = 0;
    for (unsigned delay = 1; delay <= 64; ++delay) opening(messages, delay, 0, 0);
    printf("%u opening voice comparisons passed for 64 coin-to-start delays\n", comparisons);
    comparisons = 0;
    opening(messages, 1, 24, 1);
    opening(messages, 1, 24, 2);
    opening(messages, 1, 230, 1);
    for (unsigned delay = 0; delay < 72; ++delay) challenge_fire(messages, delay);
    challenge_award(messages, 39);
    challenge_award(messages, 40);
    printf("%u voice comparisons passed for extra credits, fire and awards during music\n", comparisons);
    return 0;
}
