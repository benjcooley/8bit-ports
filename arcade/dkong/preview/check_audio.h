/* Exercise host audio without opening a device or playing the fixtures. */
static int pcm_peak(const int16_t pcm[AUDIO_FRAME])
{
    int peak = 0;
    for (int i = 0; i < AUDIO_FRAME; ++i) {
        int level = pcm[i] < 0 ? -pcm[i] : pcm[i];
        if (level > peak) peak = level;
    }
    return peak;
}

/* Fingerprints of the supplied sound program's DAC writes. Include
 * the machine-cycle offset as well as the byte so that page boundary
 * delays are checked. The second $FE inherits the first one's level. */
static int check_samples(void)
{
    static const struct {
        uint8_t selector;
        unsigned writes;
        uint32_t hash;
    } expected[] = {
        {0xfa, 4073, 0x3db5fd31u}, {0xfc, 8137, 0x43dd3cd5u},
        {0xfe, 6057, 0x27e8e2cau}, {0xfe, 6057, 0xaa3e21a0u}
    };
    for (unsigned i = 0; i < 4; ++i) {
        if (i != 3) sampled_reset();
        sampled_start(expected[i].selector);
        unsigned writes = 0;
        uint32_t hash = 2166136261u;
        for (int clock = 0; sampled_busy(); clock += 25) {
            if (clock > AUDIO_RATE * 25) return 0;
            int due = sampled.delay <= 0 && sampled.address;
            int time = (clock + sampled.delay) / 3;
            sampled_sample();
            if (due) {
                hash = (hash ^ (uint32_t)time) * 16777619u;
                hash = (hash ^ sampled.level) * 16777619u;
                ++writes;
            }
        }
        if (writes != expected[i].writes || hash != expected[i].hash) {
            fprintf(stderr, "Sample %u failed after %u DAC writes\n", i, writes);
            return 0;
        }
    }
    return 1;
}

static int check_audio(void)
{
    static const uint8_t cues[][2] = {
        {DK_AUDIO_COIN, 3}, {DK_AUDIO_STEP, 3}, {DK_AUDIO_JUMP, 3},
        {DK_AUDIO_IMPACT, 3}, {DK_AUDIO_FALL, 3}, {DK_AUDIO_REWARD, 3},
        {DK_AUDIO_DEATH, 3}, {DK_AUDIO_TUNE, 1}, {DK_AUDIO_TUNE, 2},
        {DK_AUDIO_TUNE, 6}, {DK_AUDIO_TUNE, 15}, {DK_AUDIO_MUSIC, 8},
        {DK_AUDIO_MUSIC, 4}, {DK_AUDIO_MUSIC, 3}, {DK_AUDIO_MUSIC, 11},
        {DK_AUDIO_TUNE, 5}, {DK_AUDIO_TUNE, 7}, {DK_AUDIO_TUNE, 12},
        {DK_AUDIO_TUNE, 13}, {DK_AUDIO_TUNE, 14}
    };
    if (!check_samples()) return 0;
    int16_t pcm[AUDIO_FRAME], first[AUDIO_FRAME];
    const unsigned count = sizeof cues / sizeof cues[0];
    for (unsigned i = 0; i < count; ++i) {
        audio_reset();
        audio_render(pcm);
        if (pcm_peak(pcm)) return 0;
        audio_command(cues[i][0], cues[i][1]);
        audio_render(pcm);
        int peak = pcm_peak(pcm);
        if (peak < 100 || peak >= 32767) {
            fprintf(stderr, "Unexpected peak %d for audio command %u/%u\n",
                    peak, cues[i][0], cues[i][1]);
            return 0;
        }
    }

    /* Reasserting the hammer latch must leave the music clock running. */
    audio_reset();
    audio_command(DK_AUDIO_MUSIC, 4);
    audio_render(first);
    audio_render(pcm);
    int16_t second[AUDIO_FRAME];
    memcpy(second, pcm, sizeof pcm);
    audio_reset();
    audio_command(DK_AUDIO_MUSIC, 4);
    audio_render(pcm);
    if (memcmp(first, pcm, sizeof pcm)) return 0;
    audio_command(DK_AUDIO_MUSIC, 4);
    audio_render(pcm);
    if (memcmp(second, pcm, sizeof pcm) || !memcmp(first, pcm, sizeof pcm)) return 0;

    /* A long pickup pulse repeats the reward while a short score pulse
     * finishes once. The underlying song starts after the final note. */
    for (int held = 0; held < 2; ++held) {
        audio_reset();
        audio_command(DK_AUDIO_REWARD, held ? 64 : 3);
        for (int frame = 0; frame < 80; ++frame) {
            if (frame >= 15) audio_command(DK_AUDIO_MUSIC, 4);
            audio_render(pcm);
            if (frame == 48 && music_state.phrase != (held ? 8 : 6)) return 0;
        }
        if (music_state.command != 4) return 0;
    }

    /* Replay real cabinet input. Verify all three sample starts, the
     * jump and the death sequence independently of the visual checks. */
    if (!start()) return 0;
    unsigned bursts = 0, previous = 0, audible = 0;
    for (int i = 0; i < 1200 && dk_game.phase != PLAY; ++i) {
        tick(0, 0);
        audio_render(pcm);
        int peak = pcm_peak(pcm);
        if (peak >= 32767) return 0;
        if (peak > 100) ++audible;
        if (sampled_busy() && !previous) ++bursts;
        previous = sampled_busy();
    }
    if (dk_game.phase != PLAY || bursts != 3 || audible < 500) {
        fprintf(stderr, "Intro had %u sample bursts and %u audible frames\n", bursts, audible);
        return 0;
    }
    if (!restart(1) || mixer.song != 8 || sweep.count || sampled_busy()) return 0;
    tick(DK_JUMP, 0);
    if (!mixer.jump) return 0;
    audio_render(pcm);
    if (pcm_peak(pcm) < 100) return 0;
    if (!restart(1)) return 0;
    for (int frame = 1; frame <= 494; ++frame) {
        tick(0, 0);
        audio_render(pcm);
        if (frame == 198 && (mixer.song || !mixer.stomp)) return 0;
        if (frame == 262 && (!sweep.count || pcm_peak(pcm) < 100)) return 0;
        if (frame == 380 && music_state.phrase != 9) return 0;
        if (pcm_peak(pcm) >= 32767) return 0;
    }
    printf("Audio passed: %u cues, %u laugh bursts, pickup gates, music and death\n",
           count, bursts);
    return 1;
}
