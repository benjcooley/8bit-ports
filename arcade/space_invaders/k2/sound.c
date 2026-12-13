/* Trigger effects on the game clock. Timer 0 owns sample playback.
 * Each command fits in one byte so the timer can safely interrupt a write.
 * The saucer tone and its hit sound have independent release edges. */
enum {
    TIMER_CTRL = 0xd650, TIMER_MATCH = 0xd654, TIMER_LIMIT = 0xd655,
    IRQ_MASK = 0xd66c, PSG_BOTH = 0xd608,
    CURSOR = 0x18, COMMAND = 0x34, BIAS = 0x3c, PUBLISH = 0x3e, HOLD = 0x3f,
    FIRE_VOICE = 0, HIT_VOICE, BLAST_VOICE, STEP_VOICE, SAUCER_VOICE, FALL_VOICE, BONUS_VOICE,
    FIRE_CUE = 1, HIT_CUE, BLAST_CUE, STEP_CUE, FLYBY_CUE = 8,
    FALL_CUE, BONUS_CUE, STOP_CUE
};

static void setup_sound(void)
{
    BYTE_AT(PSG_BOTH) = 0x9fu;
    BYTE_AT(PSG_BOTH) = 0xbfu;
    BYTE_AT(PSG_BOTH) = 0xdfu;
    BYTE_AT(PSG_BOTH) = 0xffu;
    BYTE_AT(TIMER_CTRL) = 2u;
    WORD_AT(TIMER_LIMIT) = 3200u;
    BYTE_AT(TIMER_LIMIT + 2u) = 0u;
    BYTE_AT(TIMER_MATCH) = 1u;
    BYTE_AT(PENDING) = 0x10u;
}

static void sound_reset(void)
{
    uint8_t i;
    /* Warm reset may interrupt an active cue. Clear private playback
     * state before accepting a new timer edge, without changing the DAC
     * midpoint of a running mixer. Cold boot slews it up only once. */
    BYTE_AT(IRQ_MASK) = 0xffu;
    for (i = CURSOR; i <= HOLD; ++i) BYTE_AT(i) = 0u;
    BYTE_AT(PENDING) = 0x10u;
    BYTE_AT(IRQ_MASK) = 0xefu;
}

static void sound_event(uint8_t event, uint8_t value)
{
    if (event == INV_SHOT) BYTE_AT(COMMAND + FIRE_VOICE) = FIRE_CUE;
    if (event == INV_HIT) {
        if (value == 2u) BYTE_AT(COMMAND + FALL_VOICE) = FALL_CUE;
        else if (value) BYTE_AT(COMMAND + HIT_VOICE) = HIT_CUE;
        else BYTE_AT(COMMAND + BLAST_VOICE) = BLAST_CUE;
    }
    if (event == INV_STEP) BYTE_AT(COMMAND + STEP_VOICE) = STEP_CUE + value;
    if (event == INV_SAUCER) BYTE_AT(COMMAND + SAUCER_VOICE) = value ? FLYBY_CUE : STOP_CUE;
    if (event == INV_BONUS) BYTE_AT(COMMAND + BONUS_VOICE) = BONUS_CUE;
    BYTE_AT(PUBLISH) = 1u;
    BYTE_AT(TIMER_CTRL) = 9u;
}
