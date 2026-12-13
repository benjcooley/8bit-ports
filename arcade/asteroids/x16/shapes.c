/* Build-time vector extraction. Use the same display-list writer, address
 * decoding, angle rounding and beam motion as the native desktop preview. */
#include <assert.h>
#include <stdio.h>
#include <stdint.h>

/* A blank move breaks a path even when it returns to the same point. */
static int last_x, last_y, moved;
static void move_to(int x, int y)
{
    last_x = x;
    last_y = y;
    moved = 1;
}

static void line_to(int x, int y, int intensity)
{
    printf("%d %d %d %d %d %d\n", last_x, -last_y, x, -y, intensity, moved);
    last_x = x;
    last_y = y;
    moved = 0;
}

#define AST_VECTOR_MOVE(x, y) move_to(x, y)
#define AST_VECTOR_DRAW(x, y, level) line_to(x, y, level)
#include "../asteroids_arcade.c"

static void finish(void)
{
    emit(0xb000u);
    dvg_reset();
    for (unsigned i = 0; i < 512; ++i) {
        if (dvg_step() == DVG_RUNNING) continue;
        assert(dvg.status == DVG_HALTED && !dvg.depth);
        asteroid.display_end = 0u;
        return;
    }
    assert(0 && "unterminated vector shape");
}

static void object(const char *name, unsigned index, uint8_t slot, uint8_t state, uint8_t thrust)
{
    printf("@ %s %u\n", name, index);
    kind[slot] = state;
    display_objects(thrust);
    kind[slot] = 0;
    finish();
}

int main(void)
{
    for (unsigned i = 0; i < 1024; ++i) {
        int lo = getchar(), hi = getchar();
        assert(lo != EOF && hi != EOF);
        dvg_words[2048 + i] = (uint16_t)(lo | hi << 8);
    }
    assert(getchar() == EOF);
    /* Expand the chip's quarter wave with the same rounding as the game. */
    for (unsigned i = 0; i < 256; ++i)
        printf("%u ", (unsigned)(uint8_t)asteroid_sine((uint8_t)i));
    putchar('\n');
    asteroid.tick = 4u;
    for (unsigned i = 0; i < 256; ++i) {
        asteroid.angle = (uint8_t)i;
        object("ship", i, SHIP, 1u, 0u);
        object("thrust", i, SHIP, 1u, 1u);
    }
    for (unsigned i = 0; i < 32; ++i) {
        unsigned size = i & 7;
        if (size == 1 || size == 2 || size == 4)
            object("rock", i, 0, (uint8_t)i, 0u);
    }
    for (unsigned i = 0; i < 24; ++i)
        object("blast", i, 0, (uint8_t)(0xa0 + i * 4), 0u);
    for (unsigned i = 0; i < DEBRIS_PIECES; ++i) {
        printf("@ shard %u\n", i);
        beam_position(0u, 0u, 0u);
        emit(dvg_words[DEBRIS_STROKES + i]);
        finish();
    }
    object("shot", 0, FIRST_SHOT, 18u, 0u);
    for (uint8_t size = 1; size <= 2; ++size)
        object("saucer", size - 1, SAUCER, size, 0u);
    for (unsigned i = 0; i < 10; ++i) {
        printf("@ digit %u\n", i);
        beam_position(0u, 0u, 1u);
        digit((uint8_t)i);
        finish();
    }
    for (unsigned i = 0; i < 26; ++i) {
        printf("@ letter %u\n", i);
        beam_position(0u, 0u, 1u);
        emit(dvg_words[FONT_CALLS + 11u + i]);
        finish();
    }
    /* Four glyphs occupy 88 by 24 vector units. Split the three
     * prompts and the leaderboard heading into three pieces each. */
    for (unsigned i = 0; i < 12; ++i) {
        printf("@ notice %u\n", i);
        beam_position(0u, 0u, 1u);
        letters((uint8_t)(4*i), 4u);
        finish();
    }
    puts("@ life 0");
    beam_position(0u, 0u, 14u);
    emit((uint16_t)(0xc000u | LIFE_ICON));
    finish();
    return 0;
}
