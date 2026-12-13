/* Bind the portable core's ordered sound writes to VERA.
 * A rock and the player can explode together, so latch them separately. */
#include <stdint.h>
#include <cc8b.h>

/* The build expands all angles into one byte each, so neither a display
 * list nor an image of the vector chip is needed in the running game. */
#define AST_SINE(angle) ((int8_t)ast_sine[(uint8_t)(angle)])

/* The first five bytes are consumed each tick. The beat is a level
 * held until the game closes its gate, including an early cutoff. */
CC8B_BSS uint8_t ast_audio_events[6];

static void ast_sound(uint8_t event, uint8_t value)
{
    if (event == 3u && value == 0u) ast_audio_events[3] = 1u;
    else if (event < 4u) ast_audio_events[event - 1u] = value;
    else ast_audio_events[event] = value;
}
#define AST_SOUND(event, value) ast_sound(event, value)
