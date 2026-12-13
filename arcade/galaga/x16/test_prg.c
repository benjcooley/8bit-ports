/* Execute the BASIC SYS entry and the complete linked 65C02 frame loop.
 * Only the keyboard, pad and VERA registers are simulated here. The CPU
 * is x16emu's. test_video.py checks the actual pixel and slot conversion.
 */
#include "../../../shared/x16/replay.h"
#include "../sound.h"
#include "../galaga_arcade.c"
#include "../tests/routes.h"

/* No extra oscillator may keep an old note alive after a rest. Compare
 * both actual VERA writes each frame, including a newly released voice. */
static void check_voice_gates(const uint8_t *values)
{
    for (unsigned i = 0; i < 3; ++i) {
        unsigned level = audio_volume[i] >> (audio_playing[i] == 0);
        int active = audio_pitch[i] && level;
        assert(!!(values[i*4 + 2] & 63) == active);
        if (active) {
            unsigned pitch = sound_word(PHASE_STEPS + 2u * audio_pitch[i]);
            unsigned step = values[i*4] + 256u*values[i*4 + 1];
            assert(step == (unsigned)(pitch * (96000.0 * 1024 / 25000000) + .5));
        }
    }
    assert(!!(values[14] & 63) == !!audio_blast);
    for (unsigned i = 4; i < 16; ++i) assert(!values[i*4 + 2]);
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    int pair = !strcmp(argv[2], "pair");
    uint8_t table[GALAGA_MESSAGE_BYTES], graphics[14251 - GALAGA_MESSAGE_BYTES];
    assert(fread(table, sizeof table, 1, stdin) == 1);
    assert(fread(graphics, sizeof graphics, 1, stdin) == 1);
    assert(fread(sound_data, sizeof sound_data, 1, stdin) == 1);
    load_prg(argv[1]);
    assert(!memcmp(banks[8]+0x1200, table, sizeof table));
    sound_reset();
    galaga_reset();
    unsigned peak = 0, previous = 0;
    for (tick = 1; tick <= (pair ? 7520 : 12560); ++tick) {
        uint8_t action = pair ? turn_action(tick) : rank_action(tick);
        uint8_t credits = tick <= (pair ? 2 : 1) ? tick : 0;
        unsigned code = action == EB_ACTION_LEFT ? 79 : action == EB_ACTION_RIGHT ? 89 :
                        action == EB_ACTION_PRIMARY ? 61 : 0;
        if (tick <= (pair ? 3 : 2)) {
            keys[0] = credits ? 6 : pair ? 3 : 2;
            keys[1] = keys[0] | 128;
        } else if (code != previous) {
            if (previous) keys[0] = previous | 128;
            keys[!!previous] = code;
        }
        previous = code;
        galaga_frame(table, credits, action);
        if (!pair && tick == 10688)
            assert(galaga_start.player_one[GALAGA_STAGE_NUMBER] == 5);
        unsigned elapsed = run_frame();
        assert(update_count == 2);
        sound_tick();
        check_voice_gates(sound_updates[0]);
        sound_tick();
        check_voice_gates(sound_updates[1]);
        assert(ram[0] == 8);
        if (elapsed > peak) peak = elapsed;
        if (elapsed >= 134400)
            fprintf(stderr, "Slow tick %u: %u clocks, phase %d\n", tick, elapsed,
                    galaga_session.phase);
        assert(ram[at_input_actions] == action && ram[at_input_credits] == credits);
        COMPARE(galaga_video);
        COMPARE(galaga_prompt);
        COMPARE(galaga_session);
        COMPARE(galaga_front);
        COMPARE(galaga_honors);
        COMPARE(audio_volume);
        COMPARE(audio_instrument);
        COMPARE(audio_pitch);
        COMPARE(audio_playing);
        COMPARE(audio_blast);
    }
    assert(peak < 134400 && !ram[at_overruns] && !ram[at_overruns + 1]);
    assert(galaga_session.phase == GALAGA_INSERT_COIN);
    if (!pair) {
        unsigned score = 0;
        for (unsigned i = 0; i < 7; ++i) {
            uint8_t digit = galaga_video[0x3fe - i];
            score = 10 * score + (digit == 0x24 ? 0 : digit);
        }
        assert(score == 20260);
        assert(galaga_honors.names[0] == 12 && galaga_honors.names[1] == 11 &&
               galaga_honors.names[2] == 42);
    }
    printf("%s: %u matching ticks, peak %u clocks with waits, %u overruns\n",
           argv[2], tick-1, peak, ram[at_overruns]+256u*ram[at_overruns+1]);
}
