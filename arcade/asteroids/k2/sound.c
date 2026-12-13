/* Include after the portable core and its eight event latches. The K2
 * mixes both PSGs into mono on reset. Each chip has three square waves
 * and a noise generator which can take its clock from the third wave.
 * Tone 0 carries the siren on both chips until a saucer shot borrows the left one. Tone 1 carries the extra ship
 * on the left and the shot on the right. Tone 2 clocks noise silently. */
enum { PSG_LEFT = 0xd600, PSG_BOTH = 0xd608, PSG_RIGHT = 0xd610 };

/* The event binding splits ship and rock blasts into separate latches. */
enum {
    THRUST_GATE, FIRE_TRIGGER, ROCK_BLAST, SHIP_BLAST,
    BONUS_TRIGGER, BEAT_GATE, SAUCER_GATE, ENEMY_TRIGGER
};

static uint8_t shot_halves, enemy_halves, bonus_ticks, ship_ticks, rock_ticks, rock_clock;
static uint8_t bass_gate, siren_gate, small_saucer, half_pending;
static uint16_t sweep_phase;

/* Nearest 2 dB attenuation for a linear fade. Level 15 closes the gate. */
static const uint8_t fade[33] = {
    15, 14, 12, 10, 9, 8, 7, 7, 6, 6, 5, 5, 4, 4, 4, 3,
    3, 3, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0
};

static void k2_sound_mute(void)
{
    half_pending = 0u;
    BYTE_AT(PSG_BOTH) = 0x9fu;
    BYTE_AT(PSG_BOTH) = 0xbfu;
    BYTE_AT(PSG_BOTH) = 0xdfu;
    BYTE_AT(PSG_BOTH) = 0xffu;
}

static void k2_sound_reset(void)
{
    uint8_t i;
    k2_sound_mute();
    for (i = 0u; i <= ENEMY_TRIGGER; ++i) ast_audio_events[i] = 0u;
    shot_halves = enemy_halves = bonus_ticks = ship_ticks = rock_ticks = rock_clock = 0u;
    bass_gate = siren_gate = 0u;
    sweep_phase = 0u;
    small_saucer = 1u;
    BYTE_AT(PSG_BOTH) = 0xe7u; /* White noise clocked by tone 2. */
    BYTE_AT(PSG_LEFT) = 0xa5u; /* Extra ship, 3 kHz at divider 37. */
    BYTE_AT(PSG_LEFT) = 2u;
}

/* The 10-bit tone dividers cannot reach the two bass notes directly.
 * Recirculate a single bit in the 15-bit noise register. The clocks are
 * 3579500 / (32 * 15 * divider), giving 81.95 and 87.73 Hz. Only write
 * the noise control at an edge, since it restarts the pulse train.
 * The game cuts the beat on death, freeing this voice for ship breakup. */
static void bass_and_ship(void)
{
    uint8_t gate = ast_audio_events[BEAT_GATE];
    if (gate != bass_gate) {
        bass_gate = gate;
        if (gate) {
            BYTE_AT(PSG_LEFT) = gate == 1u ? 0xcbu : 0xc5u;
            BYTE_AT(PSG_LEFT) = 5u;
            BYTE_AT(PSG_LEFT) = 0xe3u;
        } else {
            BYTE_AT(PSG_LEFT) = 0xe7u;
        }
    }
    if (ast_audio_events[SHIP_BLAST]) {
        ship_ticks = 63u;
        BYTE_AT(PSG_LEFT) = 0xc0u;
        BYTE_AT(PSG_LEFT) = 7u; /* 1 kHz noise */
    }
    if (gate) BYTE_AT(PSG_LEFT) = 0xf0u;
    else BYTE_AT(PSG_LEFT) = 0xf0u | fade[(ship_ticks + 1u) >> 1];
    if (ship_ticks) --ship_ticks;
}

/* Give a new rock blast priority over the quieter engine. As the blast
 * decays below the engine level, bring the thrust rumble back in. */
static void rock_and_engine(void)
{
    uint8_t size = ast_audio_events[ROCK_BLAST];
    uint8_t clock;
    uint8_t level;
    if (size) {
        rock_ticks = 63u;
        /* Small, medium and large fragments use 6, 3 and 1.5 kHz. */
        rock_clock = size == 1u ? 19u : (size == 2u ? 37u : 75u);
    }
    level = fade[(rock_ticks + 1u) >> 1];
    clock = rock_clock;
    if (ast_audio_events[THRUST_GATE] && level >= 7u) {
        clock = 238u; /* 470 Hz */
        level = 7u;
    }
    if (level != 15u) {
        BYTE_AT(PSG_RIGHT) = 0xc0u | (clock & 15u);
        BYTE_AT(PSG_RIGHT) = clock >> 4;
    }
    BYTE_AT(PSG_RIGHT) = 0xf0u | level;
    if (rock_ticks) --rock_ticks;
}

/* Tone divider = round(3579500 / (32 * Hz)). Sample the falling
 * 1050..150 Hz shot at the midpoints of its 32 half frames. */
static const uint16_t shot_divider[32] = {
    682, 582, 508, 450, 404, 367, 336, 310, 288, 268, 251, 236, 223, 211, 201, 191,
    182, 174, 167, 160, 154, 148, 143, 138, 133, 129, 125, 121, 118, 114, 111, 108
};

/* Independent 830..260 Hz sweep for the saucer projectile. */
static const uint16_t enemy_divider[32] = {
    416, 390, 367, 347, 329, 312, 298, 284,
    272, 261, 250, 241, 232, 224, 216, 209,
    202, 196, 190, 184, 179, 174, 169, 165,
    161, 157, 153, 149, 146, 142, 139, 136
};

/* Two 920 Hz triangle sweeps in 60 equal steps, starting at 500 Hz
 * for a large saucer and 750 Hz for a small one. */
static const uint8_t siren_divider[122] = {
    224, 217, 211, 205, 199, 194, 189, 184, 180, 175, 171, 167, 164, 160, 157, 153,
    150, 147, 144, 141, 139, 136, 134, 131, 129, 127, 124, 122, 120, 118, 117, 115,
    113, 111, 110, 108, 106, 105, 103, 102, 100, 99, 98, 96, 95, 94, 93, 92,
    91, 89, 88, 87, 86, 85, 84, 83, 82, 81, 81, 80, 79,
    149, 146, 143, 141, 138, 135, 133, 130, 128, 126, 124, 122, 120, 118, 116, 114,
    112, 111, 109, 107, 106, 104, 103, 101, 100, 99, 97, 96, 95, 94, 92, 91,
    90, 89, 88, 87, 86, 85, 84, 83, 82, 81, 80, 79, 79, 78, 77, 76,
    75, 75, 74, 73, 72, 72, 71, 70, 70, 69, 68, 68, 67
};

/* The modulation clock runs even between appearances. At 120 Hz
 * advancing 23 or 33 units of a 480-unit turn gives 5.75 or 8.25 Hz. */
static void advance_pitch(void)
{
    if (shot_halves) --shot_halves;
    if (enemy_halves) --enemy_halves;
    sweep_phase += small_saucer ? 33u : 23u;
    if (sweep_phase >= 480u) sweep_phase -= 480u;
}

static void update_pitch(void)
{
    if (shot_halves) {
        uint16_t period = shot_divider[shot_halves - 1u];
        BYTE_AT(PSG_RIGHT) = 0xa0u | (period & 15u);
        BYTE_AT(PSG_RIGHT) = period >> 4;
        BYTE_AT(PSG_RIGHT) = 0xb0u | fade[shot_halves];
    } else BYTE_AT(PSG_RIGHT) = 0xbfu;

    if (siren_gate) {
        uint16_t ramp = sweep_phase;
        uint8_t step;
        uint8_t divider;
        if (ramp > 240u) ramp = 480u - ramp;
        step = (ramp + 2u) >> 2;
        if (small_saucer) step += 61u;
        divider = siren_divider[step];
        if (enemy_halves) {
            BYTE_AT(PSG_RIGHT) = 0x80u | (divider & 15u);
            BYTE_AT(PSG_RIGHT) = divider >> 4;
            BYTE_AT(PSG_RIGHT) = 0x94u;
        } else {
            BYTE_AT(PSG_BOTH) = 0x80u | (divider & 15u);
            BYTE_AT(PSG_BOTH) = divider >> 4;
            BYTE_AT(PSG_BOTH) = 0x96u;
        }
    } else if (enemy_halves) BYTE_AT(PSG_RIGHT) = 0x9fu;
    else BYTE_AT(PSG_BOTH) = 0x9fu;
    if (enemy_halves) {
        uint16_t period = enemy_divider[enemy_halves - 1u];
        BYTE_AT(PSG_LEFT) = 0x80u | (period & 15u);
        BYTE_AT(PSG_LEFT) = period >> 4;
        BYTE_AT(PSG_LEFT) = 0x90u | fade[enemy_halves];
    }
    advance_pitch();
}

static void k2_sound_half(void)
{
    if (!half_pending) return;
    half_pending = 0u;
    update_pitch();
}

static void k2_sound_tick(void)
{
    uint8_t i;
    /* A busy display update can leave no time for the second pitch
     * write. Keep the shot and siren clocks tied to game ticks. */
    if (half_pending) advance_pitch();
    bass_and_ship();
    rock_and_engine();
    if (ast_audio_events[ENEMY_TRIGGER]) enemy_halves = 32u;
    if (ast_audio_events[FIRE_TRIGGER]) shot_halves = 32u;
    if (ast_audio_events[BONUS_TRIGGER]) bonus_ticks = 88u;
    if (bonus_ticks) --bonus_ticks;
    BYTE_AT(PSG_LEFT) = (bonus_ticks & 4u) ? 0xb3u : 0xbfu;
    siren_gate = ast_audio_events[SAUCER_GATE];
    if (siren_gate) small_saucer = siren_gate == 1u;
    update_pitch();
    half_pending = 1u;

    /* Only the heartbeat stays asserted until the core releases it. */
    for (i = 0u; i < BEAT_GATE; ++i) ast_audio_events[i] = 0u;
    ast_audio_events[SAUCER_GATE] = 0u;
    ast_audio_events[ENEMY_TRIGGER] = 0u;
}
