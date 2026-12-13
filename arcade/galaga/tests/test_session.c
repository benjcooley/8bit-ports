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
    SAVE(galaga_scroll);
    SAVE(galaga_fanfare);
    SAVE(galaga_honors);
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
        if (players == 1) {
            /* The first ordinary dive follows the entry wave. Its two
             * rounds must reach the live game without injected state. */
            if (frame == 1360) assert(galaga_prompt.enabled[64] == 9);
            if (frame == 1390) assert(galaga_prompt.enabled[104] == 6);
            if (frame == 1410) assert(galaga_prompt.enabled[106] == 6);
            if (frame == 1466) {
                assert(galaga_session.phase == GALAGA_LOSS_WAIT && galaga_pilot.loss);
                assert(galaga_prompt.enabled[GALAGA_FIGHTER] == 8);
                assert(!galaga_prompt.position[104]);
            }
            if (frame == 1630) {
                assert(galaga_session.phase == GALAGA_READY && !galaga_pilot.loss);
                assert(galaga_front.reserves[0] == 1 && galaga_swarm.alive == 40);
            }
        }
        for (i = 0; i < 96; i += 2)
            if (galaga_prompt.enabled[i] == 4) ++explosions;
        if (galaga_session.phase == GALAGA_FLYING)
            for (i = 0; i < 16; ++i) assert(!galaga_start.score_events[i]);
    }
    score = player_score();
    hits = galaga_start.player_one_tail[GALAGA_SHOTS_HIT];
    assert(galaga_start.player_one[GALAGA_FORMED]);
    assert(galaga_start.player_one[GALAGA_GROUP_NUMBER] == 5);
    if (players == 1) {
        assert(!hits && !score && !explosions && galaga_swarm.alive == 40);
        assert(galaga_flying == 1 && galaga_front.reserves[0] == 1);
        assert(galaga_prompt.enabled[8] == 9);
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

/* Export a full uninterrupted loop, including the return to the first
 * message. Interrupt each of the 15 steps on a separate warm boot. */
static unsigned first[DEMO_RANKS + 1];

static void attract_loop(const uint8_t *table)
{
    galaga_reset();
    snapshot(0u, 0u);
    for (unsigned tick = 1; tick <= 5569; ++tick) {
        galaga_frame(table, 0u, 0u);
        snapshot(0u, 0u);
        unsigned step = galaga_session.attract_step;
        assert(step <= DEMO_RANKS && galaga_front.mode == GALAGA_ATTRACT);
        if (!first[step]) first[step] = tick;
        if (tick == 400) assert(galaga_swarm.alive == 10 && galaga_prompt.position[GALAGA_FIGHTER] > 122);
        if (tick == 610) assert(galaga_flying == 3 && galaga_prompt.position[GALAGA_FIRST_BOMB] == 0);
        if (tick == 1600) assert(step == DEMO_FIRST && galaga_flying && galaga_swarm.alive);
        if (tick == 4000) assert(step == DEMO_SECOND && galaga_swarm.alive);
        if (tick == 5290) assert(step == DEMO_RANKS && galaga_video[0x354] == 1);
        if (tick == 5505) assert(step == 0 && galaga_video[0x354] == 0x24);
        if (tick == 5569) assert(step == 1 && galaga_video[0x242] == 16);
        assert(galaga_video[0x3f1] == 2 && !player_score());
    }
}

/* Keep unrecorded, host-only runs after all the continuous replays so
 * the linked CPUs inherit the same RAM at every warm reset. */
static void attract_interrupts(const uint8_t *table)
{
    for (unsigned step = 0; step <= DEMO_RANKS; ++step) {
        assert(first[step]);
        galaga_reset();
        for (unsigned tick = 0; tick < first[step]; ++tick) galaga_frame(table, 0u, 0u);
        assert(galaga_session.attract_step == step);
        galaga_frame(table, 1u, 0u);
        assert(galaga_session.phase == GALAGA_PROMPT && galaga_front.last_credits == 1u);
        assert(!galaga_flying && !galaga_previous_flying && !galaga_swarm.alive);
        for (unsigned i = 0; i < 16; ++i) assert(!galaga_start.score_events[i]);
        galaga_frame(table, 0u, 0u);
        assert(galaga_session.phase == GALAGA_START_WAIT);
        for (unsigned i = 0; i < 550; ++i) galaga_frame(table, 0u, 0u);
        assert(galaga_session.phase == GALAGA_FLYING && galaga_swarm.entry);
        assert(!player_score() && galaga_front.reserves[0] == 2);
        assert(!galaga_start.player_one_tail[GALAGA_SHOTS_HIT]);
    }
    fprintf(stderr, "Score card, both demos, ranks and all 15 coin interrupts passed\n");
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
        uint8_t reserves = galaga_front.reserves[0];
        assert(galaga_start.delay == 6);
        for (unsigned i = 0; i < 300 && galaga_session.phase != GALAGA_FLYING; ++i)
            galaga_frame(table, 0u, 0u);
        assert(galaga_session.phase == GALAGA_FLYING && galaga_swarm.entry);
        assert(galaga_front.reserves[0] == reserves);
        assert(galaga_start.player_one[GALAGA_STAGE_NUMBER] == 4);
        assert(player_score() == 100u + bonus && !galaga_start.score_events[GALAGA_HUNDREDS]);
    }
    fprintf(stderr, "Challenge results and one-time awards matched for 0 through 40 hits\n");
}

/* Start each entry independently, including the byte wrap to stage 0.
 * Hide the fighter so a collision cannot interrupt the stream test. */
static void stage_entries(const uint8_t *table)
{
    unsigned ordinary = 0, challenges = 0;
    for (unsigned stage = 0; stage <= 255; ++stage) {
        galaga_reset();
        galaga_front.mode = GALAGA_PLAYING;
        assert(galaga_begin_game(table, 2u));
        galaga_start.delay = 0u;
        assert(galaga_finish_start(table, 2u));
        galaga_start.player_one[GALAGA_STAGE_NUMBER] = stage - 1;
        galaga_announce_stage(table);
        galaga_ready(table);
        galaga_prompt.position[GALAGA_FIGHTER] = 0u;
        for (unsigned frame = 0; frame < 5000; ++frame) {
            galaga_frame(table, 0u, 0u);
            if (galaga_session.phase == GALAGA_NEXT_STAGE) break;
            if (galaga_start.player_one[GALAGA_STAGE_PHASE] && !galaga_swarm.entry &&
                galaga_swarm.alive == 40u) break;
        }
        if ((stage & 3) == 3) {
            assert(galaga_session.phase == GALAGA_NEXT_STAGE);
            assert(galaga_start.player_one[GALAGA_STAGE_NUMBER] == (uint8_t)(stage + 1));
            ++challenges;
        } else {
            assert(galaga_session.phase == GALAGA_FLYING);
            assert(!galaga_swarm.entry && galaga_swarm.alive == 40);
            ++ordinary;
        }
        assert(galaga_front.reserves[0] == 2 && !galaga_pilot.loss);
    }
    fprintf(stderr, "%u ordinary formations and %u challenge transitions passed\n",
            ordinary, challenges);
}

/* No input after Start. Each hit consumes one life, then a new credit
 * must start another game without requiring a cold boot. */
static void idle_game(const uint8_t *table)
{
    unsigned losses = 0, spawns = 0;
    galaga_reset();
    for (unsigned frame = 1; frame < 3600; ++frame) {
        uint8_t phase = galaga_session.phase;
        galaga_frame(table, frame == 1, 0u);
        if (galaga_session.phase == phase) continue;
        if (galaga_session.phase == GALAGA_LOSS_WAIT) ++losses;
        if (galaga_session.phase == GALAGA_READY) {
            assert(galaga_front.reserves[0] == 2 - spawns);
            ++spawns;
        }
        if (galaga_session.phase == GALAGA_GAME_OVER) assert(losses == 3);
        if (galaga_session.phase == GALAGA_INSERT_COIN) break;
    }
    assert(losses == 3 && spawns == 3 && galaga_front.mode == GALAGA_ATTRACT);
    galaga_frame(table, 1u, 0u);
    assert(galaga_session.phase == GALAGA_PROMPT);
    galaga_frame(table, 0u, 0u);
    assert(galaga_session.phase == GALAGA_START_WAIT);
    for (unsigned frame = 0; frame < 500; ++frame) galaga_frame(table, 0u, 0u);
    assert(!galaga_pilot.loss && galaga_session.phase == GALAGA_FLYING);
    assert(galaga_front.reserves[0] == 2 && galaga_prompt.position[GALAGA_FIGHTER] == 122);
    fprintf(stderr, "Idle fighter lost three lives, then restarted with a new credit\n");
}

/* An input-only route leaves the first beam alive. After the captured
 * fighter reaches the back row, a shorter sweep hits its boss in flight.
 * Preserve all snapshots for linked CPU comparison, including the final
 * hit to one side of the pair and a separate hit on the remaining ship. */
static void rescue_game(const uint8_t *table)
{
    uint8_t *position = galaga_prompt.position;
    uint8_t *player = galaga_start.player_one;
    unsigned wide = 0;
    galaga_reset();
    snapshot(0u, 0u);
    for (unsigned tick = 1; tick <= 4288; ++tick) {
        uint8_t controls = 0u;
        if (tick > 1350 && galaga_session.phase == GALAGA_FLYING) {
            int left = tick <= 2944 ? (tick + 251) % 269 < 134 : (tick + 44) % 110 < 55;
            int target = left ? 34 : 199;
            int x = position[GALAGA_FIGHTER];
            if (!(tick & 1) && (!position[GALAGA_FIRST_SHOT] || !position[GALAGA_SECOND_SHOT]))
                controls = EB_ACTION_PRIMARY;
            else controls = x < target ? EB_ACTION_RIGHT : x > target ? EB_ACTION_LEFT : 0u;
        }
        galaga_frame(table, tick == 1, controls);
        snapshot(tick == 1, controls);
        if (tick == 2400) assert(galaga_beam.phase == BEAM_WAIT);
        if (tick == 2580) assert(galaga_beam.phase == BEAM_TOW);
        if (tick == 2837) assert(galaga_pilot.loss == 2 && galaga_prompt.enabled[2] == 1);
        if (tick == 3680) assert(galaga_hits.rescuing && player[GALAGA_CAPTIVE] == 2);
        if (tick >= 3849 && tick < 4107) {
            assert(player[GALAGA_DUAL] && !galaga_hits.rescuing);
            assert(position[GALAGA_WINGMAN] == position[GALAGA_FIGHTER] + 15);
            wide += (galaga_prompt.attributes[GALAGA_FIRST_SHOT] & 8) != 0;
        }
        if (tick == 4107) {
            assert(wide && !player[GALAGA_DUAL] && !galaga_pilot.loss);
            assert(galaga_prompt.enabled[GALAGA_WINGMAN] == 8);
            assert(position[GALAGA_FIGHTER] && !galaga_front.reserves[0]);
        }
        if (tick == 4186) assert(galaga_pilot.loss == 1);
    }
    assert(galaga_session.phase == GALAGA_GAME_OVER);
    fprintf(stderr, "Capture, rescue, dual fire, split and final loss on 4288 ticks\n");
}

#include "routes.h"

static void rank_game(const uint8_t *table)
{
    galaga_reset();
    snapshot(0u, 0u);
    for (unsigned tick = 1; tick <= 12560; ++tick) {
        uint8_t action = rank_action(tick);
        galaga_frame(table, tick == 1, action);
        snapshot(tick == 1, action);
        if (tick == 11904) assert(galaga_session.phase == GALAGA_INITIALS);
        if (tick == 12559) assert(galaga_session.phase == GALAGA_FANFARE);
    }
    assert(player_score() == 20260 && galaga_session.phase == GALAGA_INSERT_COIN);
    assert(galaga_honors.names[0] == 12 && galaga_honors.names[1] == 11 && galaga_honors.names[2] == 42);
    fprintf(stderr, "Stage five, 20,260 points, initials and final chord passed on 12,560 ticks\n");
}


/* Revisit the exact surviving slots after each switch. Do not confuse
 * having zero reserves (one ship ready to play) with being eliminated. */
static void alternating_game(const uint8_t *table)
{
    uint8_t parked[2][48] = {{0}};
    unsigned switches = 0, stats = 0;
    galaga_reset();
    snapshot(0u, 0u);
    for (unsigned tick = 1; tick <= 7520; ++tick) {
        uint8_t credits = tick <= 2 ? tick : 0;
        uint8_t actions = turn_action(tick);
        uint8_t before = galaga_front.active_player;
        uint8_t old_phase = galaga_session.phase;
        galaga_frame(table, credits, actions);
        snapshot(credits, actions);
        uint8_t active = galaga_front.active_player;
        uint8_t phase = galaga_session.phase;
        if (before != active) ++switches;
        if (phase == GALAGA_LEAVE && old_phase != phase) {
            for (unsigned i = 0; i < 48; ++i)
                if (galaga_prompt.enabled[2*i] == 1)
                    parked[active][i] = 0x80 | galaga_prompt.code_color[2*i + 1];
        }
        if (phase == GALAGA_READY && old_phase == GALAGA_RETURN) {
            for (unsigned i = 0; i < 48; ++i) {
                uint8_t actual = galaga_prompt.enabled[2*i] == 1 ?
                    0x80 | galaga_prompt.code_color[2*i + 1] : 0;
                assert(parked[active][i] == actual);
            }
        }
        if (tick == 2837) assert(!active && galaga_pilot.loss == 2);
        if (tick == 2944) assert(!active && phase == GALAGA_READY && galaga_front.reserves[0] == 1);
        if (tick == 3680) {
            assert(active && phase == GALAGA_FLYING && galaga_swarm.entry);
            assert(galaga_front.reserves[0] == 2 && !galaga_front.reserves[1]);
            assert(galaga_start.formation[1] == 0x87 && galaga_prompt.enabled[2] == 0x80);
            assert(!galaga_start.player_one[GALAGA_CAPTURE_ACTIVE]);
            assert(galaga_start.player_two[GALAGA_CAPTURE_ACTIVE] && player_score() == 3900);
        }
        if (tick == 5184) {
            assert(!active && phase == GALAGA_FLYING && galaga_swarm.alive == 7);
            assert(galaga_prompt.enabled[2] == 1 && galaga_prompt.code_color[3] == 7);
            assert(galaga_start.player_one[GALAGA_CAPTURE_ACTIVE] && !galaga_front.reserves[0]);
            assert(galaga_start.player_one_tail[GALAGA_SHOTS_HIT] == 36);
            assert(galaga_start.player_one_tail[GALAGA_SHOTS_FIRED] == 67);
        }
        if (tick == 6272 || tick == 6656) {
            assert(active && phase == GALAGA_FLYING && galaga_swarm.alive == 15);
            assert(galaga_front.reserves[0] == (tick == 6272));
            assert(galaga_front.reserves[1] == GALAGA_ELIMINATED);
            assert(galaga_start.player_one_tail[GALAGA_SHOTS_HIT] == 28);
            assert(galaga_start.player_one_tail[GALAGA_SHOTS_FIRED] == 47);
        }
        if (phase == GALAGA_STATISTICS && old_phase != phase) {
            assert(active == stats && galaga_start.stage_delay == 14);
            assert(galaga_video[0x132] == (active ? 4 : 6) && galaga_video[0x112] == 7);
            assert(galaga_video[0x135] == (active ? 2 : 3) && galaga_video[0x115] == (active ? 8 : 6));
            ++stats;
        }
    }
    assert(switches == 3 && stats == 2 && galaga_session.phase == GALAGA_INSERT_COIN);
    assert(player_score() == 3900 && galaga_video[0x3e6] == 2 && galaga_video[0x3e5] == 5 &&
           galaga_video[0x3e4] == 2 && galaga_video[0x3e3] == 0);
    galaga_frame(table, 1u, 0u);
    snapshot(1u, 0u);
    galaga_frame(table, 0u, 0u);
    snapshot(0u, 0u);
    assert(!galaga_front.two_player && !galaga_front.active_player && !player_score());
    assert(galaga_front.reserves[0] == 2 && galaga_session.phase == GALAGA_START_WAIT);
    fprintf(stderr, "Two scores, parked captive, three switches, both results and solo restart passed\n");
}

/* Seed a tie only after each last ship is lost. P1 enters BAA, then
 * P2 inserts a coin while editing. The coin accepts AAA below P1 and
 * must still buy a game after the second result screen has cleared. */
static void paired_rankings(const uint8_t *table)
{
    galaga_reset();
    galaga_frame(table, 1u, 0u);
    galaga_frame(table, 2u, 0u);
    galaga_frame(table, 0u, 0u);
    for (unsigned seat = 0; seat < 2; ++seat) {
        for (unsigned frame = 0; frame < 12000 && galaga_session.phase != GALAGA_GAME_OVER; ++frame)
            galaga_frame(table, 0u, 0u);
        assert(galaga_session.phase == GALAGA_GAME_OVER && galaga_front.active_player == seat);
        unsigned units = seat ? 0x3e3 : 0x3f8;
        for (unsigned i = 0; i < 3; ++i) galaga_video[units + i] = 0;
        galaga_video[units + 3] = 5;
        galaga_video[units + 4] = 2;
        for (unsigned frame = 0; frame < 900; ++frame) {
            galaga_frame(table, 0u, 0u);
            if (galaga_session.phase == GALAGA_INITIALS && !galaga_honors.waiting) break;
        }
        assert(galaga_session.phase == GALAGA_INITIALS && galaga_honors.row == seat);
        if (!seat) {
            for (unsigned i = 0; i < 3; ++i) galaga_frame(table, 0u, EB_ACTION_RIGHT);
            for (unsigned i = 0; i < 3; ++i) {
                galaga_frame(table, 0u, EB_ACTION_PRIMARY);
                galaga_frame(table, 0u, 0u);
            }
            assert(galaga_honors.names[0] == 11 && galaga_honors.names[1] == 10 &&
                   galaga_honors.names[2] == 10);
        } else {
            galaga_frame(table, 1u, 0u);
            assert(galaga_session.phase == GALAGA_INSERT_COIN);
            assert(!galaga_front.requests[16] && !galaga_front.requests[12]);
        }
    }
    galaga_frame(table, 1u, 0u);
    assert(galaga_session.phase == GALAGA_PROMPT);
    galaga_frame(table, 0u, 0u);
    assert(galaga_session.phase == GALAGA_START_WAIT);
    assert(galaga_honors.names[0] == 11 && galaga_honors.names[3] == 10);
    assert(galaga_honors.scores[3] == 5 && galaga_honors.scores[9] == 5);
    galaga_reset();
    assert(galaga_honors.names[0] == 23 && galaga_honors.scores[3] == 0);
    fprintf(stderr, "Both ranked players, tied scores, coin during initials and reset passed\n");
}

/* Inject a destruction between the first two groups in every ordinary
 * stage. P2 starts its own first wave. When P1 returns, compare the saved
 * launch cursor and all remaining commands, including random insertions. */
static void interrupted_entry(const uint8_t *table)
{
    for (unsigned stage = 0; stage < 256; ++stage) {
        if ((stage & 3) == 3) continue;
        galaga_reset();
        galaga_front.mode = GALAGA_PLAYING;
        galaga_front.two_player = 1u;
        assert(galaga_begin_game(table, 2u));
        galaga_start.delay = 0u;
        assert(galaga_finish_start(table, 2u));
        galaga_start.player_one[GALAGA_STAGE_NUMBER] = (uint8_t)(stage - 1);
        galaga_announce_stage(table);
        galaga_ready(table);
        uint8_t *player = galaga_start.player_one;
        for (unsigned frame = 0; frame < 1000; ++frame) {
            galaga_frame(table, 0u, 0u);
            if (player[GALAGA_GROUP_NUMBER] && !galaga_flying && galaga_swarm.alive) break;
        }
        assert(galaga_swarm.entry && galaga_swarm.alive && player[GALAGA_GROUP_NUMBER] == 1);
        galaga_wave_t wave = galaga_wave;
        uint8_t cursor = player[GALAGA_WAVE_CURSOR];
        for (unsigned who = 0; who < 2; ++who) {
            galaga_prompt.position[GALAGA_FIGHTER] = 0u;
            galaga_pilot.loss = 1u;
            for (unsigned frame = 0; frame < 1000; ++frame) {
                galaga_frame(table, 0u, 0u);
                if (galaga_front.active_player != who && galaga_session.phase == GALAGA_FLYING) break;
            }
            assert(galaga_front.active_player != who && galaga_session.phase == GALAGA_FLYING);
            assert(galaga_front.reserves[0] == 2 - who);
            if (!who) {
                assert(player[GALAGA_STAGE_NUMBER] == 1);
                for (unsigned i = 0; i < 80; ++i) galaga_frame(table, 0u, 0u);
            }
        }
        assert(galaga_swarm.entry && player[GALAGA_STAGE_NUMBER] == stage);
        assert(player[GALAGA_WAVE_CURSOR] == cursor && player[GALAGA_GROUP_NUMBER] == 1);
        for (unsigned i = cursor; i < 128; ++i) {
            assert(wave.stream[i] == galaga_wave.stream[i]);
            if (wave.stream[i] == GALAGA_ENTRY_END) break;
        }
        galaga_prompt.position[GALAGA_FIGHTER] = 0u;
        for (unsigned i = 0; i < 5000 && (galaga_swarm.entry || galaga_swarm.alive != 40); ++i)
            galaga_frame(table, 0u, 0u);
        assert(galaga_swarm.alive == 40 && player[GALAGA_FORMED]);
    }
    fprintf(stderr, "192 interrupted P1 waves resumed after an independent P2 opening\n");
}

int main(void)
{
    static uint8_t image[16384];
    assert(fread(image, 1, sizeof image, stdin) == sizeof image);
    session(image + GALAGA_MESSAGE_TABLE, 1u);
    session(image + GALAGA_MESSAGE_TABLE, 2u);
    shot_reuse(image + GALAGA_MESSAGE_TABLE);
    rescue_game(image + GALAGA_MESSAGE_TABLE);
    attract_loop(image + GALAGA_MESSAGE_TABLE);
    alternating_game(image + GALAGA_MESSAGE_TABLE);
    rank_game(image + GALAGA_MESSAGE_TABLE);
    attract_interrupts(image + GALAGA_MESSAGE_TABLE);
    challenge_scores(image + GALAGA_MESSAGE_TABLE);
    stage_entries(image + GALAGA_MESSAGE_TABLE);
    paired_rankings(image + GALAGA_MESSAGE_TABLE);
    interrupted_entry(image + GALAGA_MESSAGE_TABLE);
    idle_game(image + GALAGA_MESSAGE_TABLE);
    return 0;
}
