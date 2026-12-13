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

/* Record a desktop route once. Neither replay can change the inputs
 * based on its own target positions after recording. */
static void record_tick(uint8_t action)
{
    tick(action);
    putchar(action == EB_ACTION_LEFT ? 'L' : action == EB_ACTION_RIGHT ? 'R' :
            action == EB_ACTION_PRIMARY ? 'F' : '.');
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
        } else if (!strcmp(command, "turns")) {
            for (unsigned frame = 4; frame <= 7520; ++frame) {
                record_tick(turn_action(frame));
                if (frame == 2944 && (galaga_front.active_player || !galaga_start.player_one[GALAGA_CAPTURE_ACTIVE])) return 1;
                if (frame == 3680 && (!galaga_front.active_player || !galaga_swarm.entry)) return 1;
                if (frame == 5184 && (galaga_front.active_player || galaga_prompt.enabled[2] != 1u)) return 1;
                if (frame == 6272 && (!galaga_front.active_player || galaga_swarm.alive != 15u)) return 1;
            }
            return galaga_session.phase != GALAGA_INSERT_COIN || fflush(stdout) != 0;
        } else if (!strcmp(command, "clear")) {
            return !check_progression(record_tick, 0) || fflush(stdout) != 0;
        } else {
            return 1;
        }
    }
    return ferror(stdin) || fflush(stdout) != 0;
}
