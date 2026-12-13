/* Host probes for the otherwise private C routines. The first fields of
 * asteroid_t are words followed by bytes. Export their offsets so that a
 * layout change does not silently change the test's native RAM addresses. */
#include <stddef.h>
#include "../asteroids_arcade.c"

const uint8_t probe_fields[] = {
    offsetof(asteroid_t, seed), offsetof(asteroid_t, tick),
    offsetof(asteroid_t, angle), offsetof(asteroid_t, vx_fraction),
    offsetof(asteroid_t, vy_fraction), offsetof(asteroid_t, wave_size),
    offsetof(asteroid_t, rocks), offsetof(asteroid_t, beat_period),
    offsetof(asteroid_t, warp), offsetof(asteroid_t, respawn),
    SHIP, AST_LEFT, AST_RIGHT, AST_THRUST
};

uint8_t probe_asteroid_random(void) { return asteroid_random(); }
uint8_t probe_asteroid_sine(uint8_t angle) { return (uint8_t)asteroid_sine(angle); }
uint8_t probe_rock_speed(uint8_t speed) { return (uint8_t)rock_speed((int8_t)speed); }
void probe_ship_controls(uint8_t buttons) { ship_controls(buttons); }
void probe_launch_wave(void) { launch_wave(); }
void probe_hyperspace(void) { hyperspace(); }
