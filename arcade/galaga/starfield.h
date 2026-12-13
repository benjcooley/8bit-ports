/* Common control signals for the upright displays. The star generator
 * has its own clocks and does not modify the game or its random stream. */
static uint16_t star_scroll;
static uint8_t star_speed, star_fraction;

static void reset_stars(void)
{
    star_scroll = 0u;
    star_speed = star_fraction = 0u;
}

/* Main $0245..0264 sends two independent bank selectors to $a003/4.
 * Only one selector changes at each eight-tick boundary. */
static uint8_t star_banks(void)
{
    uint8_t phase = (galaga_clock.frame >> 3) & 3u;
    return phase ^ (phase >> 1);
}

/* Main $036a, $1d7c and $2c52. The opening field drifts by one dot.
 * Start resets the generator, then spawning the fighter enables a ramp
 * in sixty-fourths of a dot per frame. Both axes turn with the monitor. */
static void advance_stars(void)
{
    uint8_t step = 1u;
    if (galaga_front.mode == GALAGA_PLAYING) {
        uint8_t stage = galaga_start.player_one[GALAGA_STAGE_NUMBER];
        uint8_t target;
        if (!galaga_start.credit_flag) {
            reset_stars();
            return;
        }
        if (stage > 16u) stage = 16u;
        target = 64u + ((stage << 2) & 0x70u);
        if (star_speed < target) ++star_speed;
        star_fraction += star_speed;
        step = star_fraction >> 6;
        star_fraction &= 63u;
    }
    star_scroll += step;
    if (star_scroll >= 320u) star_scroll -= 320u;
}
