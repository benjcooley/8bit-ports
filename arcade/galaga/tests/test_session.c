/* Boot the C port twice without writing game state between frames. The
 * second start uses the reset switch after a full formation, so leaked
 * slots or stale counters can affect play. Export these snapshots to the
 * compiler tests separately from the original-processor comparisons. */
#include <assert.h>
#include <stdio.h>
#include "../galaga_arcade.c"

#define SAVE(field) assert(fwrite(&(field), sizeof(field), 1, stdout) == 1)
static void snapshot(uint8_t credits, uint8_t actions)
{
    putchar(credits);
    putchar(actions);
    SAVE(galaga_session);
    SAVE(galaga_clock);
    SAVE(galaga_front);
    SAVE(galaga_start);
    SAVE(galaga_prompt);
    SAVE(galaga_pilot);
    SAVE(galaga_grid);
    SAVE(galaga_wave);
    SAVE(galaga_flights);
    SAVE(galaga_flying);
    SAVE(galaga_previous_flying);
    SAVE(galaga_hits);
    SAVE(galaga_swarm);
    SAVE(galaga_bonus_audit);
    SAVE(galaga_video);
}

static unsigned player_score(void)
{
    unsigned score = 0;
    for (unsigned i = 0; i < 7; ++i) {
        uint8_t digit = galaga_video[0x3fe - i];
        assert(digit == 0x24 || digit <= 9);
        score = score * 10 + (digit == 0x24 ? 0 : digit);
    }
    return score;
}

static void session(const uint8_t *table, uint8_t players)
{
    unsigned frame, hits = 0, explosions = 0, score;
    uint8_t i;
    galaga_reset();
    assert(!galaga_front.last_credits && !galaga_prompt.position[GALAGA_FIGHTER]);
    snapshot(0u, 0u);
    for (frame = 1; frame <= 1800; ++frame) {
        uint8_t credits = frame >= 2 && frame < 5 ? players : 0u;
        uint8_t actions = 0u;
        if (players == 2) {
            actions = (frame / 96) & 1 ? EB_ACTION_LEFT : EB_ACTION_RIGHT;
            if (frame % 5 == 0) actions |= EB_ACTION_PRIMARY;
        }
        galaga_frame(table, credits, actions);
        snapshot(credits, actions);
        if (frame == 2) assert(galaga_session.phase == GALAGA_PROMPT);
        if (frame == 5) {
            assert(galaga_session.phase == GALAGA_START_WAIT);
            assert(galaga_front.two_player == players - 1);
            assert(!galaga_start.player_one_tail[GALAGA_SHOTS_HIT]);
        }
        if (frame == 256) assert(galaga_session.phase == GALAGA_BADGES);
        if (frame == 264) assert(galaga_session.phase == GALAGA_STAGE_WAIT);
        if (frame == 352) assert(galaga_session.phase == GALAGA_READY);
        if (frame == 448) {
            assert(galaga_session.phase == GALAGA_FLYING && galaga_grid.motion[0] == 24);
            assert(galaga_start.player_one[GALAGA_GROUP_NUMBER] == 0);
        }
        if (frame == 449) assert(galaga_start.player_one[GALAGA_GROUP_NUMBER] == 1);
        if (frame == 456) assert(galaga_flights[0].slot == 0x58 && galaga_flights[0].flags == 1);
        if (frame == 457) assert(galaga_flights[1].slot == 0x28 && galaga_flights[1].flags == 0x81);
        if (frame < 448) continue;
        for (i = 0; i < 96; i += 2)
            if (galaga_prompt.enabled[i] == 4) ++explosions;
        for (i = 0; i < 16; ++i) assert(!galaga_start.score_events[i]);
    }
    score = player_score();
    hits = galaga_start.player_one_tail[GALAGA_SHOTS_HIT];
    assert(galaga_start.player_one[GALAGA_FORMED] && !galaga_flying);
    assert(galaga_start.player_one[GALAGA_GROUP_NUMBER] == 5);
    if (players == 1) {
        assert(!hits && !score && !explosions && galaga_swarm.alive == 40);
        for (i = 8; i < 96; i += 2)
            if ((i & 0x38) != 0x38) assert(galaga_prompt.enabled[i] == 1);
    } else {
        assert(hits > 0 && score > 0 && explosions > 0 && galaga_swarm.alive < 40);
    }
    fprintf(stderr, "%u-player start, 1800 frames, %u hits, score %u, %u remaining\n",
            players, hits, score, galaga_swarm.alive);
}

/* Both shot slots are occupied. The first shot reaches an enemy on its
 * clipping tick, at the same time as another press. The hit erases Y
 * immediately, but X must keep the slot busy for this firing task. */
static void shot_reuse(const uint8_t *table)
{
    galaga_reset();
    galaga_front.mode = GALAGA_PLAYING;
    galaga_session.phase = GALAGA_FLYING;
    galaga_spawn_fighter(0u);
    galaga_start.player_one[GALAGA_DUAL] = 0u;
    galaga_start.player_one_tail[GALAGA_SHOTS_FIRED] = 2u;
    galaga_prompt.enabled[8] = 1u;
    galaga_prompt.code_color[9] = 2u;
    galaga_prompt.position[8] = 100u;
    galaga_prompt.position[9] = 114u;
    galaga_prompt.enabled[GALAGA_FIRST_SHOT] = 6u;
    galaga_prompt.position[GALAGA_FIRST_SHOT] = 100u;
    galaga_prompt.position[GALAGA_FIRST_SHOT + 1u] = 120u;
    galaga_prompt.enabled[GALAGA_SECOND_SHOT] = 6u;
    galaga_prompt.position[GALAGA_SECOND_SHOT] = 170u;
    galaga_prompt.position[GALAGA_SECOND_SHOT + 1u] = 120u;
    galaga_pilot.direction[0] = galaga_pilot.direction[1] = 0xe0u;
    snapshot(0u, 0u);
    galaga_frame(table, 0u, EB_ACTION_PRIMARY);
    snapshot(0u, EB_ACTION_PRIMARY);
    assert(galaga_prompt.enabled[8] == 4u);
    assert(!galaga_prompt.position[GALAGA_FIRST_SHOT + 1u]);
    assert(galaga_prompt.position[GALAGA_FIRST_SHOT] == 100u);
    assert(galaga_start.player_one_tail[GALAGA_SHOTS_FIRED] == 2u);
    galaga_frame(table, 0u, 0u);
    snapshot(0u, 0u);
    assert(!galaga_prompt.position[GALAGA_FIRST_SHOT]);
    galaga_frame(table, 0u, EB_ACTION_PRIMARY);
    snapshot(0u, EB_ACTION_PRIMARY);
    assert(galaga_start.player_one_tail[GALAGA_SHOTS_FIRED] == 3u);
    assert(galaga_prompt.position[GALAGA_FIRST_SHOT] == galaga_prompt.position[GALAGA_FIGHTER]);
    fprintf(stderr, "Shot reuse after a same-frame hit and fire press matched\n");
}

/* Start at the end of stage three with 100 points still pending. The
 * separate challenge award must be added once, even on a perfect run. */
static void challenge_scores(const uint8_t *table)
{
    for (uint8_t hits = 0; hits <= 40; ++hits) {
        unsigned bonus = hits == 40 ? 10000u : hits * 100u;
        galaga_reset();
        galaga_front.mode = GALAGA_PLAYING;
        galaga_init_scores(2u);
        assert(galaga_finish_start(table, 2u));
        galaga_session.phase = GALAGA_FLYING;
        galaga_start.player_one[GALAGA_STAGE_NUMBER] = 3u;
        galaga_start.player_one[GALAGA_STAGE_PHASE] = 0u;
        galaga_start.player_one[GALAGA_FORMED] = 1u;
        galaga_start.score_events[GALAGA_HUNDREDS] = 1u;
        galaga_hits.airborne = hits;
        galaga_frame(table, 0u, 0u);
        assert(galaga_session.phase == GALAGA_STAGE_CLEAR && player_score() == 100u);
        for (unsigned i = 0; i < 640 && galaga_session.phase != GALAGA_RESULTS; ++i)
            galaga_frame(table, 0u, 0u);
        assert(galaga_session.phase == GALAGA_RESULTS);
        assert(galaga_front.requests[hits == 40 ? 20 : 14]);
        assert(player_score() == 100u + bonus);
        for (unsigned i = 0; i < 128; ++i) galaga_frame(table, 0u, 0u);
        assert(player_score() == 100u + bonus && !galaga_start.score_events[GALAGA_HUNDREDS]);
    }
    fprintf(stderr, "Challenge results and one-time awards matched for 0 through 40 hits\n");
}

int main(void)
{
    static uint8_t image[16384];
    assert(fread(image, 1, sizeof image, stdin) == sizeof image);
    session(image + GALAGA_MESSAGE_TABLE, 1u);
    session(image + GALAGA_MESSAGE_TABLE, 2u);
    shot_reuse(image + GALAGA_MESSAGE_TABLE);
    challenge_scores(image + GALAGA_MESSAGE_TABLE);
    return 0;
}
