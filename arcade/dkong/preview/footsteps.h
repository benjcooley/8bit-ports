/* TKG4-14 CPU board, walk circuit. Only the three-frame switch comes
 * from the game. Both oscillators keep running between footfalls. */
#ifndef DK_PREVIEW_FOOTSTEPS_H
#define DK_PREVIEW_FOOTSTEPS_H

static struct {
    uint8_t pending, gate;
    unsigned modulation;
    double control, timer;
    int discharging;
    double envelope, coupling, output;
} walk;

/* One sample of RC charging. With kOhm and uF, R*C is in ms. The
 * midpoint approximation keeps even the timer error below 0.01%. */
static double walk_charge(double resistance, double capacitance)
{
    return 1.0 / (0.5 + AUDIO_RATE * 0.001 * resistance * capacitance);
}

/* The pair of 4049 inverters (R47/R48/C30) drives pin 12 high for
 * about 40 ms and low for 44 ms. These are nominal intervals at
 * 48 kHz, including the shorter initial charge from power-on. */
static int walk_modulation(void)
{
    unsigned position = walk.modulation;
    if (++walk.modulation == 4046) walk.modulation = 0;
    return position >= 1431 && position < 3355;
}

/* The step switch and the slow oscillator set the 556 control voltage.
 * R45 and R46 feed R44 and the timer's internal 5k/10k divider. The
 * pull-up R36 is in series with R45 only when the switch is active. */
static void walk_control(int active)
{
    double r45 = active ? 11.0 : 10.0;
    double parallel = 12.0 * r45 / (12.0 + r45);
    double source = parallel * ((active ? 5.0 / r45 : 0.0)
                               + (walk_modulation() ? 5.0 / 12.0 : 0.0));
    double feed = parallel + 1.2;
    double resistance = 1.0 / (0.3 + 1.0 / feed);
    double target = resistance * (1.0 + source / feed);
    walk.control += (target - walk.control) * walk_charge(resistance, 3.3);
}

/* C28 charges through R42 + R43 and discharges through R43. Carry
 * the unused fraction of a sample across each threshold crossing.
 * Q6 passes the sound during discharge, so pitch changes also change
 * the fraction of each cycle we hear and hence its volume. */
static int walk_tone(void)
{
    const double rise = walk_charge(47 + 27, 0.033);
    const double fall = walk_charge(27, 0.033);
    double upper = walk.control, lower = upper * 0.5;
    if (upper < 0.25) return 0;
    if (walk.timer >= upper) walk.discharging = 1;
    if (walk.timer <= lower) walk.discharging = 0;
    if (walk.discharging) {
        double delta = walk.timer * fall;
        walk.timer -= delta;
        if (walk.timer < lower) {
            double remaining = (lower - walk.timer) / delta;
            walk.timer = lower + remaining * (5.0 - lower) * rise;
            walk.discharging = 0;
        }
    } else {
        double delta = (5.0 - walk.timer) * rise;
        walk.timer += delta;
        if (walk.timer >= upper) {
            double remaining = (walk.timer - upper) / delta;
            walk.timer = upper - remaining * upper * fall;
            walk.discharging = 1;
        }
    }
    return walk.discharging;
}

/* C25 produces an attack at switch-on and an opposite-polarity tail
 * at switch-off. D5 limits the tail. Q6 shunts R17 through R35. */
static double walk_sample(void)
{
    int active = walk.gate != 0;
    walk_control(active);
    int audible = walk_tone();
    double drive = active ? 5.0 : 0.0;
    double source = active ? 5.7 : 4.7;
    double load = audible ? 10.0 : 10.0 / 11.0;
    double gain = load / (source + load);
    double voltage = (drive - walk.envelope) * gain;
    if (voltage < -0.6) {
        walk.envelope += (drive + 0.6 - walk.envelope) * walk_charge(source, 3.3);
        voltage = -0.6;
    } else {
        walk.envelope += (drive - walk.envelope) * walk_charge(source + load, 3.3);
    }
    /* C23 couples the pulses to the R16/R15 divider. C22 rounds off
     * the sharp edges. Scale volts to the preview's mono mix. */
    if (!audible) voltage = 0;
    walk.coupling += (voltage - walk.coupling) * walk_charge(11.2, 4.7);
    double signal = 0.5 * (voltage - walk.coupling);
    walk.output += (signal - walk.output) * walk_charge(2.8, 0.047);
    return walk.output * 6200.0;
}

#endif
