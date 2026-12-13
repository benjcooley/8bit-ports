/* No live window or input devices are needed. */
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "Preview check failed on line %d: %s\n", __LINE__, #expr); return 0; \
} } while (0)

/* Check the renderer in the opposite direction. Walk the encoded
 * sprite strips in ROM order and locate each pixel in the rotated
 * output, including the carry from Y=255 and both size flags. */
static int check_objects(void)
{
    reset();
    galaga_prompt.position[0] = 17;
    galaga_prompt.code_color[1] = 9;
    for (unsigned flags = 0; flags < 16; ++flags) {
        unsigned width = flags & 8 ? 32 : 16;
        unsigned height = flags & 4 ? 32 : 16;
        galaga_prompt.attributes[0] = flags;
        for (unsigned code = 0; code < 128; ++code) {
            unsigned y = 255 + (code & 1);
            galaga_prompt.code_color[0] = code;
            galaga_prompt.position[1] = (uint8_t)y;
            galaga_prompt.attributes[1] = y >> 8;
            for (unsigned i = 0; i < 32; ++i)
                memset(pixels[y - 40 + i], 0, 32 * sizeof pixels[0][0]);
            draw_objects();
            for (unsigned sx = 0; sx < height; ++sx) {
                for (unsigned sy = 0; sy < width; ++sy) {
                    unsigned part = code + sx / 16 + 2 * (sy / 16);
                    unsigned offset = (sy % 16) / 8 * 32 + (sx % 16) / 4 * 8 + sy % 8;
                    unsigned strip = sprites[part % 128][offset];
                    unsigned bit = 0x08 >> (sx % 4);
                    unsigned color = !!(strip & bit) + 2 * !!(strip & (16 * bit));
                    unsigned column = flags & 2 ? sy : width - sy - 1;
                    unsigned line = flags & 1 ? height - sx - 1 : sx;
                    CHECK(pixels[y - 40 + line][column] == object_colors[36 + color]);
                }
            }
        }
    }
    /* A partially visible fighter at each corner exercises clipping. */
    galaga_prompt.attributes[0] = 0;
    galaga_prompt.code_color[0] = 6;
    for (int corner = 0; corner < 4; ++corner) {
        int x = corner & 1 ? WIDTH - 8 : -8;
        int y = corner & 2 ? HEIGHT - 8 : -8;
        galaga_prompt.position[0] = x + 17;
        galaga_prompt.position[1] = (uint8_t)(y + 40);
        galaga_prompt.attributes[1] = (y + 40) >> 8;
        memset(pixels, 0, sizeof pixels);
        draw_objects();
        unsigned count = 0;
        for (int v = 0; v < HEIGHT; ++v)
            for (int u = 0; u < WIDTH; ++u)
                if (pixels[v][u]) {
                    CHECK(u >= x && u < x + 16 && v >= y && v < y + 16);
                    ++count;
                }
        CHECK(count);
    }
    return 1;
}

/* Continue from the first stage heading using only keyboard actions.
 * Steer on the ready screen, then test the fire edge, a blocked third
 * shot, passage through Y=255 and eventual reuse of the first slot. */
static int check_flight(void)
{
    uint8_t keys[SDL_NUM_SCANCODES] = {0};
    const uint8_t *position = galaga_prompt.position;
    for (int i = 0; galaga_session.phase != GALAGA_READY; ++i) {
        CHECK(i < 200);
        tick(0);
    }
    CHECK(capture("ready.bmp"));
    CHECK(position[GALAGA_FIGHTER] == 122 && pixels[257][112] == object_colors[39]);
    keys[SDL_SCANCODE_LEFT] = keys[SDL_SCANCODE_SPACE] = 1;
    for (int i = 0; i < 4; ++i) tick(actions(keys));
    CHECK(position[GALAGA_FIGHTER] == 116 && !position[GALAGA_FIRST_SHOT]);
    keys[SDL_SCANCODE_LEFT] = 0;
    for (int i = 0; galaga_session.phase != GALAGA_FLYING; ++i) {
        CHECK(i < 200);
        tick(actions(keys));
    }
    tick(actions(keys));
    CHECK(!position[GALAGA_FIRST_SHOT]);
    keys[SDL_SCANCODE_SPACE] = 0;
    tick(actions(keys));
    keys[SDL_SCANCODE_SPACE] = 1;
    tick(actions(keys));
    CHECK(position[GALAGA_FIRST_SHOT] == 116);
    keys[SDL_SCANCODE_RIGHT] = 1;
    for (int i = 0; i < 12; ++i) tick(actions(keys));
    CHECK(position[GALAGA_FIGHTER] == 134 && !position[GALAGA_SECOND_SHOT]);
    CHECK(position[GALAGA_FIRST_SHOT + 1] == 225);
    CHECK(!(galaga_prompt.attributes[GALAGA_FIRST_SHOT + 1] & 1));
    keys[SDL_SCANCODE_RIGHT] = keys[SDL_SCANCODE_SPACE] = 0;
    tick(actions(keys));
    keys[SDL_SCANCODE_SPACE] = 1;
    tick(actions(keys));
    CHECK(position[GALAGA_SECOND_SHOT] == 134);
    tick(0);
    for (int i = 0; i < 8; ++i) tick(actions(keys));
    render_frame(actions(keys));
    /* The live display still shows both shots six pixels below their
     * current positions. A diagnostic capture reads the updated slots. */
    CHECK(pixels[123][106] == object_colors[38]);
    CHECK(pixels[207][124] == object_colors[38]);
    CHECK(pixels[117][106] != object_colors[38]);
    CHECK(galaga_start.player_one_tail[GALAGA_SHOTS_FIRED] == 2);
    CHECK(capture("playing.bmp"));
    /* Both shots are upright. Their first lit pixels are four rows
     * below the object origin, seven pixels from its left edge. */
    CHECK(pixels[117][106] == object_colors[38]);
    CHECK(pixels[201][124] == object_colors[38]);
    for (int i = 0; i < 36; ++i) tick(actions(keys));
    CHECK(!position[GALAGA_FIRST_SHOT] && !position[GALAGA_SECOND_SHOT]);
    tick(0);
    tick(actions(keys));
    CHECK(position[GALAGA_FIRST_SHOT] == 134);
    CHECK(galaga_start.player_one_tail[GALAGA_SHOTS_FIRED] == 3);
    return 1;
}

/* Use the same controls as a player. Wait for all forty enemies to land
 * so the result is independent of bonuses for hitting moving targets. */
static int check_clear(void)
{
    for (unsigned f = 0; f < 6000 && galaga_swarm.alive; ++f) {
        uint8_t input = 0;
        for (unsigned slot = 8; slot < 96; slot += 2) {
            if (galaga_prompt.enabled[slot] != 1) continue;
            int dx = galaga_prompt.position[slot] - galaga_prompt.position[GALAGA_FIGHTER];
            if (dx < -1) input = EB_ACTION_LEFT;
            else if (dx > 1) input = EB_ACTION_RIGHT;
            else if (!(f & 1)) input = EB_ACTION_PRIMARY;
            break;
        }
        tick(input);
    }
    for (int i = 0; i < 60; ++i) tick(0);
    CHECK(!galaga_swarm.alive);
    for (unsigned slot = 8; slot < 96; slot += 2) {
        CHECK(galaga_prompt.enabled[slot] == 0x80);
        CHECK(!galaga_prompt.position[slot]);
    }
    /* Twenty bees, sixteen butterflies, four armored bosses. */
    CHECK(galaga_start.player_one_tail[GALAGA_SHOTS_HIT] == 44);
    CHECK(galaga_video[0x3fb] == 2 && galaga_video[0x3fa] == 8 &&
          galaga_video[0x3f9] == 8 && galaga_video[0x3f8] == 0);
    CHECK(wave_cleared());
    CHECK(capture("cleared.bmp"));
    return 1;
}

/* Observe a whole opening twice. Leave the first formation intact and
 * sweep the second with live input. Never place an enemy by hand here. */
static int check_waves(int firing)
{
    int blast = 0;
    reset();
    key_down(SDLK_5);
    key_down(SDLK_1);
    for (unsigned f = 1; f <= 1800; ++f) {
        uint8_t input = 0;
        if (firing) {
            input = (f / 96) & 1 ? EB_ACTION_LEFT : EB_ACTION_RIGHT;
            if (!(f % 5)) input |= EB_ACTION_PRIMARY;
        }
        tick(input);
        CHECK(!wave_cleared());
        if (!firing) {
            if (f == 514) CHECK(capture("entry.bmp"));
            if (f == 904) CHECK(capture("side.bmp"));
            if (f == 1600) CHECK(capture("formation.bmp"));
        } else if (!blast) {
            for (unsigned slot = 8; slot < 96; slot += 2) {
                if (galaga_prompt.enabled[slot] == 4 &&
                    galaga_prompt.code_color[slot] == 0x44) {
                    CHECK(capture("hit.bmp"));
                    blast = 1;
                    break;
                }
            }
        }
    }
    CHECK(galaga_start.player_one[GALAGA_FORMED] && galaga_swarm.pulsing);
    CHECK(!galaga_flying && galaga_start.player_one[GALAGA_GROUP_NUMBER] == 5);
    if (firing) {
        CHECK(blast && galaga_start.player_one_tail[GALAGA_SHOTS_HIT]);
        CHECK(galaga_swarm.alive < 40 && galaga_video[0x3fa] != 0x24);
        CHECK(capture("score.bmp"));
    } else CHECK(galaga_swarm.alive == 40);
    return 1;
}

static int check(void)
{
    uint8_t visited[1024] = {0};
    for (unsigned y = 0; y < ROWS; ++y) {
        for (unsigned x = 0; x < COLUMNS; ++x) {
            unsigned index = cell(x, y);
            CHECK(index < 1024 && !visited[index]);
            visited[index] = 1;
        }
    }
    CHECK(cell(2, 0) == 0x3db && cell(2, 1) == 0x3fb);
    CHECK(cell(0, 2) == 0x3a0 && cell(27, 33) == 0x5f);
    CHECK(cell(27, 34) == 2 && cell(27, 35) == 34);
    CHECK(object_colors[36] == 0 && object_colors[37] == 0xffff0000u);
    CHECK(object_colors[39] == 0xffdedeffu && tile_colors[0] == 0);

    CHECK(check_objects());
    uint8_t keys[SDL_NUM_SCANCODES] = {0};
    for (unsigned bits = 0; bits < 8; ++bits) {
        keys[SDL_SCANCODE_LEFT] = bits & 1;
        keys[SDL_SCANCODE_RIGHT] = bits & 2;
        keys[SDL_SCANCODE_SPACE] = bits & 4;
        CHECK(actions(keys) == ((bits & 1) * EB_ACTION_LEFT |
                                ((bits >> 1) & 1) * EB_ACTION_RIGHT |
                                (bits >> 2) * EB_ACTION_PRIMARY));
    }

    memset(keys, 0, sizeof keys);
    pad_button(SDL_CONTROLLER_BUTTON_DPAD_LEFT, 1);
    pad_button(SDL_CONTROLLER_BUTTON_X, 1);
    pad_button(SDL_CONTROLLER_BUTTON_X, 0);
    CHECK(actions(keys) == (EB_ACTION_LEFT | EB_ACTION_PRIMARY));
    CHECK(actions(keys) == EB_ACTION_LEFT);
    pad_button(SDL_CONTROLLER_BUTTON_DPAD_LEFT, 0);
    pad_button(SDL_CONTROLLER_BUTTON_DPAD_RIGHT, 1);
    CHECK(actions(keys) == EB_ACTION_RIGHT);
    pad_button(SDL_CONTROLLER_BUTTON_DPAD_RIGHT, 0);
    CHECK(!actions(keys));

    for (int players = 1; players <= 2; ++players) {
        key_down(SDLK_r);
        tick(0);
        CHECK(!credits && !queued && galaga_front.mode == GALAGA_ATTRACT);
        CHECK(capture("zero-credits.bmp"));
        if (players == 2) {
            for (int frame = 2; frame <= 330; ++frame) {
                if (frame == 65) {
                    /* The first letter appears on this tick. Foreground
                     * RAM is read after the update, unlike the sprites. */
                    render_frame(0);
                    unsigned lit = 0;
                    for (unsigned row = 32; row < 40; ++row)
                        for (unsigned col = 88; col < 96; ++col)
                            if (pixels[row][col] != 0xff000000u) ++lit;
                    CHECK(lit);
                } else tick(0);
                CHECK(galaga_video[0x242] == (frame > 64 ? 16 : 0x24));  /* GALAGA */
                CHECK(galaga_video[0x2a5] == (frame > 128 ? 0x26 : 0x24)); /* SCORE */
                CHECK(galaga_video[0x228] == (frame > 192 ? 5 : 0x24));
                CHECK(galaga_video[0x22a] == (frame > 256 ? 8 : 0x24));
                CHECK(galaga_prompt.position[8] == (frame > 192 ? 68 : 0));
                CHECK(galaga_prompt.position[10] == (frame > 256 ? 68 : 0));
                CHECK(galaga_prompt.position[12] == (frame > 320 ? 124 : 0));
            }
            CHECK(!credits && galaga_front.mode == GALAGA_ATTRACT);
            CHECK(capture("score-card.bmp"));
        }
        key_down(SDLK_5);
        key_down(SDLK_2); /* one credit cannot start a pair */
        tick(0);
        tick(0);
        CHECK(credits == 1 && galaga_front.mode == GALAGA_WAIT_START);
        CHECK(capture("prompt.bmp"));
        /* All three bonus fighters have a white nose at the top center
         * and red wing tips. Check against the actual translated prompt. */
        for (int row = 0; row < 3; ++row) {
            int y = 132 + row * 24;
            CHECK(pixels[y][15] == object_colors[39]);
            CHECK(pixels[y + 8][8] == object_colors[37]);
        }
        if (players == 2) {
            key_down(SDLK_c);
            tick(0);
            CHECK(credits == 2 && galaga_front.mode == GALAGA_WAIT_START);
        }
        key_down(players == 1 ? SDLK_1 : SDLK_2);
        tick(0);
        CHECK(!credits && galaga_front.mode == GALAGA_PLAYING);
        CHECK(galaga_front.two_player == players - 1);
        CHECK(capture(players == 1 ? "solo.bmp" : "pair.bmp"));
        unsigned frames = 0;
        while (!galaga_start.player_one[GALAGA_STAGE_NUMBER] && frames++ < 600) tick(0);
        CHECK(galaga_start.player_one[GALAGA_STAGE_NUMBER] == 1);
        CHECK(capture("stage.bmp"));
        CHECK(check_flight());
    }
    for (int players = 1; players <= 2; ++players) {
        key_down(SDLK_r);
        for (int i = 0; i < players; ++i) {
            pad_button(SDL_CONTROLLER_BUTTON_BACK, 1);
            pad_button(SDL_CONTROLLER_BUTTON_BACK, 0);
        }
        unsigned start = players == 1 ? SDL_CONTROLLER_BUTTON_START : SDL_CONTROLLER_BUTTON_Y;
        pad_button(start, 1);
        pad_button(start, 0);
        for (int i = 0; i <= players; ++i) tick(actions(keys));
        CHECK(!credits && galaga_front.mode == GALAGA_PLAYING);
        CHECK(galaga_front.two_player == players - 1);
    }

    key_down(SDLK_r);
    for (int i = 0; i < 99; ++i) {
        key_down(SDLK_5);
        tick(0);
        CHECK(galaga_front.last_credits == ((i + 1) / 10) * 16 + (i + 1) % 10);
    }
    key_down(SDLK_c);
    tick(0);
    CHECK(credits == 99 && galaga_front.last_credits == 0x99);
    CHECK(check_waves(0));
    CHECK(check_clear());
    CHECK(check_waves(1));
    puts("Preview passed 1,008 visible cells, 2,048 sprite cases, bonus fighters, 8 action masks, 0–99 credits, both starts, steering, firing, five entry groups and clearing 40 enemies for 2,880 points.");
    return 1;
}
