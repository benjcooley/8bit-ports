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
