/* Exercise the exact sound binding and SDL callback used by the preview. */
#define main invaders_preview_main
#include "../preview/preview.c"
#undef main
#include <assert.h>

enum { COUNT = RATE };
static int16_t output[COUNT], reference[COUNT];

static void render(int16_t *dest, int count)
{
    samples(NULL, (Uint8 *)dest, count * (int)sizeof *dest);
}

static int peak(int start, int end)
{
    int result = 0;
    for (int i = start; i < end; ++i)
        if (abs(output[i]) > result) result = abs(output[i]);
    return result;
}

static void quiet(void)
{
    audio_reset();
    render(output, 256);
    assert(!peak(128, 256));
}

static void gates(void)
{
    static const struct {
        uint8_t event, value;
        int length;
    } pulses[] = {
        {INV_SHOT, 1, SHOT_TIME}, {INV_HIT, 0, BLAST_TIME},
        {INV_HIT, 1, HIT_TIME}, {INV_HIT, 2, SAUCER_HIT_TIME},
        {INV_BONUS, 1, BONUS_TIME}
    };
    for (size_t i = 0; i < sizeof pulses / sizeof pulses[0]; ++i) {
        quiet();
        sound_event(pulses[i].event, pulses[i].value);
        render(output, COUNT);
        int length = pulses[i].length;
        assert(peak(0, TICK) > 500 && peak(length - TICK, length) > 10);
        assert(!peak(length + 128, COUNT));
    }
    /* The four march pitches descend, each gated for four ticks. */
    int previous = RATE;
    for (int pitch = 0; pitch < 4; ++pitch) {
        quiet();
        sound_event(INV_STEP, pitch);
        assert(effects.beat_hz < previous && effects.beat_hz > 0);
        previous = effects.beat_hz;
        render(output, COUNT);
        assert(peak(3 * TICK, 4 * TICK));
        assert(!peak(4 * TICK + 128, COUNT));
    }
    quiet();
    sound_event(INV_SAUCER, 1);
    render(output, COUNT);
    assert(peak(0, TICK) && peak(COUNT - TICK, COUNT));
    sound_event(INV_SAUCER, 0);
    render(output, COUNT);
    assert(!peak(128, COUNT));
}

static void chord(void)
{
    quiet();
    sound_event(INV_SHOT, 1);
    sound_event(INV_HIT, 0);
    sound_event(INV_HIT, 1);
    sound_event(INV_STEP, 3);
    sound_event(INV_SAUCER, 1);
    sound_event(INV_BONUS, 1);
}

static void continuity(void)
{
    chord();
    render(reference, COUNT);
    chord();
    for (int pos = 0; pos < COUNT;) {
        int block = 1 + (pos % 977);
        if (block > COUNT - pos) block = COUNT - pos;
        render(output + pos, block);
        pos += block;
    }
    assert(!memcmp(reference, output, sizeof output));
    assert(peak(0, COUNT) < 32767);

    chord();
    render(output, TICK);
    assert(effects.shot == SHOT_TIME - TICK);
    sound_event(INV_SHOT, 1);
    assert(effects.shot == SHOT_TIME);
    audio_pause(1);
    uint32_t noise = effects.noise;
    render(output, COUNT);
    assert(!peak(128, COUNT) && noise == effects.noise && effects.shot == SHOT_TIME);
    audio_pause(0);
    render(output, TICK);
    assert(peak(0, TICK) && effects.shot == SHOT_TIME - TICK);
    Uint8 odd[6] = {0, 0, 0, 0, 1, 2};
    samples(NULL, odd, 5);
    assert(!odd[4] && odd[5] == 2);
}

/* Use real frame inputs and inject only timers and the score threshold
 * so the test does not have to wait through a complete game. */
static void binding(void)
{
    quiet();
    invaders_reset();
    invaders_frame(INV_COIN);
    invaders_frame(INV_START);
    assert(effects.beat == STEP_TIME);
    invaders_frame(INV_FIRE);
    assert(effects.shot == SHOT_TIME);
    render(output, TICK);
    invaders_frame(INV_FIRE);
    assert(effects.shot == SHOT_TIME - TICK);
    invaders.saucer_timer = 1;
    invaders_frame(0);
    assert(effects.saucer);
    invaders.score = 1490;
    invader_saucer_hit();
    assert(!effects.saucer && effects.saucer_hit == SAUCER_HIT_TIME);
    assert(effects.bonus == BONUS_TIME);
    render(output, TICK);
    invader_award(100);
    assert(effects.bonus == BONUS_TIME - TICK);
    invaders_reset();
}

int main(void)
{
    if (fread(graphics, 1, sizeof graphics, stdin) != sizeof graphics) return EXIT_FAILURE;
    gates();
    continuity();
    binding();
    /* Refuse to open any physical device, even outside the runner. */
    assert(SDL_setenv("SDL_AUDIODRIVER", "dummy", 1) == 0);
    audio_start();
    assert(device && !strcmp(SDL_GetCurrentAudioDriver(), "dummy"));
    sound_event(INV_SHOT, 1);
    int consumed = 0;
    for (int i = 0; i < 100 && !consumed; ++i) {
        SDL_Delay(5);
        SDL_LockAudioDevice(device);
        consumed = effects.shot < SHOT_TIME;
        SDL_UnlockAudioDevice(device);
    }
    assert(consumed);
    audio_stop();
    assert(!device && !effects.shot);
    SDL_Quit();
    puts("Sound gates, march pitch, mixed callbacks, pause, game events and dummy playback passed");
    return 0;
}
