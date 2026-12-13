/* The current preview ends after the first challenge. Mark that boundary
 * in the adapters so the stationary results cannot be mistaken for a hang.
 * This row is separate from the board's messages and scoring logic. */
static void preview_finish(void)
{
    static const uint8_t text[] = "END OF PREVIEW  R TO RESET";
    uint16_t cell = 28u * 32u + 24u; /* column 1, row 26 */
    uint8_t i;
    if (galaga_session.phase != GALAGA_RESULTS || EB_HW_TILE_READ(cell) != 0x24u) return;
    for (i = 0u; i < sizeof text - 1u; ++i) {
        uint8_t tile = text[i] == ' ' ? 0x24u : text[i] - 0x37u;
        EB_HW_TILE_WRITE(cell, tile);
        EB_HW_COLOR_WRITE(cell, 0u);
        cell = galaga_step_screen(cell);
    }
}
