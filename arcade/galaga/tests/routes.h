/* Input-only two-player route. P1 loses a fighter to the tractor beam,
 * then dies without freeing it. P2 scores independently and leaves a
 * different formation. After P1 is eliminated P2 keeps the last turn.
 * The SDL and K2 tests record these same controls as real key events. */
static uint8_t turn_action(unsigned tick)
{
    if (galaga_session.phase != GALAGA_FLYING) return 0u;
    if (galaga_front.active_player)
        return tick < 5000 && tick % 10 == 0 ? EB_ACTION_PRIMARY : 0u;
    if (tick > 1350 && tick < 2900) {
        uint8_t x = galaga_prompt.position[GALAGA_FIGHTER];
        uint8_t target = (tick + 251) % 269 < 134 ? 34u : 199u;
        if (!(tick & 1) && (!galaga_prompt.position[GALAGA_FIRST_SHOT] ||
                            !galaga_prompt.position[GALAGA_SECOND_SHOT]))
            return EB_ACTION_PRIMARY;
        return x < target ? EB_ACTION_RIGHT : x > target ? EB_ACTION_LEFT : 0u;
    }
    return 0u;
}

/* A repeatable controller for scoring a top-five finish. Sweep between
 * the outer columns, pausing to shoot when a slot is free. The clock
 * keeps running through a loss. Never write to the game's sprite RAM. */
static uint8_t sweep(unsigned tick_number)
{
    if (!galaga_start.player_one[GALAGA_STAGE_PHASE])
        return tick_number % 5 == 0 && galaga_swarm.entry ? EB_ACTION_PRIMARY : 0;
    if (galaga_session.phase != GALAGA_FLYING) return 0;
    if (!(tick_number & 1) && (!galaga_prompt.position[GALAGA_FIRST_SHOT] ||
                               !galaga_prompt.position[GALAGA_SECOND_SHOT]))
        return EB_ACTION_PRIMARY;
    int left = tick_number <= 8534 ? (tick_number + 104) % 274 < 137 :
                                     (tick_number + 144) % 234 < 117;
    int target = left ? 34 : 199;
    int x = galaga_prompt.position[GALAGA_FIGHTER];
    return x < target ? EB_ACTION_RIGHT : x > target ? EB_ACTION_LEFT : 0;
}

/* Buy a single game, earn the extra fighter at 20,000 and stop firing.
 * Enter C, B and a period through the same actions as a live player.
 * Controls are sampled before each game tick. */
static uint8_t rank_action(unsigned tick)
{
    if (tick <= 1350 || (tick > 8160 && tick <= 8534)) return 0u;
    if (tick <= 10808) {
        if (galaga_session.phase != GALAGA_FLYING) return 0u;
        return sweep(tick);
    }
    if ((tick >= 12033 && tick <= 12051) || (tick >= 12054 && tick <= 12056))
        return EB_ACTION_RIGHT;
    if (tick >= 12059 && tick <= 12061) return EB_ACTION_LEFT;
    if (tick == 12052 || tick == 12057 || tick == 12062) return EB_ACTION_PRIMARY;
    return 0u;
}
