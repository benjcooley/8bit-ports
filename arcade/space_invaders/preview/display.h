/* Host display for an upright 224 x 256 cabinet. Source coordinates start
 * at the lower left. Keep the flip and color overlay in this adapter. */
#ifndef INVADERS_DISPLAY_H
#define INVADERS_DISPLAY_H

enum {
    COLUMNS = 224, ROWS = 256,
    FONT = 0x1e00, DIGITS = FONT + 26 * 8,
    PLAYER_ICON = 0x1c60,
    SCORE_HEADING = 0x1ae5, CREDIT_LABEL = 0x1fa9,
    PLAY_TEXT = 0x1dab, GAME_NAME = 0x1daf, SCORE_TABLE = 0x1ca3,
    INSERT_COIN = 0x1f90, PUSH_TEXT = 0x1ff3, PLAYER_BUTTON = 0x1ad4,
    GAME_OVER = 0x1aa6
};

static uint32_t frame[ROWS][COLUMNS];
static uint16_t high_score;
static int monochrome;

static void plot(int x, int y)
{
    if ((unsigned)x >= COLUMNS || (unsigned)y >= ROWS) return;
    uint32_t color = 0xffffffffu;
    if (!monochrome) {
        if (y >= 192 && y < 224) color = 0xffff5050u;
        if ((y >= 16 && y < 72) || (y < 16 && x >= 16 && x < 134))
            color = 0xff55ff72u;
    }
    frame[ROWS - 1 - y][x] = color;
}

static void stamp(int x, int y, unsigned offset, unsigned width)
{
    if (offset < DATA_START || offset >= DATA_END || width > DATA_END - offset) return;
    for (unsigned i = 0; i < width; ++i) {
        unsigned column = INV_ASSET(offset + i);
        for (int bit = 0; column; ++bit, column >>= 1)
            if (column & 1) plot(x + (int)i, y + bit);
    }
}

static void label(int x, int y, unsigned offset, unsigned length)
{
    for (unsigned i = 0; i < length; ++i) {
        unsigned glyph = INV_ASSET(offset + i);
        stamp(x, y, FONT + 8 * glyph, 8);
        x += 8;
    }
}

static void number(int x, int y, unsigned value, unsigned digits)
{
    while (digits) {
        --digits;
        stamp(x + (int)digits * 8, y, DIGITS + 8 * (value % 10), 8);
        value /= 10;
    }
}

static void score_table(void)
{
    /* Sprite widths vary. Align the point labels on a common column. */
    static const uint16_t sprites[] = {0x1d64, 0x1c20, 0x1c10, 0x1c00};
    static const uint16_t labels[] = {0x1de0, 0x1dea, 0x1df4, 0x1c99};
    label(96, 200, PLAY_TEXT, 4);
    label(52, 176, GAME_NAME, 15);
    label(28, 144, SCORE_TABLE, 21);
    for (int row = 0; row < 4; ++row) {
        int y = 120 - row * 16;
        stamp(row ? 56 : 52, y, sprites[row], row ? 16 : 24);
        label(80, y, labels[row], 10);
    }
}

static void compose(void)
{
    if (invaders.score > high_score) high_score = invaders.score;
    label(0, 248, SCORE_HEADING, 27);
    number(16, 232, invaders.score, 4);
    number(96, 232, high_score, 4);
    number(0, 8, invaders.lives, 1);
    for (unsigned i = 1; i < invaders.lives && i <= 7; ++i)
        stamp(16 * (int)i, 8, PLAYER_ICON, 16);
    label(136, 8, CREDIT_LABEL, 7);
    number(192, 8, invaders.credits, 2);
    if (invaders.mode == INV_PLAYING) {
        for (int x = 0; x < COLUMNS; ++x) plot(x, 16);
    } else {
        if (invaders.mode == INV_OVER) label(76, 176, GAME_OVER, 9);
        else score_table();
        if (invaders.credits) {
            label(32, 40, PUSH_TEXT, 5);
            label(72, 40, PLAYER_BUTTON, 15);
        } else label(64, 40, INSERT_COIN, 12);
    }
}

static void step(uint8_t buttons)
{
    for (int y = 0; y < ROWS; ++y)
        for (int x = 0; x < COLUMNS; ++x) frame[y][x] = 0xff000000u;
    invaders_frame(buttons);
    compose();
}
#endif
