/* Drive the real SDL preview's input, drawing and mixer without opening a
 * window. The desktop code decodes planes directly from the chip bytes. */
#define SDL_MAIN_HANDLED
#define main desktop_main
#include "../preview/preview.c"
#undef main

static int write_frame(void)
{
    static uint8_t rgb[HEIGHT][WIDTH][3];
    for (unsigned y = 0; y < HEIGHT; ++y) {
        for (unsigned x = 0; x < WIDTH; ++x) {
            uint32_t color = screen[y][x];
            rgb[y][x][0] = (uint8_t)(color >> 16);
            rgb[y][x][1] = (uint8_t)(color >> 8);
            rgb[y][x][2] = (uint8_t)color;
        }
    }
    return fwrite(rgb, sizeof rgb, 1, stdout) == 1;
}

int main(int argc, char **argv)
{
    uint8_t keys[SDL_NUM_SCANCODES] = {0};
    uint8_t pad[SDL_CONTROLLER_BUTTON_MAX] = {0};
    int16_t samples[AUDIO_FRAME];
    FILE *pcm = argc == 2 ? fopen(argv[1], "wb") : NULL;
    if (!pcm || !load_graphics() || !fread(music_data, sizeof music_data, 1, stdin)
        || !fread(sample_data, sizeof sample_data, 1, stdin)) return 1;
    char command[32];
    dk_reset();
    audio_reset();
    while (fgets(command, sizeof command, stdin)) {
        command[strcspn(command, "\n")] = '\0';
        if (command[0] == '+' || command[0] == '-') {
            SDL_Scancode code = SDL_GetScancodeFromName(command + 1);
            if (code == SDL_SCANCODE_UNKNOWN) return 1;
            keys[code] = command[0] == '+';
            if (keys[SDL_SCANCODE_R]) {
                start_delay = start_ticks = start_mask = idle_clocks = 0;
                dk_reset();
                audio_reset();
            }
        } else if (!strcmp(command, "tick")) {
            cabinet_step(keys, pad);
            draw();
            if (!write_frame()) return 1;
            audio_render(samples);
            if (fwrite(samples, sizeof samples, 1, pcm) != 1) return 1;
        } else return 1;
    }
    return fclose(pcm) || fflush(stdout);
}
