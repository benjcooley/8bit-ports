/* Execute the sub CPU clock update followed by main IRQ task 23. The
 * routines have disjoint code addresses and share $92a0..$92af. Swap
 * only the clock instructions into the oracle and restore main afterward. */
static void reference_tick(void)
{
    display_run(0x051fu, 0x053au);
    z80_call(&cpu, 0x1dd8u);
    galaga_tick_timers();
    assert(cpu.memory[0x92a0] == galaga_clock.frame);
    assert(cpu.memory[0x92a1] == galaga_clock.half_seconds);
    assert(cpu.memory[0x92a2] == galaga_clock.timer_phase);
    assert(cpu.memory[0x92ac] == galaga_clock.wave_delay);
    assert(cpu.memory[0x92ad] == galaga_clock.capture_delay);
    assert(cpu.memory[0x92ae] == galaga_start.stage_delay);
    assert(cpu.memory[0x92af] == galaga_start.delay);
}

static void timer_vector(void)
{
    assert(fwrite(cpu.memory + 0x92a0u, 1, 3, stdout) == 3);
    assert(fwrite(cpu.memory + 0x92acu, 1, 4, stdout) == 4);
}

static void test_timers(const uint8_t *sub)
{
    uint8_t saved[0x053a - 0x051f];
    unsigned frame, phase;
    memcpy(saved, cpu.memory + 0x051f, sizeof saved);
    memcpy(cpu.memory + 0x051f, sub + 0x051f, sizeof saved);

    /* Cross every frame with every state of the divider. Vary the
     * counters independently of the frame to cover all byte values
     * on a pulse, including a zero alongside active counters. */
    for (frame = 0u; frame < 256u; ++frame) {
        for (phase = 0u; phase < 256u; ++phase) {
            cpu.memory[0x92a0] = galaga_clock.frame = (uint8_t)frame;
            cpu.memory[0x92a1] = galaga_clock.half_seconds = (uint8_t)(phase ^ 0x83u);
            cpu.memory[0x92a2] = galaga_clock.timer_phase = (uint8_t)phase;
            cpu.memory[0x92ac] = galaga_clock.wave_delay = (uint8_t)phase;
            cpu.memory[0x92ad] = galaga_clock.capture_delay = (uint8_t)(255u - phase);
            cpu.memory[0x92ae] = galaga_start.stage_delay = (uint8_t)(phase + 1u);
            cpu.memory[0x92af] = galaga_start.delay = (uint8_t)(phase - 1u);
            timer_vector();
            reference_tick();
            timer_vector();
        }
    }

    /* From a cleared divider the eighth pulse coincides with frame
     * wrap. A newly loaded stage timer shares the existing divider. */
    memset(&galaga_clock, 0, sizeof galaga_clock);
    memset(cpu.memory + 0x92a0, 0, 16);
    cpu.memory[0x92af] = galaga_start.delay = 8u;
    galaga_start.stage_delay = 0u;
    for (frame = 1; frame <= 256; ++frame) {
        reference_tick();
        assert((galaga_start.delay == 0u) == (frame == 256u));
    }
    cpu.memory[0x92ae] = galaga_start.stage_delay = 3u;
    for (; frame <= 352; ++frame) {
        reference_tick();
        assert((galaga_start.stage_delay == 0u) == (frame == 352u));
    }
    memcpy(cpu.memory + 0x051f, saved, sizeof saved);
    fprintf(stderr, "Both Z80 clocks match for 65536 frame/phase cases and 352 consecutive ticks\n");
}
