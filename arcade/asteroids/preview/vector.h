/* Monochrome vector display. Include this before the portable core to
 * bind its two beam operations. The hardware coordinates grow upwards.
 * Keep the beam position even when a line leaves the visible area. */
#ifndef VECTOR_DISPLAY_H
#define VECTOR_DISPLAY_H

#include <stdint.h>

#ifndef VECTOR_WIDTH
#define VECTOR_WIDTH 1024
#endif
#ifndef VECTOR_HEIGHT
#define VECTOR_HEIGHT 768
#endif

static int16_t vector_x, vector_y;

/* The desktop plane stores one four-bit intensity per byte, top row first.
 * Other targets can supply VECTOR_PLOT and VECTOR_ERASE to use a different
 * pixel format. VECTOR_PLOT receives top-left screen coordinates. */
#if defined(VECTOR_PLOT) != defined(VECTOR_ERASE)
#error Supply VECTOR_PLOT and VECTOR_ERASE together
#endif
#ifndef VECTOR_PLOT
static uint8_t vector_pixels[VECTOR_HEIGHT][VECTOR_WIDTH];

static void vector_plot(uint16_t column, uint16_t row, uint8_t intensity)
{
    if (intensity > vector_pixels[row][column])
        vector_pixels[row][column] = intensity;
}

static void vector_erase(void)
{
    uint16_t row, col;
    for (row = 0; row < VECTOR_HEIGHT; ++row)
        for (col = 0; col < VECTOR_WIDTH; ++col)
            vector_pixels[row][col] = 0;
}

#define VECTOR_PLOT(column, row, intensity) vector_plot(column, row, intensity)
#define VECTOR_ERASE() vector_erase()
#endif

static void vector_move(int16_t x, int16_t y)
{
    vector_x = x;
    vector_y = y;
}

static void vector_clear(void)
{
    VECTOR_ERASE();
    vector_move(0, 0);
}

/* Unsigned subtraction also covers the distance from -32768 to 32767. */
static uint16_t vector_span(int16_t a, int16_t b)
{
    if (b > a) return (uint16_t)b - (uint16_t)a;
    return (uint16_t)a - (uint16_t)b;
}

/* Walk the longer axis in increasing order. A half-pixel tie then always
 * lights the same pixel, even if the next frame retraces the line backwards.
 * Test visibility after stepping so a clipped line keeps its original slope. */
static void vector_draw(int16_t x, int16_t y, uint8_t intensity)
{
    int16_t start_x = vector_x, start_y = vector_y;
    int16_t along, across, end, other;
    uint16_t major, minor, error;
    uint8_t steep;
    vector_move(x, y);
    if (!intensity) return;
    if ((x < 0 && start_x < 0) || (x >= VECTOR_WIDTH && start_x >= VECTOR_WIDTH) ||
        (y < 0 && start_y < 0) || (y >= VECTOR_HEIGHT && start_y >= VECTOR_HEIGHT)) return;

    steep = vector_span(start_y, y) > vector_span(start_x, x);
    along = steep ? start_y : start_x;
    across = steep ? start_x : start_y;
    end = steep ? y : x;
    other = steep ? x : y;
    if (along > end) {
        int16_t swap = along;
        along = end;
        end = swap;
        swap = across;
        across = other;
        other = swap;
    }
    major = vector_span(along, end);
    minor = vector_span(across, other);
    error = major >> 1;
    for (;;) {
        uint16_t col = (uint16_t)(steep ? across : along);
        uint16_t height = (uint16_t)(steep ? along : across);
        if (col < VECTOR_WIDTH && height < VECTOR_HEIGHT)
            VECTOR_PLOT(col, VECTOR_HEIGHT - 1u - height, intensity);
        if (along == end) break;
        ++along;
        if (error < minor) {
            if (other > across) ++across;
            else --across;
            error += major - minor;
        } else error -= minor;
    }
}

#define AST_VECTOR_MOVE(x, y) vector_move((x), (y))
#define AST_VECTOR_DRAW(x, y, intensity) vector_draw((x), (y), (intensity))
#endif
