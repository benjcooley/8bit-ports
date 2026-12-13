/* Desktop text plane, in the original 64-column logical layout. Menu
 * descriptors come from the local data archive. The C game never needs
 * an original processor, a pointer into board RAM or a display buffer. */
enum {
    SF_TEXT_BASE = 0x141fa,
    SF_TEXT_BYTES = 0x15cde - SF_TEXT_BASE,
    SF_BLANK_TILE = 0x103c,
    SF_TEXT_CELLS = 64 * 32
};
static uint16_t sf_screen[SF_TEXT_CELLS];

static uint16_t menu_word(const uint8_t *p)
{
    return (uint16_t)((p[0] << 8) | p[1]);
}

/* $3ab8e and $3ac2c. Runs of transparent cells can cross row endings.
 * Double characters use four consecutive quadrants on a 16-tile sheet. */
static void menu_text(const uint8_t *data, unsigned address, unsigned scale)
{
    const uint8_t *p = data + (address - SF_TEXT_BASE);
    unsigned base = menu_word(p) / 2u;
    unsigned rows = p[2], columns = p[3], ink = menu_word(p + 4), blanks = 0;
    p += 6;
    for (unsigned row = 0; row < rows; ++row) {
        for (unsigned x = 0; x < columns; ++x) {
            unsigned cell = base + (64 * row + x) * scale;
            unsigned tile = SF_BLANK_TILE;
            if (!blanks) {
                unsigned code = menu_word(p);
                p += 2;
                if (code == 0xffff) {
                    blanks = menu_word(p);
                    p += 2;
                } else tile = ink | code;
            }
            if (blanks) --blanks;
            sf_screen[cell] = (uint16_t)tile;
            if (scale == 2 && tile != SF_BLANK_TILE) {
                sf_screen[cell + 1] = (uint16_t)(tile + 1);
                sf_screen[cell + 64] = (uint16_t)(tile + 16);
                sf_screen[cell + 65] = (uint16_t)(tile + 17);
            }
        }
    }
}

void sf_draw_menu(const uint8_t *data)
{
    static const unsigned cursor[4] = {0x15ae6, 0x15b64, 0x15be2, 0x15c60};
    for (unsigned i = 0; i < SF_TEXT_CELLS; ++i) sf_screen[i] = SF_BLANK_TILE;
    switch (sf_front.phase) {
    case SF_INSERT_COIN:
        menu_text(data, 0x14b1c, 1);
        if (sf_front.insert_timer > 20) menu_text(data, 0x141fa, 1);
        break;
    case SF_PUSH_START:
        menu_text(data, 0x1477c, 1);
        menu_text(data, 0x14a82, 1);
        if (sf_front.choices == 1) menu_text(data, 0x14aaa, 1);
        if (sf_front.choices == 2) menu_text(data, 0x14ace, 1);
        menu_text(data, 0x14b1c, 1);
        menu_text(data, 0x14b3e, 1);
        sf_screen[0x733] = sf_screen[0x734] = 0x003c;
        sf_screen[0x735] = 0x4000u | sf_front.shown_credits;
        break;
    case SF_COUNTRY_INTRO:
    case SF_COUNTRY_SELECT:
        menu_text(data, 0x159c4, 1);
        menu_text(data, 0x159a0, 2);
        menu_text(data, cursor[sf_front.country], 1);
        break;
    }
}

/* $3d76a and $3d806. Opening HUD before the game clock starts.
 * Two stocks, full energy and an empty score for each player. */
static void round_hud(const uint8_t *data)
{
    menu_text(data, 0x14b70, 1);
    menu_text(data, 0x14b86, 1);
    menu_text(data, 0x14b52, 1);
    menu_text(data, 0x14b5c, 1);
    if (sf_round.right == SF_SECOND_PLAYER) menu_text(data, 0x14b66, 1);
    for (unsigned digit = 0; digit < 8; ++digit) {
        sf_screen[3 * 64 + 13 + digit] = 0x8000;
        sf_screen[3 * 64 + 30 + digit] = 0x8000;
        if (sf_round.right == SF_SECOND_PLAYER) sf_screen[3 * 64 + 46 + digit] = 0x8000;
    }
    for (unsigned side = 0; side < 2; ++side) {
        unsigned label = side == 0 ? 0x14bac : sf_round.right == SF_COMPUTER ? 0x14bbc : 0x14bb4;
        unsigned at = (5 + side * 2) * 64 + 22;
        for (unsigned i = 0; i < 7; ++i) sf_screen[at++] = 0x4000 | data[label + i - SF_TEXT_BASE];
        sf_screen[at++] = 0x1525;
        for (unsigned i = 0; i < 12; ++i) sf_screen[at++] = 0x1120;
        sf_screen[at] = 0x1125;
    }
}

/* $3e910 and $3eb64. The black tile is replaced from the right edge,
 * one complete 28-cell column every second tick. */
void sf_draw_game(const uint8_t *data)
{
    static const unsigned names[4] = {0x157ca, 0x157ea, 0x157da, 0x157fa};
    sf_draw_menu(data);
    if (sf_round.step == SF_COUNTRY_NAME || sf_round.step == SF_COUNTRY_HOLD)
        menu_text(data, names[sf_front.country], 1);
    if (sf_round.step < SF_CURTAIN) return;
    for (unsigned i = 0; i < SF_TEXT_CELLS; ++i) sf_screen[i] = 0x4a;
    if (sf_round.step >= SF_ROUND_TITLE) menu_text(data, 0x14c0c, 1);
    for (unsigned n = 0; n < sf_round.columns; ++n) {
        for (unsigned row = 2; row < 30; ++row) sf_screen[row * 64 + 56 - n] = 0x3c;
    }
    if (sf_round.step == SF_ROUND_READY) round_hud(data);
}

/* The video adapter can select both scrolling maps independently. These
 * are the original layer bits from $3a632 and $3a67e, without sprites. */
unsigned sf_scene_mask(void)
{
    if (sf_front.phase == SF_COUNTRY_SELECT || sf_front.phase == SF_COUNTRY_INTRO) return 0x48;
    if (sf_round.step == SF_INTRO_NONE) return 0x08;
    if (sf_round.step == SF_COUNTRY_BEGIN) return 0;
    if (sf_round.step <= SF_COUNTRY_DONE) return 0x48;
    if (sf_round.step <= SF_MATCH_EXIT) return 0x20;
    if (sf_round.step < SF_ROUND_CUE) return 0x08;
    return 0x68;
}
