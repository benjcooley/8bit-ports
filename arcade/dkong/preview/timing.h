/* The foreground loop at $02BD runs until the next interrupt. Running
 * it just once cancels the frame countdown in $0057 and repeats the
 * same entrance choices at $34B9. Keep the estimate in the host so the
 * portable game still accepts any target's actual foreground schedule. */
static unsigned extra_idle_passes(unsigned *clocks)
{
    /* Mean Z80 clocks through the first pass on girders, conveyors,
     * elevators and rivets, rounded from the controller replay. */
    static const unsigned busy[] = {13200, 14800, 13100, 11300};
    if (!dk_board_supported()) return 0;
    *clocks += 50688 - busy[dk_game.screen - 1];

    /* $0354 skips the score check after the extra life. Every 16th
     * frame $0315 redraws or blanks the label on every pass. */
    unsigned cost = dk_game.active.extra_life ? 202 : 321;
    if (!(dk_game.frame & 15)) cost += (dk_game.frame & 16) ? 191 : 181;
    unsigned passes = *clocks / cost;
    *clocks %= cost;
    return passes;
}
