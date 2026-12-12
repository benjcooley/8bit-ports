/* Test-only historical fixture views. These are serialization buffers, never
 * production game state. A bridge imports only the operation's original RAM
 * domain into arcade_game and exports that same domain. Historical player
 * records contain independent movement/collision subcases; inactive wire
 * domains deliberately remain untouched instead of becoming live mirrors.
 */

typedef struct {
    arcade_coord_t ghost_tile[4];      /* $4D0A..$4D11 */
    arcade_coord_t player_tile;        /* $4D39..$4D3A */
    arcade_coord_t player_step;        /* $4D1C..$4D1D */
    uint8_t direction[4];             /* $4D2C..$4D2F; each 0..3 */
    uint8_t mode;                     /* $4DC1; bit zero selects chase */
    uint8_t blinky_force_chase;        /* $4DB6; any nonzero value */
    uint8_t game_state;               /* $4E04; scatter requires value 3 */
} arcade_target_state_t;

typedef struct {
    arcade_coord_t pixel;              /* $4D00 + 2*ghost */
    arcade_coord_t tile;               /* $4D0A + 2*ghost: lookahead tile */
    arcade_coord_t pixel_tile;         /* $4D31 + 2*ghost */
    arcade_coord_t step;               /* $4D14 + 2*ghost */
    arcade_coord_t next_step;          /* $4D1E + 2*ghost */
    uint8_t direction;                 /* $4D28 + ghost; 0..3 */
    uint8_t next_direction;            /* $4D2C + ghost; 0..3 */
    uint8_t state;                     /* $4DA0 + ghost */
    uint8_t inactive;                  /* $4DAC + ghost */
    uint8_t frightened;                /* $4DA7 + ghost */
    uint8_t reverse_pending;           /* $4DB1 + ghost */
    uint8_t tunnel;                    /* $4D99 + ghost: sampled color == $1B */
    uint32_t normal_pattern;
    uint32_t frightened_pattern;
    uint32_t tunnel_pattern;
} arcade_ghost_motion_t;

typedef struct {
    uint8_t game_substate;             /* $4E02; reversal also commits at $22 */
    uint8_t dots_eaten;                /* $4E0E; remaining wraps as a byte */
    uint8_t clyde_state;               /* $4DA3, supplied from Clyde's state */
    uint8_t elroy1;                    /* $4DB6; any nonzero value is active */
    uint8_t elroy2;                    /* $4DB7 */
    uint8_t threshold1;                /* $4DBB */
    uint8_t threshold2;                /* $4DBC */
    uint32_t elroy1_pattern;           /* Original high word $4D52, low $4D54 */
    uint32_t elroy2_pattern;           /* Original high word $4D4E, low $4D50 */
} arcade_motion_rules_t;

typedef struct {
    uint8_t selected;                  /* $4DA4: selected collision */
    uint8_t house_pattern;             /* $4D94: rotate once per house call */
    uint8_t game_substate;             /* $4E02: direct reversal behavior */
    uint8_t dots_eaten;                /* $4E0E */
    uint8_t dots_snapshot;             /* $4D9E: last movement snapshot */
    uint8_t release_mode;              /* $4E12: nonzero uses global dots */
    uint8_t global_dots;               /* $4D9F */
    uint8_t release_dots[3];           /* $4E0F..11: Pinky, Inky, Clyde */
    uint8_t release_limits[3];         /* $4DB8..BA */
    uint16_t starvation_elapsed;      /* $4D97 */
    uint16_t starvation_limit;        /* $4D95 */
    uint8_t frightened;               /* $4DA6: global/player flag */
    uint16_t frightened_remaining;    /* $4DCB */
    uint8_t frightened_phase;         /* $4DC8 */
    uint8_t combo;                     /* $4DD0 */
    uint8_t player_color;              /* $4C0B */
    uint8_t sound_frightened;          /* $4EAC */
    uint8_t scatter_phase;            /* $4DC1 */
    uint16_t scatter_elapsed;         /* $4DC2: cumulative phase clock */
} arcade_lifecycle_t;

typedef struct {
    arcade_coord_t pixel;       /* $4D08, pixel row/column */
    arcade_coord_t tile;        /* $4D12, automatic-mode lookahead */
    arcade_coord_t pixel_tile;  /* $4D39, stored pixel-derived tile */
    arcade_coord_t step;        /* $4D1C, current movement vector */
    arcade_coord_t next_step;   /* $4D26, pending movement vector */
    uint8_t direction;          /* $4D30 */
    uint8_t next_direction;     /* $4D3C */
    uint8_t pause;              /* $4D9D; $FF permits speed processing */
    uint8_t dots_snapshot;      /* $4D9E */
    uint8_t suppress_interactions; /* $4DBF */
    uint32_t normal_pattern;    /* high word $4D46, low word $4D48 */
    uint32_t frightened_pattern;/* high word $4D4A, low word $4D4C */
} arcade_player_motion_t;

typedef struct {
    uint8_t frightened, dots_eaten, cabinet, current_player;
    uint8_t game_mode, game_state, input0, input1;
} arcade_player_rules_t;

typedef struct {
    arcade_coord_t ghost_tile[4]; /* Stored pixel-derived tiles $4D31..$4D38 */
    arcade_coord_t ghost_pixel[4];/* $4D00..$4D07 */
    uint8_t inactive[4], frightened[4];
    arcade_coord_t player_pixel, player_tile;
    uint8_t frightened_global, selected, lethal, combo, sound;
} arcade_collision_t;

typedef struct {
    arcade_coord_t pixel;              /* $4D08 */
    arcade_coord_t pixel_tile;         /* $4D39 */
    arcade_coord_t fruit_pixel;        /* $4DD2; only its row gates pickup */
    uint8_t fruit_points;              /* $4DD4; queued score-table index */
    uint8_t pause;                     /* $4D9D */
    uint8_t dots_eaten;                /* $4E0E */
    uint8_t release_mode;              /* $4E12 */
    uint8_t global_dots;               /* $4D9F */
    uint8_t ghost_state[3];            /* $4DA1..3: Pinky, Inky, Clyde */
    uint8_t release_dots[3];           /* $4E0F..11: Pinky, Inky, Clyde */
    uint16_t frightened_duration;      /* $4DBD */
    uint16_t frightened_remaining;     /* $4DCB */
    uint8_t frightened[5];             /* $4DA6..AA: player, then four ghosts */
    uint8_t reverse_pending[5];        /* $4DB1..B5: four ghosts, then player */
    uint8_t frightened_phase;          /* $4DC8 */
    uint8_t combo;                     /* $4DD0 */
    uint8_t ghost_sprite[4];           /* $4C02,$4C04,$4C06,$4C08 */
    uint8_t ghost_color[4];            /* $4C03,$4C05,$4C07,$4C09 */
    uint8_t sound_effects;             /* $4EBC */
    uint8_t sound_frightened;          /* $4EAC */
} arcade_interaction_t;

typedef struct {
    uint8_t player_score[2][3]; /* Low/middle/high at $4E80..82 and $4E84..86 */
    uint8_t extra_life[2];      /* $4E83/$4E87; bit zero records the award */
    uint8_t high_score[3];      /* $4E88..8A */
    uint8_t current_player;     /* $4E09; zero selects player one */
    uint8_t game_mode;          /* $4E00; one suppresses the entire score call */
    uint8_t bonus_threshold;    /* $4E71 */
    uint8_t lives;              /* $4E14 */
    uint8_t displayed_lives;    /* $4E15 */
    uint8_t sound_extra_life;   /* $4E9C */
} arcade_score_t;

typedef struct {
    arcade_ghost_motion_t ghosts[4];
    arcade_player_motion_t player;
    arcade_motion_rules_t motion;
    arcade_lifecycle_t life;
    uint8_t sprite[6];                 /* $4C02,$04,$06,$08,$0A,$0C */
    uint8_t ghost_color[4];            /* $4C03,$05,$07,$09 */
    uint8_t fruit_color;               /* $4C0D; player uses life.player_color */
    arcade_coord_t fruit_pixel;        /* $4DD2 */
    uint8_t difficulty_parameter;        /* $4DB0 */
    uint16_t frightened_duration;     /* $4DBD */
    uint16_t phase_thresholds[7];      /* $4D86..$4D93, cumulative */
} arcade_startup_t;

static void bridge_ghost_load(const arcade_ghost_motion_t *s, uint8_t id)
{
    arcade_game.ghost_pixel[id] = s->pixel;
    arcade_game.ghost_tile[id] = s->tile;
    arcade_game.ghost_pixel_tile[id] = s->pixel_tile;
    arcade_game.ghost_step[id] = s->step;
    arcade_game.ghost_next_step[id] = s->next_step;
    arcade_game.ghost_direction[id] = s->direction;
    arcade_game.ghost_next_direction[id] = s->next_direction;
    arcade_game.ghost_state[id] = s->state;
    arcade_game.ghost_inactive[id] = s->inactive;
    arcade_game.ghost_frightened[id] = s->frightened;
    arcade_game.reverse_pending[id] = s->reverse_pending;
    arcade_game.ghost_tunnel[id] = s->tunnel;
    arcade_game.ghost_patterns[id].normal = s->normal_pattern;
    arcade_game.ghost_patterns[id].frightened = s->frightened_pattern;
    arcade_game.ghost_patterns[id].tunnel = s->tunnel_pattern;
}

static void bridge_ghost_save(arcade_ghost_motion_t *s, uint8_t id)
{
    s->pixel = arcade_game.ghost_pixel[id];
    s->tile = arcade_game.ghost_tile[id];
    s->pixel_tile = arcade_game.ghost_pixel_tile[id];
    s->step = arcade_game.ghost_step[id];
    s->next_step = arcade_game.ghost_next_step[id];
    s->direction = arcade_game.ghost_direction[id];
    s->next_direction = arcade_game.ghost_next_direction[id];
    s->state = arcade_game.ghost_state[id];
    s->inactive = arcade_game.ghost_inactive[id];
    s->frightened = arcade_game.ghost_frightened[id];
    s->reverse_pending = arcade_game.reverse_pending[id];
    s->tunnel = arcade_game.ghost_tunnel[id];
    s->normal_pattern = arcade_game.ghost_patterns[id].normal;
    s->frightened_pattern = arcade_game.ghost_patterns[id].frightened;
    s->tunnel_pattern = arcade_game.ghost_patterns[id].tunnel;
}

static void bridge_motion_load(const arcade_motion_rules_t *s)
{
    arcade_game.game_substate = s->game_substate;
    arcade_game.dots_eaten = s->dots_eaten;
    arcade_game.elroy1 = s->elroy1;
    arcade_game.elroy2 = s->elroy2;
    arcade_game.threshold1 = s->threshold1;
    arcade_game.threshold2 = s->threshold2;
    arcade_game.player_patterns.elroy1 = s->elroy1_pattern;
    arcade_game.player_patterns.elroy2 = s->elroy2_pattern;
    arcade_game.ghost_state[ARCADE_CLYDE] = s->clyde_state;
}

static void bridge_motion_save(arcade_motion_rules_t *s)
{
    s->game_substate = arcade_game.game_substate;
    s->dots_eaten = arcade_game.dots_eaten;
    s->elroy1 = arcade_game.elroy1;
    s->elroy2 = arcade_game.elroy2;
    s->threshold1 = arcade_game.threshold1;
    s->threshold2 = arcade_game.threshold2;
    s->elroy1_pattern = arcade_game.player_patterns.elroy1;
    s->elroy2_pattern = arcade_game.player_patterns.elroy2;
    s->clyde_state = arcade_game.ghost_state[ARCADE_CLYDE];
}

static void bridge_life_load(const arcade_lifecycle_t *s)
{
    uint8_t i;
    arcade_game.selected = s->selected;
    arcade_game.house_pattern = s->house_pattern;
    arcade_game.game_substate = s->game_substate;
    arcade_game.dots_eaten = s->dots_eaten;
    arcade_game.dots_snapshot = s->dots_snapshot;
    arcade_game.release_mode = s->release_mode;
    arcade_game.global_dots = s->global_dots;
    arcade_game.starvation_elapsed = s->starvation_elapsed;
    arcade_game.starvation_limit = s->starvation_limit;
    arcade_game.frightened = s->frightened;
    arcade_game.frightened_remaining = s->frightened_remaining;
    arcade_game.frightened_phase = s->frightened_phase;
    arcade_game.combo = s->combo;
    arcade_game.sound_frightened = s->sound_frightened;
    arcade_game.scatter_phase = s->scatter_phase;
    arcade_game.scatter_elapsed = s->scatter_elapsed;
    arcade_game.sprites[4].color = s->player_color;
    for (i = 0u; i < 3u; ++i) {
        arcade_game.release_dots[i] = s->release_dots[i];
        arcade_game.release_limits[i] = s->release_limits[i];
    }

}

static void bridge_life_save(arcade_lifecycle_t *s)
{
    uint8_t i;
    s->selected = arcade_game.selected;
    s->house_pattern = arcade_game.house_pattern;
    s->game_substate = arcade_game.game_substate;
    s->dots_eaten = arcade_game.dots_eaten;
    s->dots_snapshot = arcade_game.dots_snapshot;
    s->release_mode = arcade_game.release_mode;
    s->global_dots = arcade_game.global_dots;
    s->starvation_elapsed = arcade_game.starvation_elapsed;
    s->starvation_limit = arcade_game.starvation_limit;
    s->frightened = arcade_game.frightened;
    s->frightened_remaining = arcade_game.frightened_remaining;
    s->frightened_phase = arcade_game.frightened_phase;
    s->combo = arcade_game.combo;
    s->sound_frightened = arcade_game.sound_frightened;
    s->scatter_phase = arcade_game.scatter_phase;
    s->scatter_elapsed = arcade_game.scatter_elapsed;
    s->player_color = arcade_game.sprites[4].color;
    for (i = 0u; i < 3u; ++i) {
        s->release_dots[i] = arcade_game.release_dots[i];
        s->release_limits[i] = arcade_game.release_limits[i];
    }

}

static void bridge_player_load(const arcade_player_motion_t *s)
{
    arcade_game.player_pixel = s->pixel;
    arcade_game.player_tile = s->tile;
    arcade_game.player_pixel_tile = s->pixel_tile;
    arcade_game.player_step = s->step;
    arcade_game.player_next_step = s->next_step;
    arcade_game.player_direction = s->direction;
    arcade_game.player_next_direction = s->next_direction;
    arcade_game.player_pause = s->pause;
    arcade_game.player_patterns.normal = s->normal_pattern;
    arcade_game.player_patterns.frightened = s->frightened_pattern;
    arcade_game.dots_snapshot = s->dots_snapshot;
    arcade_game.suppress_interactions = s->suppress_interactions;
}

static void bridge_player_save(arcade_player_motion_t *s)
{
    s->pixel = arcade_game.player_pixel;
    s->tile = arcade_game.player_tile;
    s->pixel_tile = arcade_game.player_pixel_tile;
    s->step = arcade_game.player_step;
    s->next_step = arcade_game.player_next_step;
    s->direction = arcade_game.player_direction;
    s->next_direction = arcade_game.player_next_direction;
    s->pause = arcade_game.player_pause;
    s->normal_pattern = arcade_game.player_patterns.normal;
    s->frightened_pattern = arcade_game.player_patterns.frightened;
    s->dots_snapshot = arcade_game.dots_snapshot;
    s->suppress_interactions = arcade_game.suppress_interactions;
}

static void bridge_rules_load(const arcade_player_rules_t *s)
{
    arcade_game.frightened = s->frightened;
    arcade_game.dots_eaten = s->dots_eaten;
    arcade_game.cabinet = s->cabinet;
    arcade_game.current_player = s->current_player;
    arcade_game.game_mode = s->game_mode;
    arcade_game.game_state = s->game_state;
    arcade_game.input0 = s->input0;
    arcade_game.input1 = s->input1;
}



static void bridge_collision_load(const arcade_collision_t *s)
{
    uint8_t i;
    arcade_game.player_pixel = s->player_pixel;
    arcade_game.player_pixel_tile = s->player_tile;
    arcade_game.frightened = s->frightened_global;
    arcade_game.selected = s->selected;
    arcade_game.lethal = s->lethal;
    arcade_game.combo = s->combo;
    arcade_game.sound_effects = s->sound;
    for (i = 0u; i < 4u; ++i) {
        arcade_game.ghost_pixel_tile[i] = s->ghost_tile[i];
        arcade_game.ghost_pixel[i] = s->ghost_pixel[i];
        arcade_game.ghost_inactive[i] = s->inactive[i];
        arcade_game.ghost_frightened[i] = s->frightened[i];
    }

}

static void bridge_collision_save(arcade_collision_t *s)
{
    uint8_t i;
    s->player_pixel = arcade_game.player_pixel;
    s->player_tile = arcade_game.player_pixel_tile;
    s->frightened_global = arcade_game.frightened;
    s->selected = arcade_game.selected;
    s->lethal = arcade_game.lethal;
    s->combo = arcade_game.combo;
    s->sound = arcade_game.sound_effects;
    for (i = 0u; i < 4u; ++i) {
        s->ghost_tile[i] = arcade_game.ghost_pixel_tile[i];
        s->ghost_pixel[i] = arcade_game.ghost_pixel[i];
        s->inactive[i] = arcade_game.ghost_inactive[i];
        s->frightened[i] = arcade_game.ghost_frightened[i];
    }

}

static void bridge_interaction_load(const arcade_interaction_t *s)
{
    uint8_t i;
    arcade_game.player_pixel = s->pixel;
    arcade_game.player_pixel_tile = s->pixel_tile;
    arcade_game.player_pause = s->pause;
    arcade_game.frightened = s->frightened[0];
    arcade_game.fruit_pixel = s->fruit_pixel;
    arcade_game.fruit_points = s->fruit_points;
    arcade_game.dots_eaten = s->dots_eaten;
    arcade_game.release_mode = s->release_mode;
    arcade_game.global_dots = s->global_dots;
    arcade_game.frightened_duration = s->frightened_duration;
    arcade_game.frightened_remaining = s->frightened_remaining;
    arcade_game.frightened_phase = s->frightened_phase;
    arcade_game.combo = s->combo;
    arcade_game.sound_effects = s->sound_effects;
    arcade_game.sound_frightened = s->sound_frightened;
    for (i = 0u; i < 3u; ++i) {
        arcade_game.ghost_state[i+1u] = s->ghost_state[i];
        arcade_game.release_dots[i] = s->release_dots[i];
    }
    for (i = 0u; i < 4u; ++i) {
        arcade_game.ghost_frightened[i] = s->frightened[i+1u];
        arcade_game.sprites[i].image = s->ghost_sprite[i];
        arcade_game.sprites[i].color = s->ghost_color[i];
    }
    for (i = 0u; i < 5u; ++i) {
        arcade_game.reverse_pending[i] = s->reverse_pending[i];
    }

}

static void bridge_interaction_save(arcade_interaction_t *s)
{
    uint8_t i;
    s->pixel = arcade_game.player_pixel;
    s->pixel_tile = arcade_game.player_pixel_tile;
    s->pause = arcade_game.player_pause;
    s->frightened[0] = arcade_game.frightened;
    s->fruit_pixel = arcade_game.fruit_pixel;
    s->fruit_points = arcade_game.fruit_points;
    s->dots_eaten = arcade_game.dots_eaten;
    s->release_mode = arcade_game.release_mode;
    s->global_dots = arcade_game.global_dots;
    s->frightened_duration = arcade_game.frightened_duration;
    s->frightened_remaining = arcade_game.frightened_remaining;
    s->frightened_phase = arcade_game.frightened_phase;
    s->combo = arcade_game.combo;
    s->sound_effects = arcade_game.sound_effects;
    s->sound_frightened = arcade_game.sound_frightened;
    for (i = 0u; i < 3u; ++i) {
        s->ghost_state[i] = arcade_game.ghost_state[i+1u];
        s->release_dots[i] = arcade_game.release_dots[i];
    }
    for (i = 0u; i < 4u; ++i) {
        s->frightened[i+1u] = arcade_game.ghost_frightened[i];
        s->ghost_sprite[i] = arcade_game.sprites[i].image;
        s->ghost_color[i] = arcade_game.sprites[i].color;
    }
    for (i = 0u; i < 5u; ++i) {
        s->reverse_pending[i] = arcade_game.reverse_pending[i];
    }

}

static void bridge_score_load(const arcade_score_t *s)
{
    uint8_t i, j;
    arcade_game.current_player = s->current_player;
    arcade_game.game_mode = s->game_mode;
    arcade_game.bonus_threshold = s->bonus_threshold;
    arcade_game.lives = s->lives;
    arcade_game.displayed_lives = s->displayed_lives;
    arcade_game.sound_extra_life = s->sound_extra_life;
    for (i=0u;i<3u;++i) arcade_game.high_score[i] = s->high_score[i];
    for (i=0u;i<2u;++i) {
        arcade_game.scores[i].extra_life=s->extra_life[i];
        for(j=0u;j<3u;++j) arcade_game.scores[i].digits[j]=s->player_score[i][j];
    }
}

static void bridge_score_save(arcade_score_t *s)
{
    uint8_t i, j;
    s->current_player = arcade_game.current_player;
    s->game_mode = arcade_game.game_mode;
    s->bonus_threshold = arcade_game.bonus_threshold;
    s->lives = arcade_game.lives;
    s->displayed_lives = arcade_game.displayed_lives;
    s->sound_extra_life = arcade_game.sound_extra_life;
    for (i=0u;i<3u;++i) s->high_score[i] = arcade_game.high_score[i];
    for (i=0u;i<2u;++i) {
        s->extra_life[i]=arcade_game.scores[i].extra_life;
        for(j=0u;j<3u;++j) s->player_score[i][j]=arcade_game.scores[i].digits[j];
    }
}

static void bridge_startup_load(const arcade_startup_t *s)
{
    uint8_t i;
    for(i=0u;i<4u;++i) bridge_ghost_load(&s->ghosts[i],i);
    bridge_motion_load(&s->motion);
    bridge_life_load(&s->life);
    bridge_player_load(&s->player);
    for(i=0u;i<6u;++i) arcade_game.sprites[i].image=s->sprite[i];
    for(i=0u;i<4u;++i) arcade_game.sprites[i].color=s->ghost_color[i];
    for(i=0u;i<7u;++i) arcade_game.phase_thresholds.values[i]=s->phase_thresholds[i];
    arcade_game.sprites[5].color=s->fruit_color;
    arcade_game.fruit_pixel=s->fruit_pixel;
    arcade_game.difficulty_parameter=s->difficulty_parameter;
    arcade_game.frightened_duration=s->frightened_duration;
}

static void bridge_startup_save(arcade_startup_t *s)
{
    uint8_t i;
    for(i=0u;i<4u;++i) bridge_ghost_save(&s->ghosts[i],i);
    bridge_motion_save(&s->motion);
    bridge_life_save(&s->life);
    bridge_player_save(&s->player);
    for(i=0u;i<6u;++i) s->sprite[i]=arcade_game.sprites[i].image;
    for(i=0u;i<4u;++i) s->ghost_color[i]=arcade_game.sprites[i].color;
    for(i=0u;i<7u;++i) s->phase_thresholds[i]=arcade_game.phase_thresholds.values[i];
    s->fruit_color=arcade_game.sprites[5].color;
    s->fruit_pixel=arcade_game.fruit_pixel;
    s->difficulty_parameter=arcade_game.difficulty_parameter;
    s->frightened_duration=arcade_game.frightened_duration;
}

/* Nonselected actor fields are observable state, even when absent from an
 * older one-actor wire record. Distinct sentinels expose accidental identity
 * dispatch or writes through the wrong fixed field. */
static void bridge_actor_seed(void)
{
    arcade_ghost_motion_t value;
    uint8_t id;
    for(id=0u;id<4u;++id) {
        memset(&value,(int)(0x50u+id*0x11u),sizeof value);
        bridge_ghost_load(&value,id);
    }
}
static void bridge_actor_snapshot(arcade_ghost_motion_t values[4])
{
    uint8_t id;
    memset(values,0,4u*sizeof values[0]);
    for(id=0u;id<4u;++id) bridge_ghost_save(&values[id],id);
}
static uint8_t bridge_actor_equal(const arcade_ghost_motion_t *a,const arcade_ghost_motion_t *b)
{
    return (uint8_t)(a->pixel.row==b->pixel.row &&
        a->pixel.column==b->pixel.column &&
        a->tile.row==b->tile.row &&
        a->tile.column==b->tile.column &&
        a->pixel_tile.row==b->pixel_tile.row &&
        a->pixel_tile.column==b->pixel_tile.column &&
        a->step.row==b->step.row &&
        a->step.column==b->step.column &&
        a->next_step.row==b->next_step.row &&
        a->next_step.column==b->next_step.column &&
        a->direction==b->direction &&
        a->next_direction==b->next_direction &&
        a->state==b->state &&
        a->inactive==b->inactive &&
        a->frightened==b->frightened &&
        a->reverse_pending==b->reverse_pending &&
        a->tunnel==b->tunnel &&
        a->normal_pattern==b->normal_pattern &&
        a->frightened_pattern==b->frightened_pattern &&
        a->tunnel_pattern==b->tunnel_pattern);
}
static void bridge_actor_check(const arcade_ghost_motion_t before[4],uint8_t selected,uint8_t target)
{
    arcade_ghost_motion_t actual[4],expected;
    uint8_t id;
    bridge_actor_snapshot(actual);
    for(id=0u;id<4u;++id) {
        if(id==selected&&target==0u) continue;
        expected=before[id];
        if(id==selected) {
            expected.next_step=actual[id].next_step;
            expected.next_direction=actual[id].next_direction;
        }
        if(bridge_actor_equal(&actual[id],&expected)==0u) {
            fprintf(stderr,"fixed actor %u changed unrelated actor %u (target=%u)\n",selected,id,target);
            abort();
        }
    }
}
static void bridge_move_fixed(uint8_t id, uint8_t pixel, uint8_t turn)
{
    switch(id) {
    case ARCADE_BLINKY: arcade_move_blinky(pixel,turn); break;
    case ARCADE_PINKY: arcade_move_pinky(pixel,turn); break;
    case ARCADE_INKY: arcade_move_inky(pixel,turn); break;
    case ARCADE_CLYDE: arcade_move_clyde(pixel,turn); break;
    default: abort();
    }
}
static void bridge_reverse_fixed(uint8_t id)
{
    switch(id) {
    case ARCADE_BLINKY: arcade_reverse_blinky(); break;
    case ARCADE_PINKY: arcade_reverse_pinky(); break;
    case ARCADE_INKY: arcade_reverse_inky(); break;
    case ARCADE_CLYDE: arcade_reverse_clyde(); break;
    default: abort();
    }
}
static void bridge_target_load(const arcade_target_state_t *s)
{
    uint8_t i;
    for(i=0u;i<4u;++i) {
        arcade_game.ghost_tile[i]=s->ghost_tile[i];
        arcade_game.ghost_next_direction[i]=s->direction[i];
    }
    arcade_game.player_pixel_tile=s->player_tile;
    arcade_game.player_step=s->player_step;
    arcade_game.scatter_phase=s->mode;
    arcade_game.elroy1=s->blinky_force_chase;
    arcade_game.game_state=s->game_state;
}
/* Steering tests supply a sparse tile window, including synthetic byte
 * coordinates outside the ordinary screen. Keep addresses and read order
 * visible so the boundary can be compared with original $2998 accesses. */
static uint8_t bridge_neighbors_active,bridge_neighbor_values[4],bridge_neighbor_read_count;
static uint16_t bridge_neighbor_addresses[4],bridge_neighbor_reads[4];
static void bridge_neighbors_install(arcade_coord_t position,const uint8_t tiles[4])
{
    uint8_t direction;
    bridge_neighbors_active=1u;bridge_neighbor_read_count=0u;
    for(direction=0u;direction<4u;++direction) {
        bridge_neighbor_addresses[direction]=arcade_tile_address(
            arcade_add_coord(position,arcade_steps[direction]));
        bridge_neighbor_values[direction]=tiles[direction];
    }
}
static void bridge_target_fixed(uint8_t id,const uint8_t tiles[4])
{
    bridge_neighbors_install(arcade_game.ghost_tile[id],tiles);
    switch(id) {
    case ARCADE_BLINKY: arcade_target_blinky(); break;
    case ARCADE_PINKY: arcade_target_pinky(); break;
    case ARCADE_INKY: arcade_target_inky(); break;
    case ARCADE_CLYDE: arcade_target_clyde(); break;
    default: abort();
    }
    bridge_neighbors_active=0u;
}
static arcade_coord_t bridge_ghost_target(const arcade_target_state_t *s,uint8_t id)
{
    static const uint8_t blocked[4]={0xc0u,0xc0u,0xc0u,0xc0u};
    arcade_ghost_motion_t before[4];
    bridge_actor_seed();bridge_target_load(s);bridge_actor_snapshot(before);
    bridge_target_fixed(id,blocked);bridge_actor_check(before,id,1u);
    return arcade_game.steering_target;
}
static uint8_t bridge_dispatch_ghost(const arcade_target_state_t *s,
    const arcade_task_event_t *event,const uint8_t tiles[4],arcade_steering_t *result)
{
    uint8_t handled,id;
    arcade_ghost_motion_t before[4];
    bridge_actor_seed();bridge_target_load(s);arcade_game.event=*event;bridge_actor_snapshot(before);
    bridge_neighbor_read_count=0u;
    if(event->kind==ARCADE_QUEUED_TASK && event->command>=8u && event->command<=11u)
        bridge_neighbors_install(arcade_game.ghost_tile[event->command-8u],tiles);
    handled=arcade_dispatch_ghost();
    bridge_neighbors_active=0u;
    if(handled!=0u) {
        id=(uint8_t)(event->command-8u);
        bridge_actor_check(before,id,1u);
        result->target=arcade_game.steering_target;
        result->step=arcade_game.ghost_next_step[id];
        result->direction=arcade_game.ghost_next_direction[id];
        result->distance_squared=arcade_game.steering_distance;
    }
    if(handled==0u) bridge_actor_check(before,255u,0u);
    return handled;
}
static void bridge_queue_init(arcade_task_queue_t *q)
{ arcade_game.queue=*q;arcade_queue_init();*q=arcade_game.queue; }
static void bridge_queue_push(arcade_task_queue_t *q,uint8_t c,uint8_t p)
{ arcade_game.queue=*q;arcade_queue_push(c,p);*q=arcade_game.queue; }
static uint8_t bridge_queue_pop(arcade_task_queue_t *q,arcade_task_event_t *e)
{ uint8_t r;arcade_game.queue=*q;arcade_game.event=*e;r=arcade_queue_pop();*q=arcade_game.queue;*e=arcade_game.event;return r; }
static void bridge_clock_tick(arcade_clock_t *c)
{ arcade_game.clock=*c;arcade_clock_tick();*c=arcade_game.clock; }
static uint8_t bridge_timed_add(arcade_timed_task_t t[16],uint8_t a,uint8_t b,uint8_t c)
{ uint8_t r;memcpy(arcade_game.timers,t,sizeof arcade_game.timers);r=arcade_timed_add(a,b,c);memcpy(t,arcade_game.timers,sizeof arcade_game.timers);return r; }
static void bridge_timed_begin(arcade_timed_scan_t *s,const arcade_clock_t *c)
{ arcade_game.scan=*s;arcade_game.clock=*c;arcade_timed_begin();*s=arcade_game.scan; }
static uint8_t bridge_timed_next(arcade_timed_task_t t[16],arcade_timed_scan_t *s,arcade_task_event_t *e)
{ uint8_t r;memcpy(arcade_game.timers,t,sizeof arcade_game.timers);arcade_game.scan=*s;arcade_game.event=*e;r=arcade_timed_next();memcpy(t,arcade_game.timers,sizeof arcade_game.timers);*s=arcade_game.scan;*e=arcade_game.event;return r; }
static void bridge_ghost_move(arcade_ghost_motion_t *g,uint8_t id,
    arcade_motion_rules_t *r,arcade_task_queue_t *q,uint8_t pixel,uint8_t turn)
{
    arcade_ghost_motion_t before[4];
    bridge_actor_seed();bridge_motion_load(r);bridge_ghost_load(g,id);arcade_game.queue=*q;
    bridge_actor_snapshot(before);
    bridge_move_fixed(id,pixel,turn);bridge_actor_check(before,id,0u);
    bridge_ghost_save(g,id);bridge_motion_save(r);*q=arcade_game.queue;
}
static void bridge_reverse_ghost(arcade_ghost_motion_t *g,uint8_t substate,uint8_t id)
{
    arcade_ghost_motion_t before[4];
    bridge_actor_seed();bridge_ghost_load(g,id);arcade_game.game_substate=substate;
    bridge_actor_snapshot(before);bridge_reverse_fixed(id);bridge_actor_check(before,id,0u);
    bridge_ghost_save(g,id);
}
static void bridge_elroy_update(arcade_motion_rules_t *r)
{ bridge_motion_load(r);arcade_elroy_update();bridge_motion_save(r); }
static uint16_t bridge_player_turn_address(const arcade_player_motion_t *p,const arcade_player_rules_t *r)
{ bridge_player_load(p);bridge_rules_load(r);return arcade_player_turn_address(); }
static uint16_t bridge_player_forward_address(const arcade_player_motion_t *p)
{ bridge_player_load(p);return arcade_player_forward_address(); }
static uint8_t bridge_player_move(arcade_player_motion_t *p,const arcade_player_rules_t *r,arcade_task_queue_t *q,uint8_t t,uint8_t f)
{ uint8_t result;bridge_player_load(p);bridge_rules_load(r);arcade_game.queue=*q;result=arcade_player_move(t,f);bridge_player_save(p);*q=arcade_game.queue;return result; }
static uint8_t bridge_collide_tiles(arcade_collision_t *s,uint8_t *parameter)
{ uint8_t r;bridge_collision_load(s);r=arcade_collide_tiles();bridge_collision_save(s);if(r!=0u)*parameter=(uint8_t)(arcade_game.combo+1u);return r; }
static uint8_t bridge_collide_pixels(arcade_collision_t *s,uint8_t *parameter)
{ uint8_t r;bridge_collision_load(s);r=arcade_collide_pixels();bridge_collision_save(s);if(r!=0u)*parameter=(uint8_t)(arcade_game.combo+1u);return r; }
static void bridge_collision_finish(arcade_collision_t *s)
{ bridge_collision_load(s);arcade_collision_finish();bridge_collision_save(s); }
static void bridge_player_interact(arcade_interaction_t *s,arcade_task_queue_t *q,arcade_timed_task_t t[16],uint8_t *tile)
{ bridge_interaction_load(s);arcade_game.queue=*q;memcpy(arcade_game.timers,t,sizeof arcade_game.timers);arcade_player_interact(tile);bridge_interaction_save(s);*q=arcade_game.queue;memcpy(t,arcade_game.timers,sizeof arcade_game.timers); }

static void bridge_fruit_clear(arcade_interaction_t *s)
{ bridge_interaction_load(s);arcade_fruit_clear();bridge_interaction_save(s); }

static void bridge_release_dot(arcade_interaction_t *s)
{ bridge_interaction_load(s);arcade_release_dot();bridge_interaction_save(s); }

static void bridge_energize(arcade_interaction_t *s)
{ bridge_interaction_load(s);arcade_energize();bridge_interaction_save(s); }

/* The production renderer performs direct platform writes. Only this test
 * hook records those effects for the unchanged historical fixture format. */
typedef struct {
    uint8_t count;
    uint16_t address[32];
    uint8_t value[32];
} arcade_video_writes_t;
static arcade_video_writes_t *bridge_video_capture;
typedef struct { uint16_t address; uint8_t value,kind,state[34]; } maze_access_t;
static uint8_t test_maze_active,test_video_tiles[1024];
static uint16_t test_maze_access_count;
static maze_access_t test_maze_access[600];
static void test_maze_capture(uint16_t address,uint8_t value,uint8_t kind)
{
    maze_access_t *a;
    if(test_maze_access_count>=600u||address<0x4000u||address>=0x4400u)abort();
    a=&test_maze_access[test_maze_access_count++];a->address=address;a->value=value;a->kind=kind;
    memcpy(a->state,arcade_game.pellet_bits,30u);memcpy(a->state+30u,arcade_game.energizer_tiles,4u);
}
static uint8_t test_video_read(uint16_t address)
{
    uint8_t value;
    if(bridge_neighbors_active!=0u) {
        uint8_t direction;
        if(bridge_neighbor_read_count>=4u)abort();
        bridge_neighbor_reads[bridge_neighbor_read_count++]=address;
        for(direction=0u;direction<4u;++direction)
            if(bridge_neighbor_addresses[direction]==address)return bridge_neighbor_values[direction];
        abort();
    }
    if(test_maze_active==0u||address<0x4000u||address>=0x4400u)abort();
    value=test_video_tiles[address-0x4000u];test_maze_capture(address,value,2u);return value;
}
static void test_video_write(uint16_t address,uint8_t value)
{
    uint8_t i;
    if(test_maze_active!=0u) {
        test_maze_capture(address,value,1u);test_video_tiles[address-0x4000u]=value;return;
    }
    if(bridge_video_capture==NULL||bridge_video_capture->count>=32u) abort();
    i=bridge_video_capture->count++;
    bridge_video_capture->address[i]=address;
    bridge_video_capture->value[i]=value;
}
static void bridge_video_begin(arcade_video_writes_t *writes)
{ bridge_video_capture=writes;writes->count=0u; }
static void bridge_draw_score(const uint8_t score[3],uint16_t address,arcade_video_writes_t *writes)
{ uint8_t i;for(i=0u;i<3u;++i)arcade_game.scores[0].digits[i]=score[i];bridge_video_begin(writes);arcade_draw_score(0u,address);bridge_video_capture=NULL; }
static void bridge_draw_lives(uint8_t count,arcade_video_writes_t *writes)
{ bridge_video_begin(writes);arcade_draw_lives(count);bridge_video_capture=NULL; }

static uint8_t bridge_score(arcade_score_t *s,uint8_t index,arcade_video_writes_t *writes)
{ uint8_t r;bridge_score_load(s);bridge_video_begin(writes);r=arcade_score(index);bridge_video_capture=NULL;bridge_score_save(s);return r; }
static void bridge_score_award(arcade_score_t *s,uint16_t award,arcade_video_writes_t *writes)
{ bridge_score_load(s);bridge_video_begin(writes);arcade_score_award(award);bridge_video_capture=NULL;bridge_score_save(s); }
static void bridge_lifecycle_load(const arcade_ghost_motion_t g[4],const arcade_lifecycle_t *l)
{ uint8_t i;for(i=0u;i<4u;++i)bridge_ghost_load(&g[i],i);bridge_life_load(l); }
static void bridge_lifecycle_save(arcade_ghost_motion_t g[4],arcade_lifecycle_t *l)
{ uint8_t i;for(i=0u;i<4u;++i)bridge_ghost_save(&g[i],i);bridge_life_save(l); }
static void bridge_release_check(arcade_ghost_motion_t g[4],arcade_lifecycle_t *l,uint8_t id)
{ bridge_lifecycle_load(g,l);if(id==1u)arcade_release_pinky();else if(id==2u)arcade_release_inky();else if(id==3u)arcade_release_clyde();else abort();bridge_lifecycle_save(g,l); }

static void bridge_starvation_tick(arcade_ghost_motion_t g[4],arcade_lifecycle_t *l)
{ bridge_lifecycle_load(g,l);arcade_starvation_tick();bridge_lifecycle_save(g,l); }

static void bridge_house_step(arcade_ghost_motion_t g[4],arcade_lifecycle_t *l)
{ bridge_lifecycle_load(g,l);arcade_house_step();bridge_lifecycle_save(g,l); }

static void bridge_frightened_tick(arcade_ghost_motion_t g[4],arcade_lifecycle_t *l)
{ bridge_lifecycle_load(g,l);arcade_frightened_tick();bridge_lifecycle_save(g,l); }

static uint16_t bridge_phase_begin(arcade_lifecycle_t *l)
{ uint16_t r;bridge_life_load(l);r=arcade_phase_begin();bridge_life_save(l);return r; }
static void bridge_phase_finish(arcade_ghost_motion_t g[4],arcade_lifecycle_t *l,uint16_t threshold)
{ bridge_lifecycle_load(g,l);arcade_phase_finish(threshold);bridge_lifecycle_save(g,l); }
static void bridge_actor_init(arcade_startup_t *s,uint8_t parameter)
{ bridge_startup_load(s);arcade_actor_init(parameter);bridge_startup_save(s); }
static void bridge_house_seed(arcade_startup_t *s,uint8_t parameter)
{ bridge_startup_load(s);arcade_house_seed(parameter);bridge_startup_save(s); }
static uint8_t bridge_difficulty_setup(arcade_startup_t *s,uint8_t parameter,uint8_t sample)
{ uint8_t r;bridge_startup_load(s);r=arcade_difficulty_setup(parameter,sample);bridge_startup_save(s);return r; }
