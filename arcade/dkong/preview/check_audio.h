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

/* Compare the supplied program's loop and rivet traces. The mixed
 * cases drive command 13 for three frames, then restore the song.
 * Frame 223 is the first pin on the practice route. */
static int check_music_loops(void)
{
    static const struct {
        uint8_t command, pin_frame;
        unsigned frames, writes;
        uint32_t hash;
    } loops[] = {
        {8, 0, 210, 40423, 0xa22a0cb4u}, {3, 0, 210, 40324, 0xb879df07u},
        {4, 0, 210, 40386, 0x246481b1u}, {9, 0, 210, 40345, 0xc7d0db50u},
        {11, 0, 210, 40322, 0x56b08311u},
        {10, 0, 210, 40653, 0x01a809a0u}, {10, 12, 60, 11590, 0x2a6530e8u},
        {11, 12, 60, 11494, 0x2075988bu}, {3, 12, 60, 11489, 0x3c31b4a1u},
        {4, 12, 60, 11489, 0x65eac368u}, {11, 223, 270, 51829, 0x08442707u}
    };
    for (unsigned i = 0; i < sizeof loops / sizeof loops[0]; ++i) {
        music_reset();
        music_select(loops[i].command);
        unsigned writes = 0;
        uint32_t hash = 2166136261u;
        int end = loops[i].frames * AUDIO_FRAME * 100;
        int start = loops[i].pin_frame * AUDIO_FRAME * 100;
        for (int clock = 0; clock <= end; clock += 100) {
            if (start && clock == start) {
                chime.rivet = 1;
                chime.frames = 3;
            }
            if (clock == start + 3 * AUDIO_FRAME * 100) chime.frames = 0;
            int due = music_state.running && music_state.dac_clock <= 0;
            int time = clock + music_state.dac_clock;
            music_sample();
            if (due && time < end) {
                hash = (hash ^ (uint32_t)(time / 12)) * 16777619u;
                hash = (hash ^ (uint32_t)(music_state.level + 48)) * 16777619u;
                ++writes;
            }
        }
        if (writes != loops[i].writes || hash != loops[i].hash) {
            fprintf(stderr, "Music %u failed after %u DAC writes\n", loops[i].command, writes);
            return 0;
        }
    }
    music_reset();
    return 1;
}

/* A playlist has one clock across the melody, waits and all three
 * bursts. Fingerprint raw levels before the host's output filters. */
static int check_playlist(uint8_t id, unsigned count, uint32_t expected)
{
    audio_reset();
    audio_command(DK_AUDIO_TUNE, id);
    uint32_t hash = 2166136261u;
    unsigned writes = 0;
    for (int time = 0; mixer.sample_cursor; time += 25) {
        if (time > AUDIO_RATE * 25 * 5) return 0;
        int melody = music_busy();
        int delay = melody ? music_state.dac_clock / 4 : sampled.delay;
        int due = delay <= 0 && (melody ? music_state.running : sampled.address);
        digital_sample();
        if (due) {
            int level = melody ? music_state.level + 96 : sampled.level;
            hash = (hash ^ (uint32_t)((time + delay) / 3)) * 16777619u;
            hash = (hash ^ (uint32_t)level) * 16777619u;
            ++writes;
        }
    }
    if (writes == count && hash == expected) return 1;
    fprintf(stderr, "Playlist %u failed after %u DAC writes (%08x)\n", id, writes, hash);
    return 0;
}

/* Walk right from the first spawn. Silence the music so the pulse
 * count and attack energy come from the rendered footsteps alone. */
static int check_footsteps(void)
{
    static const unsigned cycles[] = {21, 23, 19, 22};
    int16_t pcm[AUDIO_FRAME];
    double attack[4] = {0};
    if (!restart(1)) return 0;
    audio_command(DK_AUDIO_MUSIC, 0);
    for (int frame = 1; frame <= 8; ++frame) {
        play_step(DK_RIGHT);
        audio_render(pcm);
        if (pcm_peak(pcm)) return 0;
    }
    for (int step = 0; step < 4; ++step) {
        unsigned pulses = 0;
        /* Count only crossings within the gate. It can open halfway
         * through a positive pulse from the running oscillator. */
        int previous = 1;
        for (int frame = 0; frame < 12; ++frame) {
            if (walk.gate != (frame < 3 ? 3 - frame : 0)) return 0;
            play_step(DK_RIGHT);
            audio_render(pcm);
            if (frame < 3) {
                for (int i = 0; i < AUDIO_FRAME; ++i) {
                    if (previous <= 0 && pcm[i] > 0) ++pulses;
                    previous = pcm[i];
                    if (!frame) attack[step] += (double)pcm[i] * pcm[i];
                }
            }
            /* The release is audible and then fades before the next step. */
            if (frame == 3 && pcm_peak(pcm) < 500) return 0;
            if (frame == 11 && pcm_peak(pcm) > 100) return 0;
        }
        if (pulses != cycles[step]) {
            fprintf(stderr, "Step %d had %u pulses, expected %u\n",
                    step + 1, pulses, cycles[step]);
            return 0;
        }
    }
    return attack[1] > 1.2 * attack[0] && attack[1] > 1.1 * attack[3];
}

/* Let each board expire under protection. The original music latch
 * stays at 3, so only the preview should resume the board tune. */
static int check_bonus_warning(void)
{
    int16_t pcm[AUDIO_FRAME];
    invincible = 1;
    for (int board = 1; board <= 4; ++board) {
        if (board == 2) continue;
        int song = board == 4 ? 11 : board == 3 ? 10 : 8;
        if (board == 3) {
            if (!start_elevators() || !fast_forward()) return 0;
        } else if (!restart(1)) return 0;
        if (board == 4) {
            dk_advance_board(0);
            if (!fast_forward()) return 0;
        }
        if (dk_game.screen != board || mixer.song != song) return 0;
        int warned = 0;
        for (int frame = 0; frame < 7200 && !dk_game.timeout; ++frame) {
            play_step(0);
            audio_render(pcm);
            if (dk_game.phase != PLAY) return 0;
            int low = dk_game.bonus < 0x10;
            if (dk_game.music != (low ? 3 : song)) return 0;
            if (low && !warned && dk_game.bonus != 0x09) return 0;
            if (low) warned = 1;
            int expected = low && dk_game.bonus ? 3 : song;
            if (mixer.song != expected || music_state.command != expected) return 0;
        }
        if (!warned || !dk_game.timeout || dk_game.bonus) return 0;

        /* Toggle during grace, then simulate the hammer releasing the
         * original command. Neither should leave a stale song behind. */
        toggle_invincibility();
        if (mixer.song != 3) return 0;
        toggle_invincibility();
        if (mixer.song != song) return 0;
        audio_command(DK_AUDIO_MUSIC, 4);
        if (mixer.song != 4) return 0;
        audio_command(DK_AUDIO_MUSIC, dk_game.music);
        for (int i = 0; i < 300; ++i) {
            play_step(0);
            audio_render(pcm);
            if (mixer.song != song || music_state.command != song) return 0;
        }
        if (dk_game.phase != PLAY || dk_stage.timeout_phase != 3) return 0;
    }
    invincible = 0;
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
    if (!check_samples() || !check_music_loops()) return 0;
    if (!check_playlist(7, 37358, 0x5912c291u) ||
        !check_playlist(15, 18171, 0x71e14a47u)) return 0;
    if (!check_bonus_warning()) {
        fputs("Low-bonus warning or practice timeout failed\n", stderr);
        return 0;
    }
    if (!check_footsteps()) {
        fputs("Footstep timing, pitch or level failed\n", stderr);
        return 0;
    }
    int16_t pcm[AUDIO_FRAME], first[AUDIO_FRAME];
    const unsigned count = sizeof cues / sizeof cues[0];
    for (unsigned i = 0; i < count; ++i) {
        audio_reset();
        audio_render(pcm);
        if (pcm_peak(pcm)) return 0;
        audio_command(cues[i][0], cues[i][1]);
        if (cues[i][0] == DK_AUDIO_STEP || cues[i][0] == DK_AUDIO_REWARD ||
            (cues[i][0] == DK_AUDIO_TUNE && (cues[i][1] == 7 || cues[i][1] == 13))) {
            audio_render(pcm);
            if (pcm_peak(pcm)) return 0;
        }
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

    /* The pickup can repeat a chime while the hammer song runs.
     * A pin reached during the prize chime must not restart it. */
    for (int held = 0; held < 2; ++held) {
        audio_reset();
        audio_command(DK_AUDIO_REWARD, held ? 64 : 3);
        for (int frame = 0; frame < 80; ++frame) {
            if (frame >= 15) audio_command(DK_AUDIO_MUSIC, 4);
            if (!held && frame == 34) audio_command(DK_AUDIO_TUNE, 13);
            audio_render(pcm);
            if (frame == 48 && (!!chime.cursor != held || music_state.command != 4)) return 0;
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
    /* Compare the attacks after filtering during actual girder play.
     * The second and fourth notes should stand out even if the pitch
     * table, beat and overall mixer gain are all unchanged. */
    int attack[5] = {0};
    static const int onset[] = {1, 26, 44, 52, 61};
    if (!restart(1)) return 0;
    for (int frame = 1; frame <= 494; ++frame) {
        tick(0, 0);
        audio_render(pcm);
        for (int i = 0; i < 5; ++i) {
            if (frame == onset[i] || frame == onset[i] + 1) {
                int peak = pcm_peak(pcm);
                if (peak > attack[i]) attack[i] = peak;
            }
        }
        if (frame == 198 && (mixer.song || !mixer.stomp)) return 0;
        if (frame == 262 && (!sweep.count || pcm_peak(pcm) < 100)) return 0;
        if (frame == 380 && music_state.phrase != 9) return 0;
        if (pcm_peak(pcm) >= 32767) return 0;
    }
    if (attack[1] * 10 < attack[0] * 13 || attack[1] <= attack[2] ||
        attack[3] * 10 < attack[2] * 11 || attack[3] <= attack[4]) {
        fprintf(stderr, "Unexpected girder peaks %d %d %d %d %d\n",
                attack[0], attack[1], attack[2], attack[3], attack[4]);
        return 0;
    }
    printf("Audio passed: %u cues, %u laugh bursts, pickup gates, girder accents, steps, low bonus and death\n",
           count, bursts);
    return 1;
}
