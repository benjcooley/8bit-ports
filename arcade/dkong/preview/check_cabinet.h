/* Drive the same SDL keyboard and pad bindings as the interactive preview.
 * A tap spans one frame down and one frame up, so Jump supplies a new edge
 * for each letter. No window or controller is needed for the replay. */
static uint8_t test_keys[SDL_NUM_SCANCODES];
static uint8_t test_pad[SDL_CONTROLLER_BUTTON_MAX];

static void tap(uint8_t *button)
{
    *button = 1;
    cabinet_step(test_keys, test_pad);
    *button = 0;
    cabinet_step(test_keys, test_pad);
}

static int wait_for_phase(uint8_t phase, unsigned limit)
{
    while (dk_game.mode == DK_PLAYING && dk_game.phase != phase && limit) {
        cabinet_step(test_keys, test_pad);
        --limit;
    }
    return dk_game.mode == DK_PLAYING && dk_game.phase == phase;
}

/* The player with the higher score signs second. The credits, switches,
 * stationary deaths and turn changes use ordinary inputs. Inject only the
 * two scores at first spawn so that both names qualify in a short run. */
static int check_two_players(void)
{
    insert_credit();
    credit_step(0);
    tap(&test_pad[SDL_CONTROLLER_BUTTON_BACK]);
    for (int i = 0; i < CREDIT_FRAMES; ++i) credit_step(0);
    if (dk_game.mode != DK_WAIT_START || dk_game.credits != 2 || start_delay) return 0;

    /* A short press on the exact redraw tick must reach the next one. */
    while ((dk_game.frame & 7) != 1) credit_step(0);
    tap(&test_keys[SDL_SCANCODE_2]);
    if (!dk_game.two_player || dk_game.credits || dk_game.mode != DK_PLAYING) return 0;
    for (unsigned turn = 0; turn < 6; ++turn) {
        unsigned player = turn & 1;
        if (!wait_for_phase(6, 900) || dk_game.turn != player ||
            dk_game.active.lives != 3 - turn / 2) return 0;
        if (turn == 1 && !capture("player-two.bmp")) return 0;
        if (!wait_for_phase(PLAY, 1200)) return 0;
        if (turn == 0) {
            dk_game.score[0] = 0x006200u;
            tap(&test_keys[SDL_SCANCODE_5]); /* bank one credit for the replay */
        }
        if (turn == 1) dk_game.score[1] = 0x006500u;
        if (!wait_for_phase(DEATH, 300) || !wait_for_phase(TURN_END + player, 300)) return 0;
        if (turn >= 4) {
            if (!wait_for_phase(GAME_OVER + player, 1)) return 0;
            if (turn == 5 && !capture("game-over-two.bmp")) return 0;
        }
    }

    if (!wait_for_phase(NAME_ENTRY, 200) || dk_game.turn != 0) return 0;
    play_step(0);
    tap(&test_keys[SDL_SCANCODE_RIGHT]);   /* B */
    tap(&test_keys[SDL_SCANCODE_SPACE]);
    if (dk_tiles[0x1e8] != 0x12 || !capture("initials-one.bmp")) return 0;
    tap(&test_keys[SDL_SCANCODE_LEFT]);
    tap(&test_keys[SDL_SCANCODE_LEFT]);    /* wrap A to END */
    tap(&test_keys[SDL_SCANCODE_SPACE]);
    if (dk_game.phase != CHECK_SCORE || !wait_for_phase(NAME_ENTRY, 128) || dk_game.turn != 1)
        return 0;
    play_step(0);
    tap(&test_pad[SDL_CONTROLLER_BUTTON_A]); /* A */
    if (dk_tiles[0x1e8] != 0x11 || !capture("initials-two.bmp")) return 0;
    tap(&test_pad[SDL_CONTROLLER_BUTTON_DPAD_LEFT]);
    tap(&test_pad[SDL_CONTROLLER_BUTTON_B]); /* END */
    if (dk_game.phase != CHECK_SCORE || !capture("registered.bmp")) return 0;

    for (int i = 0; i < 140; ++i) cabinet_step(test_keys, test_pad);
    if (dk_game.mode != DK_WAIT_START || dk_game.credits != 1 ||
        dk_tiles[0x1f6] != 0x11 || dk_tiles[0x1f8] != 0x12 ||
        !capture("ranked.bmp")) return 0;
    tap(&test_pad[SDL_CONTROLLER_BUTTON_Y]); /* one credit cannot start two players */
    for (int i = 0; i < 4; ++i) credit_step(0);
    if (dk_game.mode != DK_WAIT_START || dk_game.credits != 1) return 0;
    tap(&test_keys[SDL_SCANCODE_C]);
    tap(&test_pad[SDL_CONTROLLER_BUTTON_Y]);
    return dk_game.mode == DK_PLAYING && dk_game.two_player && !dk_game.credits &&
           !dk_game.score[0] && !dk_game.score[1] &&
           dk_ranks[1].name[0] == 0x11 && dk_ranks[2].name[0] == 0x12;
}
