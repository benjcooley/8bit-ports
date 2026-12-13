/* Independent geometric reference for an intentionally small viewport. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define VECTOR_WIDTH 10
#define VECTOR_HEIGHT 8

#ifdef TEST_PIXEL_WRITES
/* A second backend checks every emitted write, even writes that might
 * alias a valid pixel in a neighbouring row on a flat display. */
static uint8_t vector_pixels[VECTOR_HEIGHT][VECTOR_WIDTH];

static void checked_plot(uint16_t column, uint16_t row, uint8_t intensity)
{
    assert(column < VECTOR_WIDTH && row < VECTOR_HEIGHT);
    assert(intensity && intensity <= 15);
    if (intensity > vector_pixels[row][column])
        vector_pixels[row][column] = intensity;
}
#define VECTOR_PLOT(column, row, intensity) checked_plot(column, row, intensity)
#define VECTOR_ERASE() memset(vector_pixels, 0, sizeof vector_pixels)
#endif
#include "../preview/vector.h"

static uint8_t expected[VECTOR_HEIGHT][VECTOR_WIDTH];

/* Evaluate the straight line at each visible sample of the longer axis.
 * Round an exact half towards the endpoint with the lower axis value. */
static void reference(int x0, int y0, int x1, int y1, uint8_t intensity)
{
    int dx = x1 - x0, dy = y1 - y0;
    int steep = (dx < 0 ? -dx : dx) < (dy < 0 ? -dy : dy);
    int u = steep ? y0 : x0, v = steep ? x0 : y0;
    int to_u = steep ? y1 : x1, to_v = steep ? x1 : y1;
    if (u > to_u) {
        int temp = u;
        u = to_u;
        to_u = temp;
        temp = v;
        v = to_v;
        to_v = temp;
    }
    int span = to_u - u;
    for (int i = 0; i < (steep ? VECTOR_HEIGHT : VECTOR_WIDTH); ++i) {
        if (i < u || i > to_u) continue;
        int64_t n = (int64_t)(i - u) * (to_v - v);
        int distance = span ? (int)((2 * (n < 0 ? -n : n) + span - 1) / (2 * span)) : 0;
        int sample = v + (n < 0 ? -distance : distance);
        int x = steep ? sample : i;
        int y = steep ? i : sample;
        if (x >= 0 && x < VECTOR_WIDTH && y >= 0 && y < VECTOR_HEIGHT)
            expected[VECTOR_HEIGHT - 1 - y][x] = intensity;
    }
}

static void compare(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint8_t intensity)
{
    vector_clear();
    memset(expected, 0, sizeof expected);
    reference(x0, y0, x1, y1, intensity);
    AST_VECTOR_MOVE(x0, y0);
    AST_VECTOR_DRAW(x1, y1, intensity);
    assert(vector_x == x1 && vector_y == y1);
    assert(!memcmp(expected, vector_pixels, sizeof expected));
}

int main(void)
{
    unsigned cases = 0;
    for (int y0 = -2; y0 <= 10; ++y0)
    for (int x0 = -3; x0 <= 13; ++x0)
    for (int y1 = -2; y1 <= 10; ++y1)
    for (int x1 = -3; x1 <= 13; ++x1)
    for (int level = 0; level < 16; ++level) {
        compare(x0, y0, x1, y1, level);
        ++cases;
    }
    compare(INT16_MIN, INT16_MIN, INT16_MAX, INT16_MAX, 15);
    compare(5, INT16_MAX, 2, INT16_MIN, 10);
    compare(INT16_MIN, 4, INT16_MAX, 4, 1);
    compare(INT16_MAX, INT16_MIN, INT16_MIN, INT16_MAX, 3);
    vector_clear();
    AST_VECTOR_DRAW(-9, 1, 0);
    AST_VECTOR_DRAW(20, 1, 12);
    AST_VECTOR_DRAW(7, 1, 4);
    AST_VECTOR_DRAW(7, 1, 14);
    assert(vector_pixels[6][7] == 14);
    for (int col = 0; col < VECTOR_WIDTH; ++col)
        if (col != 7) assert(vector_pixels[6][col] == 12);
    vector_clear();
    assert(!vector_x && !vector_y);
    for (int row = 0; row < VECTOR_HEIGHT; ++row)
        for (int col = 0; col < VECTOR_WIDTH; ++col) assert(!vector_pixels[row][col]);
    printf("%u line cases, four full-range spans, beam blanking, overlap and reset passed\n", cases);
}
