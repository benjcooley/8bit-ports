/* Bind the portable core's ordered sound writes to VERA.
 * A rock and the player can explode together, so latch them separately. */
#include <stdint.h>
#include <cc8b.h>

/* The build expands all angles into one byte each, so neither a display
 * list nor an image of the vector chip is needed in the running game. */
#define AST_SINE(angle) ((int8_t)ast_sine[(uint8_t)(angle)])

/* The beat at index five stays latched until the game closes its
 * gate. All other channels, including the siren, update each tick. */
CC8B_BSS uint8_t ast_audio_events[7];

static void ast_sound(uint8_t event, uint8_t value)
{
    if (event == 3u && value == 0u) ast_audio_events[3] = 1u;
    else if (event < 4u) ast_audio_events[event - 1u] = value;
    else ast_audio_events[event] = value;
}
#define AST_SOUND(event, value) ast_sound(event, value)
