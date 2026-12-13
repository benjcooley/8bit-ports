/* Headless desktop oracle. Reuse the live keyboard and drawing paths so
 * the target's tile packing and sprite conversion have no role here. */
#define SDL_MAIN_HANDLED
#define main preview_main
#include "../preview/preview.c"
#undef main

static int write_rgb(void)
{
    uint8_t row[WIDTH][3];
    for (unsigned y = 0; y < HEIGHT; ++y) {
        for (unsigned x = 0; x < WIDTH; ++x) {
            uint32_t color = pixels[y][x];
            row[x][0] = (uint8_t)(color >> 16);
            row[x][1] = (uint8_t)(color >> 8);
            row[x][2] = (uint8_t)color;
        }
        if (fwrite(row, sizeof row, 1, stdout) != 1) return 0;
    }
    return 1;
}

/* Record the same steering decisions as preview/check.h check_clear().
 * Only the desktop records the route. Both machines then replay the keys
 * from reset, so a divergence cannot change the rest of the test inputs. */
static int record_clear(void)
{
    if (galaga_swarm.alive != 40 || galaga_flying || !galaga_swarm.pulsing) return 1;
    for (unsigned frame = 0; frame < 6000 && galaga_swarm.alive; ++frame) {
        uint8_t action = 0;
        for (unsigned slot = 8; slot < 96; slot += 2) {
            if (galaga_prompt.enabled[slot] != 1) continue;
            int delta = galaga_prompt.position[slot] - galaga_prompt.position[GALAGA_FIGHTER];
            if (delta < -1) action = EB_ACTION_LEFT;
            else if (delta > 1) action = EB_ACTION_RIGHT;
            else if (!(frame & 1)) action = EB_ACTION_PRIMARY;
            break;
        }
        tick(action);
        putchar(action == EB_ACTION_LEFT ? 'L' : action == EB_ACTION_RIGHT ? 'R' :
                action == EB_ACTION_PRIMARY ? 'F' : '.');
    }
    for (unsigned frame = 0; frame < 60; ++frame) {
        tick(0);
        putchar('.');
    }
    if (!wave_cleared() || galaga_start.player_one_tail[GALAGA_SHOTS_HIT] != 44 ||
        galaga_video[0x3fb] != 2 || galaga_video[0x3fa] != 8 ||
        galaga_video[0x3f9] != 8 || galaga_video[0x3f8] != 0) {
        fprintf(stderr, "Desktop formation clear failed to score 2880 from 44 hits\n");
        return 1;
    }
    return fflush(stdout) != 0;
}

int main(void)
{
    uint8_t keys[SDL_NUM_SCANCODES] = {0};
    char command[32];
    if (!load()) return 1;
    reset();
    while (fgets(command, sizeof command, stdin)) {
        command[strcspn(command, "\n")] = '\0';
        if (command[0] == '+' || command[0] == '-') {
            SDL_Scancode code = SDL_GetScancodeFromName(command + 1);
            if (code == SDL_SCANCODE_UNKNOWN) {
                fprintf(stderr, "Unknown reference key %s\n", command + 1);
                return 1;
            }
            int down = command[0] == '+';
            if (down && !keys[code]) key_down(SDL_GetKeyFromScancode(code));
            keys[code] = (uint8_t)down;
        } else if (!strcmp(command, "tick")) {
            /* The desktop displays pre-update sprites under updated tiles.
             * Its diagnostic capture() redraws sprites one tick too late. */
            render_frame(actions(keys));
        } else if (!strcmp(command, "save")) {
            if (!write_rgb()) return 1;
        } else if (!strcmp(command, "clear")) {
            return record_clear();
        } else {
            return 1;
        }
    }
    return ferror(stdin) || fflush(stdout) != 0;
}
