/*
 * Impossible Mission (Epyx / Dennis Caswell, 1984), Commodore 64.
 * Portable cc8b C99 translation of the core RNG, 6-hour BCD game clock,
 * frame scheduler, procedural 32-room underground complex generator,
 * 9-card punchcard & 36-piece puzzle generator, furniture item distributor,
 * puzzle piece flip primitives, and elevator/pocket-computer screen routines.
 *
 * Addresses in comments refer to the unpacked C64 image ($0800..$FBFF, cold
 * entry $38D2). Platform adapters own display, sound, speech and input.
 * The same source compiles with GCC, Clang and cc8b for
 * 6502 (Commander X16 / C64) and Z80.
 */
#include <stdint.h>
#include <cc8b.h>
#include <cc8b_hw_audio.h>
#include <eightbit_contracts.h>

/* Simulation uses packed 40-column planes. Only the adapter writes use
 * the target's tile map pitch. */
#define TILE_STRIDE EB_HW_TILE_STRIDE(40u)

enum {
    IM_SCREEN_COLS = 40u,
    IM_SCREEN_STRIDE = IM_SCREEN_COLS,
    IM_SCREEN_ROWS = 25u,
    IM_SCREEN_BYTES = IM_SCREEN_ROWS * IM_SCREEN_STRIDE,
    IM_SPEECH_LANE = 0u,
    IM_SPRITE_COUNT = 8u,
    IM_JOY_UP = 0x01u,
    IM_JOY_DOWN = 0x02u,
    IM_JOY_LEFT = 0x04u,
    IM_JOY_RIGHT = 0x08u,
    IM_JOY_FIRE = 0x10u,
    IM_MAP_ROWS = 6u,
    IM_MAP_STRIDE = 136u,
    IM_MAP_BYTES = 816u,
    IM_GRID_COLS = 9u,
    IM_GRID_BYTES = 54u,
    IM_ROOM_COUNT = 32u,
    IM_CARD_COUNT = 9u,
    IM_CARD_BYTES = 144u,
    IM_CARDS_TOTAL = 1296u,
    IM_PIECE_COUNT = 36u,
    IM_PIECE_SLOTS = 6u,
    IM_WORK_BYTES = 864u,
    IM_FURN_UNIQUE = 126u,
    IM_ROOM_HEAP_SIZE = 3764u,
    IM_ITEM_EMPTY = 0xffu,
    IM_ITEM_LIFT = 0xfcu,
    IM_ITEM_SNOOZE = 0xfdu,
    IM_BLANK_TILE = 0x53u,
    IM_DEATH_NONE = 0x00u,
    IM_DEATH_ENEMY = 0x01u,
    IM_DEATH_FALL = 0x02u,
    IM_DEATH_LIFT = 0x03u,
    IM_DEATH_TIMEOUT = 0xffu,
    IM_TERM_RESET_LIFTS = 0x00u,
    IM_TERM_SNOOZE_ROBOTS = 0x01u,
    IM_TERM_LOG_OFF = 0x02u,
    IM_COMBINE_OK = 0x00u,
    IM_COMBINE_COLOR_MISMATCH = 0x01u,
    IM_COMBINE_OVERLAP = 0x02u,
    IM_COMBINE_SOLVED = 0x03u,
    IM_COMBINE_ALREADY_SOLVED = 0x04u
};

/* Game objects share eight slots. One array per field keeps indexed
 * loads small. Each mask uses bit i for slot i. Adapters map the game's
 * image and palette IDs to their own graphics storage. */
typedef struct {
    uint8_t x_lo[IM_SPRITE_COUNT];
    uint8_t y[IM_SPRITE_COUNT];
    uint8_t image[IM_SPRITE_COUNT];
    uint8_t color[IM_SPRITE_COUNT];
    uint8_t x_msb;      /* Ninth X bit for each slot */
    uint8_t enabled;
    uint8_t multicolor;
    uint8_t expand_x;
    uint8_t expand_y;
    uint8_t flip_x;
} im_sprites_t;

static const uint8_t im_bit_mask[8] = {
    0x01u, 0x02u, 0x04u, 0x08u, 0x10u, 0x20u, 0x40u, 0x80u
};

/* Hot game state (kept well under 256 bytes for 6502 zero-page placement).
 * Comments list the corresponding C64 zero-page addresses. Platform-specific
 * video, sprite hardware registers, and audio synthesis live in adapters. */
typedef struct {
    uint8_t in_room;        /* $1A: 0 = elevator/corridor, nonzero = inside room */
    uint8_t shaft_phase;    /* $1B: 0..2 elevator cable phase */
    uint8_t shaft_step;     /* $1C: 0..5 sub-row elevator counter */
    uint8_t top_cap;        /* $1D: nonzero when shaft top cap is drawn */
    uint8_t bot_cap;        /* $1E: nonzero when shaft bottom cap is drawn */
    uint8_t corr_row[2];    /* $1F..$20: corridor scroll state (0=right, 1=left) */
    uint8_t bg1_color;      /* $21: active playfield accent color 1 */
    uint8_t bg2_color;      /* $22: active playfield accent color 2 */
    uint8_t corr_color[2];  /* $23..$24: corridor wall color (0=right, 1=left) */
    uint8_t elev_pitch_a;   /* $25: logical elevator motor pitch A (0..$20) */
    uint8_t elev_pitch_b;   /* $26: logical elevator motor pitch B (0..$18) */
    uint8_t elev_x;         /* $27: elevator horizontal map coordinate ($6B init) */
    uint8_t elev_y;         /* $28: elevator vertical map coordinate ($B8 init) */
    uint8_t tick_aux;       /* $3E: secondary frame counter incremented per tick */
    uint8_t agent_pose;     /* $3F: agent animation pose 0..27 ($0E standing) */
    uint8_t speed_val;      /* $40: timing scalar ($03) */
    uint8_t timeout;        /* $43: $FF clock timeout, $01 enemy, $02 fall, $03 lift */
    uint8_t death_timer;    /* Nonzero during $95E8..$966B electrocution / fall-scream pause */
    uint8_t death_vol;      /* $97C4..$97C9: 0..7 random master volume during electrocution */
    uint8_t jump_state;     /* $47: $FF grounded/vulnerable to robots, else jumping */
    uint8_t elev_dir;       /* $50: agent facing ($80 right, $00 left) */
    uint8_t fire_action;    /* $51: fire-edge jump/action latch */
    uint8_t robot_list_end; /* $54: $FF if no robots, else 6*(count-1) */
    uint8_t orb_active;     /* $6D: $FF inactive, <$80 active orb timer/state */
    uint8_t cursor_col_init;        /* $75: $02 at cold boot */
    uint8_t cursor_row_init;        /* $76: $02 at cold boot */
    uint8_t room_mode;      /* $7E: $11/$1B terminal/search suppresses collision */
    uint8_t invuln;         /* $85: nonzero suppresses orb/agent kill */
    uint8_t selected_slot;  /* $8F: active pocket-computer piece slot ($FF none) */
    uint8_t memory_slot;    /* $91: saved pocket-computer slot ($FF none) */
    uint8_t slot_color[6];  /* $98..$9D: pocket-computer piece preview colors */
    uint8_t sfx_timer;      /* $A4: sound effect duration countdown */
    uint8_t hours_elapsed;  /* $C1: binary hours elapsed counter */
    uint8_t clock_frame;    /* $D1: 0..59 frame divider for 1-second tick */
    uint8_t clock_sec;      /* $D2: packed BCD seconds ($00..$59) */
    uint8_t clock_min;      /* $D3: packed BCD minutes ($00..$59) */
    uint8_t clock_hour;     /* $D4: packed BCD hour ($12, $01..$06) */
    uint8_t clock_paused;   /* $D5: nonzero suspends game clock */
    uint8_t agent_dying;    /* $DC: nonzero while death animation plays */
    uint8_t fire_held;      /* $DE: joystick fire button debounce latch */
    uint8_t frame;          /* $E0: primary 60 Hz frame counter */
    uint8_t lfsr_a;         /* $E1: 3-bit frame LFSR ($01 init) */
    uint8_t lfsr_b;         /* $E3: 5-bit frame LFSR ($01 init) */
    uint8_t rng_lo;         /* $EB: 16-bit PRNG low byte */
    uint8_t rng_hi;         /* $EC: 16-bit PRNG high byte */
    uint8_t spr_shared_col; /* Shared multicolor accent for elevator/agent sprites */
    uint8_t elev_moving;    /* Logical elevator direction: 0 idle, 1 up, 2 down */
    uint8_t elev_motor_on;  /* Nonzero while elevator motor sound is active */
    uint8_t pocket_req;     /* Nonzero when Fire in cab requests pocket computer */
    uint8_t pocket_ui;      /* 0=closed, 1=cursor mode, 2=drag/combine mode */
    uint8_t pocket_drag;    /* $90: source slot (0..5) being dragged */
    uint8_t pocket_scroll;  /* $C3: top index into im_found_pieces[] */
    uint8_t game_over;      /* 0=playing, 1=timeout, 2=win, 3=score screen */
    uint8_t end_timer;      /* Frame countdown during timeout/win sequence */
    uint16_t sfx_freq;      /* Pocket computer short triangle beep frequency */
    uint8_t sfx_stop_count; /* Incremented when sfx_timer expires */
    uint8_t room_ai_ticks;  /* Incremented on each in-room tick */
    uint8_t bg_color;       /* $8D: active playfield background color */
    uint8_t spr_mc2_color;  /* Second shared sprite accent */
    uint8_t robot_color_a;  /* $4B: room robot sprite color */
    uint8_t robot_color_b;  /* $4C: alternate robot pulse color */
    uint8_t room_spr_en;    /* $8E: visible slots on room entry */
    uint8_t lift_color;     /* $84: lift platform tile color ($0F or $09) */
    uint8_t orb_type;       /* $6E: active room orb type/speed */
    uint8_t entry_side;     /* $7F: 0=left door entry, 1=right door entry */
    uint8_t exit_side;      /* $80: 0=left exit, 1=right exit */
    uint8_t room_furn_len;  /* $86: byte length of active room furniture table */
    uint8_t charset_sel;    /* Tile set for the playfield, 0=elevator, 1=room */
    uint8_t pocket_mode;    /* 0=minimap, 1=puzzle pieces */
    uint16_t lift_desc_off; /* $81/$82: lift descriptors offset in im_room_heap */
    uint16_t furn_desc_off; /* $87/$88: furniture descriptors offset in im_room_heap */
    uint8_t agent_x_lo[3];  /* $2C/$2E/$30: agent sprite 1/2/3 X low byte */
    uint8_t agent_y[3];     /* $2D/$2F/$31: agent sprite 1/2/3 Y coordinate */
    uint8_t agent_x_msb;    /* $32: agent sprite 1/2/3 X MSB mask ($0E) */
    uint8_t agent_vx;       /* $39: signed horizontal run speed ($00, +5, -5) */
    uint8_t fall_timer;     /* $41: nonzero while falling, drives gravity */
    uint8_t fall_wall_hit;  /* $42: nonzero if wall hit while falling */
    uint8_t lift_debounce;  /* $83: lift up/down trigger debounce */
    uint8_t lift_anim_dir;  /* Active smooth lift move: 0=idle, 1=up, 2=down */
    uint8_t lift_anim_row;  /* Current bottom-bar tile row during lift animation */
    uint8_t lift_anim_col;  /* Lift shaft column during animation */
    uint8_t lift_anim_cnt;  /* Stacked bar count minus 1 during animation */
    uint8_t lift_anim_rem;  /* Remaining tile rows to travel */
    uint8_t lift_anim_phase;/* 0=half-row split step, 1=full-row snap step */
    uint8_t pieces_found;   /* $D6: collected puzzle pieces count */
    uint8_t codes_found;    /* $D7: collected snooze/lift codes count */
    uint8_t search_idx;     /* Active im_room_furn index ($FF if not searching) */
    uint8_t search_heap_off;/* Offset in room furn list for erasing searched item */
    uint8_t search_popup;   /* 0=none, 1=SEARCHING bar, 2=result shown (hold Up) */
    uint16_t search_box_off;/* Top-left 40-col screen offset of 8x4 search popup */
    uint8_t terminal_req;   /* Nonzero when room computer terminal triggered */
    uint8_t term_ui_open;   /* Nonzero while CRT security terminal UI is active */
    uint8_t term_cursor;    /* $8A: active terminal menu option (0=lifts, 1=snooze, 2=logoff) */
    uint8_t term_msg_timer; /* Countdown frames for PASSWORD ACCEPTED/REQUIRED banner */
    uint8_t term_joy_lock;  /* $83: terminal up/down edge debounce */
    uint8_t simon_req;      /* Nonzero when Simon-Says terminal triggered */
    uint8_t simon_state;    /* 0=off, 1=demo, 2=cursor, 3=play note, 4=win flash */
    uint8_t simon_level;    /* $74: active round note count minus 1 (2..13) */
    uint8_t simon_step_idx; /* Demo note index or win flash countdown */
    uint8_t simon_timer;    /* Frame timer for 32f note playback / 3f win flash */
    uint8_t simon_match;    /* $77: player ascending match counter ($FF=none) */
    uint8_t simon_prev_note;/* $78: previous clicked pitch in ascending run */
    uint16_t simon_freq;    /* Active Simon-Says SID Voice 2 base frequency */
    uint8_t control_req;    /* Nonzero when Elvin control-room door triggered */
    uint8_t speech_req;     /* Pending ESS request, 0 = none, otherwise phrase + 1 */
    uint8_t footstep_sfx;   /* Logical footstep/jump SFX gate */
    uint8_t robot_tick;     /* $44: robot AI frame divider */
    uint8_t robot_turn_sfx; /* $4A: nonzero when any robot is turning */
    uint8_t robot_plasma;   /* $4E: nonzero when a robot displays plasma this frame */
    uint8_t robot_firing;   /* $4F: nonzero when any robot is in fire state */
    uint8_t orb_reg;        /* $6F: orb VM loop/counter register */
    uint8_t orb_wait;       /* $70: orb VM wait frame countdown */
    uint8_t puzzles_solved; /* $D8: count of completed punchcards (0..9) */
    uint8_t mission_won;    /* Nonzero when all 9 password letters unlock Elvin's room */
    uint8_t score_bcd[3];   /* $D9..$DB: 6-digit packed BCD score (lo, mid, hi) */
    uint8_t slot_occupied[IM_PIECE_SLOTS]; /* $92..$97: pocket computer slot occupied */
    uint8_t solved_cards[IM_CARD_COUNT];   /* $C8..$D0: which punchcards (0..8) are solved */
} im_state_t;

typedef struct {
    uint8_t joy_mask;     /* Active-high IM_JOY_* bits from platform input */
    uint8_t overlap_mask; /* One bit per slot that overlapped another slot */
    uint8_t raster;       /* Entropy byte supplied by the adapter */
    uint8_t term_opt;     /* Pending terminal menu selection (0..2, $FF=none) */
} im_input_t;

static CC8B_HOT im_state_t im_state;
static CC8B_BSS im_sprites_t im_sprites;
static CC8B_BSS im_input_t im_input;

/* Sprite 9-bit X helpers (compact 8-bit operations for 6502/Z80). */
static inline uint16_t im_spr_get_x(uint8_t idx)
{
    uint16_t hi;
    if (idx >= IM_SPRITE_COUNT) return 0u;
    hi = ((im_sprites.x_msb & im_bit_mask[idx]) != 0u) ? 0x0100u : 0x0000u;
    return (uint16_t)(hi | im_sprites.x_lo[idx]);
}

static inline uint8_t im_spr_x_half(uint8_t idx)
{
    uint8_t msb;
    if (idx >= IM_SPRITE_COUNT) return 0u;
    msb = ((im_sprites.x_msb & im_bit_mask[idx]) != 0u) ? 0x80u : 0x00u;
    return (uint8_t)((im_sprites.x_lo[idx] >> 1) | msb);
}

static inline void im_spr_set_x(uint8_t idx, uint16_t x)
{
    if (idx >= IM_SPRITE_COUNT) return;
    im_sprites.x_lo[idx] = (uint8_t)x;
    if ((x & 0x0100u) != 0u) {
        im_sprites.x_msb |= im_bit_mask[idx];
    } else {
        im_sprites.x_msb &= (uint8_t)~im_bit_mask[idx];
    }
}

/* Bulk game RAM (kept outside hot state). */
static CC8B_BSS uint8_t im_screen[IM_SCREEN_BYTES];    /* Packed tile IDs */
static CC8B_BSS uint8_t im_color[IM_SCREEN_BYTES];     /* Matching palette IDs */
static CC8B_BSS uint8_t im_room_screen[IM_SCREEN_BYTES]; /* Offscreen tile buffer ($C100..$C4E7) */
/* Per-robot bytecode VM state ($55..$6C, Structure-of-Arrays for compact 6502 LDA/STA abs,X). */
typedef struct {
    uint8_t pc[4];       /* Program counter in im_robot_vm */
    uint8_t flags[4];    /* Bit 7: blocked at edge; bits 1..0: patrol speed */
    uint8_t opcode[4];   /* Active VM opcode/timer ($FF fetches next) */
    uint8_t tile_lo[4];  /* Low byte of the cell offset in im_screen */
    uint8_t tile_hi[4];  /* High byte of the cell offset (0..3) */
    uint8_t sub_x[4];    /* Sub-tile horizontal pixel phase (0..7) */
} im_robots_t;

static CC8B_BSS im_robots_t im_robots;
static CC8B_BSS uint8_t im_room_furn[64];              /* $4F55..$4F94: searchable furniture table */
static CC8B_BSS uint8_t im_found_pieces[48];           /* $4EF5..$4F24: collected pieces ($FF end) */
static CC8B_BSS uint8_t im_found_colors[48];           /* $4F25..$4F54: collected piece room colors */
static CC8B_BSS uint8_t im_simon_buf[144];             /* $5000..$508F: Simon/puzzle scratch */
static CC8B_BSS uint8_t im_bitrev[256];                /* $C500..$C5FF */
static CC8B_BSS uint8_t im_map[IM_MAP_BYTES];          /* $FC00..$FF2F */
static CC8B_BSS uint8_t im_map_meta[102];              /* $FF30..$FF95 */
static CC8B_BSS uint8_t im_room_grid[IM_GRID_BYTES];   /* $FF96..$FFCB */
static CC8B_BSS uint8_t im_room_order[IM_ROOM_COUNT];  /* $FFCC..$FFEB */
static CC8B_BSS uint8_t im_cards[IM_CARDS_TOTAL];      /* $C9F0..$CEFF */
static CC8B_BSS uint8_t im_pieces[IM_PIECE_COUNT * 4u];/* $BFC0..$C04F */
/* $C100..$C1FF: Cold-boot pair table & search/Simon/undo scratch — shares
 * im_room_screen ($C100..$C4E7) just like the original 1984 C64 memory map. */
#define im_pair_used im_room_screen
static CC8B_BSS uint8_t im_piece_work[IM_WORK_BYTES];  /* $5C50..$5FAF */
static CC8B_BSS uint8_t im_furniture[IM_FURN_UNIQUE];  /* Searchable slots via $30F3 */
static CC8B_BSS uint8_t im_password[9];                /* $4FB5..$4FBD */
static CC8B_BSS uint8_t im_pocket_screen[400];         /* $3313..$34A2 (mutable template) */
static CC8B_BSS uint8_t im_term_color_bak[IM_SCREEN_BYTES / 2u]; /* Nibble-packed room color backup */
static CC8B_BSS im_sprites_t im_term_spr_bak;          /* Saved room sprites during terminal */
static CC8B_BSS uint8_t im_term_pal_bak[6];            /* Saved bg/bg1/bg2/smc1/smc2/charset */

/* $99F1..$9A50: Three 8x4 search popup tile templates (item / NOTHING / SEARCHING). */
static const uint8_t im_search_box_tpl[96] = {
    0x52u, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u, 0x05u, 0x04u, 0x03u,
    0x02u, 0x01u, 0x00u, 0x52u, 0x52u, 0x0bu, 0x0au, 0x09u, 0x08u, 0x07u, 0x06u, 0x52u,
    0x52u, 0x11u, 0x10u, 0x0fu, 0x0eu, 0x0du, 0x0cu, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u,
    0x52u, 0x52u, 0x52u, 0x52u, 0x06u, 0x05u, 0x04u, 0x03u, 0x02u, 0x01u, 0x00u, 0x52u,
    0x0cu, 0x0bu, 0x0au, 0x09u, 0x08u, 0x07u, 0x52u, 0x52u, 0x52u, 0x11u, 0x10u, 0x0fu,
    0x0eu, 0x0du, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u,
    0x07u, 0x06u, 0x05u, 0x04u, 0x03u, 0x02u, 0x01u, 0x00u, 0x0fu, 0x0eu, 0x0du, 0x0cu,
    0x0bu, 0x0au, 0x09u, 0x08u, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u,
};

/* $9A51..$9A93: "SEARCHING" header bitmap (64B) + "g" descender tail (3B). */
static const uint8_t im_search_hdr_tiles[67] = {
    0xc3u, 0x9fu, 0x9fu, 0xc7u, 0xf3u, 0xf3u, 0xf3u, 0x87u, 0xffu, 0xffu, 0xffu, 0x87u,
    0x33u, 0x03u, 0x3fu, 0x87u, 0xffu, 0xffu, 0xffu, 0x87u, 0xf3u, 0x83u, 0x33u, 0x83u,
    0xffu, 0xffu, 0xffu, 0x27u, 0x1eu, 0x3eu, 0x3eu, 0x3fu, 0xf9u, 0xf9u, 0xf9u, 0x18u,
    0x79u, 0x79u, 0x79u, 0x19u, 0xffu, 0xf9u, 0xffu, 0x39u, 0x99u, 0x99u, 0x99u, 0x99u,
    0xffu, 0xffu, 0xffu, 0x83u, 0x99u, 0x99u, 0x99u, 0x99u, 0xffu, 0xffu, 0xffu, 0xc1u,
    0x99u, 0x99u, 0x99u, 0xc1u, 0xf9u, 0x99u, 0xc3u,
};

/* $9A94..$9B23: "NOTHING HERE" 18-tile popup bitmap (144 bytes). */
static const uint8_t im_search_nothing_tiles[144] = {
    0x3eu, 0x1eu, 0x0eu, 0x26u, 0x32u, 0x38u, 0x3cu, 0x3eu, 0x7fu, 0x7fu, 0x7fu, 0x70u,
    0x66u, 0x66u, 0x66u, 0x70u, 0xffu, 0xf3u, 0xf3u, 0xe1u, 0x73u, 0x73u, 0x73u, 0xf9u,
    0x9fu, 0x9fu, 0x9fu, 0x83u, 0x99u, 0x99u, 0x99u, 0x99u, 0xffu, 0x9fu, 0xffu, 0x98u,
    0x99u, 0x99u, 0x99u, 0x99u, 0xffu, 0xffu, 0xffu, 0x3cu, 0x99u, 0x99u, 0x99u, 0x9cu,
    0xffu, 0xffu, 0xffu, 0x1fu, 0x9fu, 0x9fu, 0x9fu, 0x1fu, 0xffu, 0xffu, 0xffu, 0xcfu,
    0xcfu, 0xcfu, 0xc1u, 0xccu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xe1u, 0xccu,
    0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xc9u, 0xc7u, 0xffu, 0xffu, 0xffu, 0xffu,
    0xffu, 0xffu, 0xc3u, 0x99u, 0xffu, 0xf9u, 0xfcu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu,
    0x9fu, 0x9fu, 0x3fu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xccu, 0xccu, 0xccu, 0xffu,
    0xffu, 0xffu, 0xffu, 0xffu, 0xc0u, 0xcfu, 0xe1u, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu,
    0xcfu, 0xcfu, 0xcfu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0x81u, 0x9fu, 0xc3u, 0xffu,
    0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0x9fu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu,
};

/* $31F3..$3282: Snooze-robot password icon (144 bytes, inverted on draw). */
static const uint8_t im_search_snooze_tiles[144] = {
    0x0cu, 0x0cu, 0x3fu, 0xffu, 0xffu, 0x3fu, 0x03u, 0x0fu, 0x00u, 0x00u, 0x0cu, 0x3cu,
    0xfcu, 0x3cu, 0x0cu, 0xc0u, 0x00u, 0x00u, 0x00u, 0x00u, 0xf8u, 0x3eu, 0x1fu, 0x1fu,
    0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x3fu, 0xffu, 0xffu, 0x00u, 0x00u, 0x00u, 0x00u,
    0x00u, 0xfeu, 0xffu, 0xffu, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0xe0u, 0xf8u,
    0x33u, 0xffu, 0xf3u, 0xfcu, 0xffu, 0xf0u, 0xf0u, 0xf0u, 0x30u, 0xfcu, 0x3cu, 0xfcu,
    0xfcu, 0x3cu, 0x3cu, 0x3cu, 0x18u, 0x3fu, 0x3fu, 0x7eu, 0x7cu, 0x78u, 0x7fu, 0x7fu,
    0x0fu, 0x9fu, 0x38u, 0x7fu, 0xffu, 0x0eu, 0xfcu, 0xf8u, 0xffu, 0xffu, 0x0fu, 0x9fu,
    0x3fu, 0x78u, 0xffu, 0x0fu, 0xfcu, 0xfeu, 0xfeu, 0xffu, 0xffu, 0x0fu, 0x9fu, 0x3fu,
    0xffu, 0x33u, 0x0fu, 0x0fu, 0x03u, 0x00u, 0x00u, 0x00u, 0xfcu, 0x30u, 0xc0u, 0xc0u,
    0x00u, 0x00u, 0x00u, 0x00u, 0x3fu, 0x3fu, 0x1fu, 0x0fu, 0x03u, 0x00u, 0x00u, 0x00u,
    0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0x3fu, 0x00u, 0x00u, 0xfeu, 0xfcu, 0xf8u, 0xffu,
    0xffu, 0xfeu, 0x00u, 0x00u, 0x7eu, 0xfeu, 0x0cu, 0xf8u, 0xe0u, 0x00u, 0x00u, 0x00u,
};

/* $3283..$3312: Lift-reset password icon (144 bytes, inverted on draw). */
static const uint8_t im_search_lift_tiles[144] = {
    0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x00u, 0x00u, 0x00u, 0x00u, 0x07u, 0x07u, 0x07u, 0x07u, 0x7fu, 0x3fu, 0x1fu, 0x0fu,
    0xe0u, 0xe0u, 0xe0u, 0xe0u, 0xfeu, 0xfcu, 0xf8u, 0xf0u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x00u, 0x3fu, 0x30u, 0x30u, 0x07u, 0x03u, 0x01u, 0x00u, 0x00u, 0xffu, 0x00u, 0x00u,
    0xe0u, 0xc0u, 0x80u, 0x00u, 0x00u, 0xffu, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x00u, 0xfcu, 0x0cu, 0x0cu, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x30u, 0x3fu, 0x33u, 0x30u,
    0x30u, 0x3cu, 0x3fu, 0x00u, 0x00u, 0xc0u, 0xf0u, 0xfcu, 0x3fu, 0x0fu, 0xffu, 0x00u,
    0x00u, 0xfcu, 0x3fu, 0x0fu, 0x03u, 0xc0u, 0xffu, 0x00u, 0x0cu, 0x0cu, 0x0cu, 0xccu,
    0xfcu, 0xfcu, 0xfcu, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
};

/* $A9F8..$AA0F: Simon-Says musical scale frequencies and rainbow flash colors. */
static const uint16_t im_simon_scale[8] = {
    0x430fu, 0x4b45u, 0x547du, 0x5983u, 0x6479u, 0x70c7u, 0x7e97u, 0x861eu
};
static const uint8_t im_simon_note_col[8] = {
    0x02u, 0x08u, 0x07u, 0x0du, 0x0eu, 0x06u, 0x04u, 0x02u
};

/* $208E..$20D5: Eight 9-letter passwords in game charset ($66='A'..$7F='Z'):
 * SWORDFISH, ASPARAGUS, ARTICHOKE, CROCODILE,
 * ALLIGATOR, ALBATROSS, BUTTERFLY, CORMORANT. */
static const uint8_t im_passwords[72] = {
    0x78u, 0x7cu, 0x74u, 0x77u, 0x69u, 0x6bu, 0x6eu, 0x78u, 0x6du,
    0x66u, 0x78u, 0x75u, 0x66u, 0x77u, 0x66u, 0x6cu, 0x7au, 0x78u,
    0x66u, 0x77u, 0x79u, 0x6eu, 0x68u, 0x6du, 0x74u, 0x70u, 0x6au,
    0x68u, 0x77u, 0x74u, 0x68u, 0x74u, 0x69u, 0x6eu, 0x71u, 0x6au,
    0x66u, 0x71u, 0x71u, 0x6eu, 0x6cu, 0x66u, 0x79u, 0x74u, 0x77u,
    0x66u, 0x71u, 0x67u, 0x66u, 0x79u, 0x77u, 0x74u, 0x78u, 0x78u,
    0x67u, 0x7au, 0x79u, 0x79u, 0x6au, 0x77u, 0x6bu, 0x71u, 0x7eu,
    0x68u, 0x74u, 0x77u, 0x72u, 0x74u, 0x77u, 0x66u, 0x73u, 0x79u,
};

/* $26E3..$2762: Sixteen 8-byte punchcard interior pattern stamps. */
static const uint8_t im_card_stamps[128] = {
    0xffu, 0xffu, 0xcfu, 0xffu, 0xffu, 0xf3u, 0xffu, 0xffu,
    0xffu, 0xffu, 0xffu, 0xf3u, 0xffu, 0xffu, 0xffu, 0xffu,
    0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xcfu, 0xffu, 0xffu,
    0xffu, 0xcfu, 0xffu, 0xffu, 0xcfu, 0xffu, 0xffu, 0xffu,
    0xffu, 0xffu, 0xffu, 0xcfu, 0xffu, 0xffu, 0xf3u, 0xffu,
    0xffu, 0xffu, 0xffu, 0xcfu, 0xffu, 0xffu, 0xffu, 0xffu,
    0xffu, 0xffu, 0xf3u, 0xffu, 0xcfu, 0xffu, 0xffu, 0xffu,
    0xffu, 0xf3u, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu,
    0xffu, 0xffu, 0xffu, 0x3fu, 0xffu, 0xf3u, 0xffu, 0xffu,
    0xffu, 0xffu, 0x33u, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu,
    0xffu, 0xf3u, 0xffu, 0xffu, 0xffu, 0xffu, 0x3fu, 0xffu,
    0xffu, 0xffu, 0xffu, 0xffu, 0xf3u, 0xffu, 0xffu, 0xffu,
    0xffu, 0xffu, 0xcfu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu,
    0xffu, 0xffu, 0xffu, 0xffu, 0xf3u, 0xffu, 0xf3u, 0xffu,
    0xffu, 0xcfu, 0xffu, 0xffu, 0xffu, 0xffu, 0xcfu, 0xffu,
    0xffu, 0xcfu, 0xffu, 0xf3u, 0xffu, 0xffu, 0xffu, 0xffu,
};

/* $B593..$B63A: Corridor and elevator-shaft AND-bitmasks for $FC00..$FF2F. */
static const uint8_t im_map_masks[168] = {
    0xe7u, 0xe7u, 0xe7u, 0xe7u, 0xe7u, 0xe0u, 0xe7u, 0xe7u,
    0xffu, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0xffu, 0xffu,
    0xe7u, 0xe7u, 0xe7u, 0xe7u, 0xe7u, 0x07u, 0xe7u, 0xe7u,
    0xe7u, 0xe0u, 0xe7u, 0xe7u, 0xe7u, 0xe7u, 0xe7u, 0xe7u,
    0xffu, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0xffu, 0xffu,
    0xe7u, 0x07u, 0xe7u, 0xe7u, 0xe7u, 0xe7u, 0xe7u, 0xe7u,
    0xe7u, 0xe0u, 0xe7u, 0xe7u, 0xe7u, 0xe7u, 0xe7u, 0xe7u,
    0xffu, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0xffu, 0xffu,
    0xe7u, 0xe7u, 0xe7u, 0xe7u, 0xe7u, 0x07u, 0xe7u, 0xe7u,
    0xe7u, 0xe7u, 0xe7u, 0xe7u, 0xe7u, 0xe0u, 0xe7u, 0xe7u,
    0xffu, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0xffu, 0xffu,
    0xe7u, 0x07u, 0xe7u, 0xe7u, 0xe7u, 0xe7u, 0xe7u, 0xe7u,
    0xe7u, 0xe0u, 0xe7u, 0xe7u, 0xe7u, 0xe7u, 0xe7u, 0xe7u,
    0xffu, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0xffu, 0xffu,
    0xe7u, 0xe7u, 0xe7u, 0xe7u, 0xe7u, 0xe0u, 0xe7u, 0xe7u,
    0xffu, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0xffu, 0xffu,
    0xffu, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0xffu, 0xffu,
    0xe7u, 0x07u, 0xe7u, 0xe7u, 0xe7u, 0xe7u, 0xe7u, 0xe7u,
    0xffu, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0xffu, 0xffu,
    0xe7u, 0xe7u, 0xe7u, 0xe7u, 0xe7u, 0x07u, 0xe7u, 0xe7u,
    0xe7u, 0xe7u, 0xe7u, 0xe7u, 0xe7u, 0xe7u, 0xe7u, 0xe7u,
};

/* $30F3..$31F2 maps 128 table entries to 126 distinct searchable furniture
 * bytes: entries 32/33 share $11CD and entries 55/57 share $14D0. */
static const uint8_t im_furn_slot_map[128] = {
    0x00u, 0x01u, 0x02u, 0x03u, 0x04u, 0x05u, 0x06u, 0x07u,
    0x08u, 0x09u, 0x0au, 0x0bu, 0x0cu, 0x0du, 0x0eu, 0x0fu,
    0x10u, 0x11u, 0x12u, 0x13u, 0x14u, 0x15u, 0x16u, 0x17u,
    0x18u, 0x19u, 0x1au, 0x1bu, 0x1cu, 0x1du, 0x1eu, 0x1fu,
    0x20u, 0x20u, 0x21u, 0x22u, 0x23u, 0x24u, 0x25u, 0x26u,
    0x27u, 0x28u, 0x29u, 0x2au, 0x2bu, 0x2cu, 0x2du, 0x2eu,
    0x2fu, 0x30u, 0x31u, 0x32u, 0x33u, 0x34u, 0x35u, 0x36u,
    0x37u, 0x37u, 0x38u, 0x39u, 0x3au, 0x3bu, 0x3cu, 0x3du,
    0x3eu, 0x3fu, 0x40u, 0x41u, 0x42u, 0x43u, 0x44u, 0x45u,
    0x46u, 0x47u, 0x48u, 0x49u, 0x4au, 0x4bu, 0x4cu, 0x4du,
    0x4eu, 0x4fu, 0x50u, 0x51u, 0x52u, 0x53u, 0x54u, 0x55u,
    0x56u, 0x57u, 0x58u, 0x59u, 0x5au, 0x5bu, 0x5cu, 0x5du,
    0x5eu, 0x5fu, 0x60u, 0x61u, 0x62u, 0x63u, 0x64u, 0x65u,
    0x66u, 0x67u, 0x68u, 0x69u, 0x6au, 0x6bu, 0x6cu, 0x6du,
    0x6eu, 0x6fu, 0x70u, 0x71u, 0x72u, 0x73u, 0x74u, 0x75u,
    0x76u, 0x77u, 0x78u, 0x79u, 0x7au, 0x7bu, 0x7cu, 0x7du,
};

/* $9708..$970D: default images and colors for the agent's three slots. */
static const uint8_t im_agent_images[3] = { 0x9eu, 0x9cu, 0x9du };
static const uint8_t im_agent_colors[3] = { 0x01u, 0x0bu, 0x0bu };

/* $7A55..$7A60: color grid offsets for the six preview slots. */
static const uint16_t im_slot_color_off[6] = {
    0x0287u, 0x028fu, 0x0296u, 0x02ffu, 0x0307u, 0x030eu
};

/* Row start offsets for the 6x136 corridor map ($FC00..$FF2F), matching $78A4. */
static const uint16_t im_map_row_off[6] = {
    0u, 136u, 272u, 408u, 544u, 680u
};

/* Row start offsets for the 6x9 room grid ($FF96..$FFCB). */
static const uint8_t im_grid_row_off[6] = {
    0u, 9u, 18u, 27u, 36u, 45u
};

/* $0D00..$0D59: 15x6 central elevator shaft character tiles. */
static const uint8_t im_shaft_tiles[90] = {
    0x28u, 0x28u, 0x26u, 0x27u, 0x28u, 0x28u, 0x28u, 0x28u, 0x26u, 0x27u, 0x28u, 0x28u,
    0x28u, 0x28u, 0x26u, 0x27u, 0x28u, 0x28u, 0x28u, 0x28u, 0x26u, 0x27u, 0x28u, 0x28u,
    0x29u, 0x2au, 0x2bu, 0x2cu, 0x2du, 0x2eu, 0x2fu, 0x28u, 0x28u, 0x28u, 0x28u, 0x30u,
    0x2fu, 0x28u, 0x28u, 0x28u, 0x28u, 0x30u, 0x2fu, 0x28u, 0x28u, 0x28u, 0x28u, 0x30u,
    0x2fu, 0x28u, 0x28u, 0x28u, 0x28u, 0x30u, 0x2fu, 0x28u, 0x28u, 0x28u, 0x28u, 0x30u,
    0x5eu, 0x48u, 0x48u, 0x48u, 0x48u, 0x5fu, 0x31u, 0x32u, 0x33u, 0x34u, 0x35u, 0x36u,
    0x28u, 0x28u, 0x28u, 0x28u, 0x28u, 0x28u, 0x28u, 0x28u, 0x28u, 0x28u, 0x28u, 0x28u,
    0x28u, 0x28u, 0x28u, 0x28u, 0x28u, 0x28u,
};

/* $0D5A..$0DB3: 15x6 central elevator shaft colors. */
static const uint8_t im_shaft_colors[90] = {
    0x08u, 0x08u, 0x00u, 0x00u, 0x08u, 0x08u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x08u, 0x0bu, 0x0bu, 0x0bu, 0x0bu, 0x08u, 0x0bu, 0x03u, 0x03u, 0x03u, 0x03u, 0x0bu,
    0x0bu, 0x03u, 0x03u, 0x03u, 0x03u, 0x0bu, 0x0bu, 0x03u, 0x03u, 0x03u, 0x03u, 0x0bu,
    0x0bu, 0x03u, 0x03u, 0x03u, 0x03u, 0x0bu, 0x0bu, 0x03u, 0x03u, 0x03u, 0x03u, 0x0bu,
    0x0bu, 0x01u, 0x01u, 0x01u, 0x01u, 0x0bu, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u,
    0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u,
};

/* $0DBD..$0DD7: Shaft border tiles, caps, and left/right side geometry. */
static const uint8_t im_shaft_border_tile[3] = { 0x20u, 0x24u, 0x25u };
static const uint8_t im_shaft_top_cap[8] = {
    0x3eu, 0x3fu, 0x40u, 0x41u, 0x42u, 0x43u, 0x44u, 0x3eu
};
static const uint8_t im_shaft_bot_cap[8] = {
    0x37u, 0x38u, 0x39u, 0x3au, 0x3bu, 0x3cu, 0x3du, 0x37u
};
static const uint8_t im_side_border[2] = { 0x17u, 0x10u }; /* $0DD0 */
static const uint8_t im_side_inner[2] = { 0x27u, 0x0fu };  /* $0DD2 */
static const uint8_t im_side_full[2] = { 0x27u, 0x10u };   /* $0DD4 */
static const uint8_t im_side_mask[2] = { 0x07u, 0xe0u };   /* $0DD6 */

/* $0DD8..$0E4F: Corridor door, ceiling, and floor row templates (40 cols). */
static const uint8_t im_corridor_door_tiles[IM_SCREEN_COLS] = {
    0x28u, 0x28u, 0x4eu, 0x28u, 0x28u, 0x28u, 0x4eu, 0x28u, 0x28u, 0x28u, 0x4eu, 0x28u,
    0x28u, 0x28u, 0x4eu, 0x28u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x28u, 0x49u, 0x28u, 0x28u, 0x28u, 0x49u, 0x28u, 0x28u, 0x28u, 0x49u, 0x28u, 0x28u,
    0x28u, 0x49u, 0x28u, 0x28u,
};
static const uint8_t im_corridor_ceil_tiles[IM_SCREEN_COLS] = {
    0x45u, 0x46u, 0x46u, 0x46u, 0x47u, 0x45u, 0x46u, 0x46u, 0x46u, 0x47u, 0x45u, 0x46u,
    0x46u, 0x46u, 0x47u, 0x45u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x47u, 0x45u, 0x46u, 0x46u, 0x46u, 0x47u, 0x45u, 0x46u, 0x46u, 0x46u, 0x47u, 0x45u,
    0x46u, 0x46u, 0x46u, 0x47u,
};
static const uint8_t im_corridor_floor_tiles[IM_SCREEN_COLS] = {
    0x48u, 0x48u, 0x52u, 0x48u, 0x48u, 0x48u, 0x51u, 0x48u, 0x48u, 0x48u, 0x50u, 0x48u,
    0x48u, 0x48u, 0x4fu, 0x48u, 0x48u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x48u,
    0x48u, 0x4au, 0x48u, 0x48u, 0x48u, 0x4bu, 0x48u, 0x48u, 0x48u, 0x4cu, 0x48u, 0x48u,
    0x48u, 0x4du, 0x48u, 0x48u,
};

/* First header byte of each of the 32 rooms via $0E70..$0EAF (corridor color). */
static const uint8_t im_room_wall_color[32] = {
    0x07u, 0x03u, 0x05u, 0x07u, 0x07u, 0x03u, 0x07u, 0x07u, 0x03u, 0x03u, 0x03u, 0x05u,
    0x05u, 0x05u, 0x03u, 0x07u, 0x05u, 0x03u, 0x05u, 0x03u, 0x07u, 0x03u, 0x03u, 0x03u,
    0x05u, 0x07u, 0x05u, 0x07u, 0x05u, 0x03u, 0x03u, 0x05u,
};

/* $73C0..$73C9: Intro shaft border tiles behind the pocket-computer region. */
static const uint8_t im_intro_shaft_border[10] = {
    0x25u, 0x24u, 0x20u, 0x25u, 0x24u, 0x20u, 0x25u, 0x24u, 0x20u, 0x25u
};

/* $3313..$34A2: Initial 10x40 pocket-computer screen template. */
static const uint8_t im_pocket_screen_init[400] = {
    0x54u, 0x55u, 0x56u, 0x56u, 0x57u, 0x58u, 0x59u, 0x59u, 0x59u, 0x59u, 0x59u, 0x59u,
    0x59u, 0x59u, 0x59u, 0x59u, 0x59u, 0x59u, 0x59u, 0x59u, 0x59u, 0x59u, 0x59u, 0x59u,
    0x59u, 0x59u, 0x59u, 0x59u, 0x5au, 0x5bu, 0x56u, 0x56u, 0x5cu, 0x56u, 0x56u, 0x5cu,
    0x56u, 0x56u, 0x5du, 0xffu, 0xfcu, 0x00u, 0x01u, 0x02u, 0x03u, 0x2au, 0x14u, 0x8au,
    0x8bu, 0x8cu, 0x8du, 0x8eu, 0x8fu, 0x15u, 0x53u, 0x9cu, 0x9du, 0x9eu, 0x9fu, 0xa0u,
    0xa1u, 0x53u, 0xaeu, 0xafu, 0xb0u, 0xb1u, 0xb2u, 0xb3u, 0x2bu, 0x2cu, 0x3cu, 0x3du,
    0x2du, 0x40u, 0x41u, 0x2du, 0x44u, 0x45u, 0x2eu, 0xfcu, 0xfcu, 0x04u, 0x05u, 0x06u,
    0x03u, 0x2au, 0x16u, 0x90u, 0x91u, 0x92u, 0x93u, 0x94u, 0x95u, 0x17u, 0x53u, 0xa2u,
    0xa3u, 0xa4u, 0xa5u, 0xa6u, 0xa7u, 0x53u, 0xb4u, 0xb5u, 0xb6u, 0xb7u, 0xb8u, 0xb9u,
    0x2bu, 0x2cu, 0x3eu, 0x3fu, 0x2du, 0x42u, 0x43u, 0x2du, 0x46u, 0x47u, 0x2eu, 0xfcu,
    0xfcu, 0x07u, 0x08u, 0x08u, 0x09u, 0x2au, 0x16u, 0x96u, 0x97u, 0x98u, 0x99u, 0x9au,
    0x9bu, 0x17u, 0x53u, 0xa8u, 0xa9u, 0xaau, 0xabu, 0xacu, 0xadu, 0x53u, 0xbau, 0xbbu,
    0xbcu, 0xbdu, 0xbeu, 0xbfu, 0x2bu, 0x2fu, 0x30u, 0x31u, 0x32u, 0x30u, 0x31u, 0x32u,
    0x30u, 0x31u, 0x33u, 0xfcu, 0xfcu, 0x0au, 0x0bu, 0x0cu, 0x03u, 0x2au, 0x16u, 0xc0u,
    0xc1u, 0xc2u, 0xc3u, 0xc4u, 0xc5u, 0x17u, 0x53u, 0xd2u, 0xd3u, 0xd4u, 0xd5u, 0xd6u,
    0xd7u, 0x53u, 0xe4u, 0xe5u, 0xe6u, 0xe7u, 0xe8u, 0xe9u, 0x2bu, 0x2cu, 0x5eu, 0x5fu,
    0x2du, 0x4cu, 0x4du, 0x2du, 0x48u, 0x49u, 0x2eu, 0xfcu, 0xfcu, 0x0du, 0x0eu, 0x0fu,
    0x03u, 0x2au, 0x16u, 0xc6u, 0xc7u, 0xc8u, 0xc9u, 0xcau, 0xcbu, 0x17u, 0x53u, 0xd8u,
    0xd9u, 0xdau, 0xdbu, 0xdcu, 0xddu, 0x53u, 0xeau, 0xebu, 0xecu, 0xedu, 0xeeu, 0xefu,
    0x2bu, 0x2cu, 0x60u, 0x61u, 0x2du, 0x4eu, 0x4fu, 0x2du, 0x4au, 0x4bu, 0x2eu, 0xfcu,
    0xfcu, 0x07u, 0x08u, 0x08u, 0x09u, 0x2au, 0x18u, 0xccu, 0xcdu, 0xceu, 0xcfu, 0xd0u,
    0xd1u, 0x19u, 0x53u, 0xdeu, 0xdfu, 0xe0u, 0xe1u, 0xe2u, 0xe3u, 0x53u, 0xf0u, 0xf1u,
    0xf2u, 0xf3u, 0xf4u, 0xf5u, 0x2bu, 0x2fu, 0x30u, 0x31u, 0x32u, 0x30u, 0x31u, 0x32u,
    0x30u, 0x31u, 0x33u, 0xfcu, 0xfcu, 0x1cu, 0x1du, 0x1eu, 0x03u, 0x2au, 0x78u, 0x73u,
    0x74u, 0x74u, 0x7fu, 0x6au, 0x78u, 0xf6u, 0x80u, 0x53u, 0x71u, 0x6eu, 0x6bu, 0x79u,
    0x53u, 0x6eu, 0x73u, 0x6eu, 0x79u, 0x78u, 0xf6u, 0x80u, 0x2bu, 0x2cu, 0x62u, 0x63u,
    0x2du, 0x62u, 0x63u, 0x2du, 0x62u, 0x63u, 0x2eu, 0xfcu, 0xfcu, 0x1fu, 0x20u, 0x21u,
    0x03u, 0x2au, 0x75u, 0x78u, 0x7cu, 0xf6u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u,
    0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0xf6u, 0x53u, 0x53u, 0xf6u, 0x53u, 0x53u,
    0x2bu, 0x2cu, 0x64u, 0x65u, 0x2du, 0x64u, 0x65u, 0x2du, 0x64u, 0x65u, 0x2eu, 0xfcu,
    0xfdu, 0x10u, 0x11u, 0x12u, 0x13u, 0x34u, 0x35u, 0x35u, 0x35u, 0x35u, 0x35u, 0x35u,
    0x35u, 0x35u, 0x35u, 0x35u, 0x35u, 0x35u, 0x35u, 0x35u, 0x35u, 0x35u, 0x35u, 0x35u,
    0x35u, 0x35u, 0x35u, 0x35u, 0x36u, 0x37u, 0x38u, 0x39u, 0x3au, 0x38u, 0x39u, 0x3au,
    0x38u, 0x39u, 0x3bu, 0xfeu,
};

/* $34A3..$3632: Initial 10x40 pocket-computer color grid. */
static const uint8_t im_pocket_color_rle[215] = {
    0x01u, 0x03u, 0x26u, 0x0bu, 0x01u, 0x03u, 0x02u, 0x0bu, 0x02u, 0x0fu, 0x02u, 0x0bu,
    0x01u, 0x07u, 0x06u, 0x00u, 0x01u, 0x07u, 0x0eu, 0x00u, 0x01u, 0x08u, 0x01u, 0x0bu,
    0x02u, 0x0fu, 0x01u, 0x08u, 0x02u, 0x0fu, 0x01u, 0x08u, 0x06u, 0x0bu, 0x02u, 0x0fu,
    0x02u, 0x0bu, 0x01u, 0x07u, 0x06u, 0x00u, 0x01u, 0x07u, 0x0eu, 0x00u, 0x01u, 0x08u,
    0x01u, 0x0bu, 0x02u, 0x0fu, 0x01u, 0x08u, 0x02u, 0x0fu, 0x01u, 0x08u, 0x02u, 0x0fu,
    0x08u, 0x0bu, 0x01u, 0x07u, 0x06u, 0x00u, 0x01u, 0x07u, 0x0eu, 0x00u, 0x01u, 0x08u,
    0x03u, 0x0bu, 0x01u, 0x08u, 0x02u, 0x0bu, 0x01u, 0x08u, 0x02u, 0x0au, 0x04u, 0x0bu,
    0x02u, 0x0fu, 0x02u, 0x0bu, 0x01u, 0x07u, 0x06u, 0x00u, 0x01u, 0x07u, 0x0eu, 0x00u,
    0x01u, 0x08u, 0x03u, 0x0bu, 0x01u, 0x08u, 0x02u, 0x0bu, 0x01u, 0x08u, 0x06u, 0x0bu,
    0x02u, 0x0fu, 0x02u, 0x0bu, 0x01u, 0x07u, 0x06u, 0x00u, 0x01u, 0x07u, 0x0eu, 0x00u,
    0x01u, 0x08u, 0x03u, 0x0bu, 0x01u, 0x08u, 0x02u, 0x0bu, 0x01u, 0x08u, 0x0au, 0x0bu,
    0x01u, 0x07u, 0x06u, 0x00u, 0x01u, 0x07u, 0x0eu, 0x00u, 0x01u, 0x08u, 0x01u, 0x0bu,
    0x08u, 0x08u, 0x04u, 0x0bu, 0x02u, 0x0fu, 0x02u, 0x0bu, 0x08u, 0x04u, 0x01u, 0x07u,
    0x0cu, 0x04u, 0x01u, 0x07u, 0x01u, 0x08u, 0x01u, 0x0bu, 0x02u, 0x0du, 0x01u, 0x08u,
    0x02u, 0x0fu, 0x01u, 0x08u, 0x06u, 0x0bu, 0x02u, 0x0fu, 0x02u, 0x0bu, 0x04u, 0x05u,
    0x09u, 0x01u, 0x01u, 0x00u, 0x02u, 0x03u, 0x01u, 0x01u, 0x02u, 0x03u, 0x01u, 0x01u,
    0x02u, 0x03u, 0x01u, 0x08u, 0x01u, 0x0bu, 0x02u, 0x0du, 0x01u, 0x08u, 0x02u, 0x0fu,
    0x01u, 0x08u, 0x04u, 0x0bu, 0x05u, 0x03u, 0x22u, 0x0bu, 0x01u, 0x03u, 0x00u,
};

/* $8DB1..$8E20: 28-pose agent hitbox offsets (top, bottom, left, right).
 * Note: left[18]=0xFE (-2), left[19]=0xF8 (-8), top[2]=top[9]=0xFF (-1). */
static const uint8_t im_pose_top[28] = {
    0x01u, 0x00u, 0xffu, 0x00u, 0x00u, 0x01u, 0x01u, 0x01u, 0x00u, 0xffu, 0x00u, 0x00u, 0x01u, 0x01u,
    0x02u, 0x00u, 0x00u, 0x07u, 0x03u, 0x04u, 0x04u, 0x00u, 0x01u, 0x05u, 0x08u, 0x01u, 0x04u, 0x07u,
};
static const uint8_t im_pose_bot[28] = {
    0x1du, 0x1cu, 0x1bu, 0x1bu, 0x1du, 0x1du, 0x1du, 0x1du, 0x1cu, 0x1bu, 0x1bu, 0x1du, 0x1du, 0x1du,
    0x1du, 0x1du, 0x1du, 0x25u, 0x17u, 0x11u, 0x0fu, 0x0eu, 0x11u, 0x13u, 0x13u, 0x13u, 0x19u, 0x1cu,
};
static const uint8_t im_pose_left[28] = {
    0x05u, 0x02u, 0x00u, 0x02u, 0x04u, 0x04u, 0x05u, 0x05u, 0x02u, 0x00u, 0x02u, 0x04u, 0x03u, 0x03u,
    0x05u, 0x01u, 0x03u, 0x06u, 0xfeu, 0xf8u, 0x02u, 0x08u, 0x08u, 0x07u, 0x00u, 0x04u, 0x03u, 0x00u,
};
static const uint8_t im_pose_right[28] = {
    0x15u, 0x17u, 0x17u, 0x17u, 0x16u, 0x14u, 0x11u, 0x15u, 0x17u, 0x17u, 0x17u, 0x16u, 0x14u, 0x11u,
    0x10u, 0x15u, 0x13u, 0x14u, 0x16u, 0x15u, 0x17u, 0x15u, 0x15u, 0x17u, 0x17u, 0x15u, 0x13u, 0x17u,
};

/* $0EB0..$1D63 (3,764 B): Mutable room descriptor heap (platforms, doors,
 * entry coordinates, robot lists, orb configs, lifts, and furniture items).
 * Reset across games by im_init_robots ($B07E), im_reset_lifts ($B03B), and
 * im_hide_items ($B263) without needing a duplicate ROM backup.
 * Followed by $0E70 room pointers, $1D64/$1FDA lift reset tables, $20D6/$2212
 * robot personality tables, $30F3 furniture offsets, $232C..$26E2 furniture
 * graphics, and $3063..$30F2 Simon-room tiles. */
static const uint8_t im_elev_col1[8] = {
    0x02u, 0x04u, 0x0cu, 0x0du, 0x05u, 0x06u, 0x08u, 0x0eu
};
static const uint8_t im_elev_col2[8] = {
    0x0au, 0x07u, 0x0fu, 0x01u, 0x0du, 0x03u, 0x09u, 0x07u
};
static const uint8_t im_lift_tiles[9] = {
    0x49u, 0x4au, 0x4bu, 0x4cu, 0x4du, 0x4eu, 0x4fu, 0x50u, 0x51u
};
uint8_t im_room_heap[3764] = {
    0x03u, 0x01u, 0x0au, 0x0cu, 0xf4u, 0xc1u, 0x1fu, 0xe4u, 0xc2u, 0x1fu, 0xd4u, 0xc3u, 0x1fu, 0xc4u, 0xc4u, 0x1fu,
    0xffu, 0xf8u, 0xc3u, 0x46u, 0xffu, 0x0eu, 0x00u, 0xcau, 0x00u, 0x00u, 0x00u, 0x00u, 0x0cu, 0x09u, 0x00u, 0x12u,
    0x05u, 0x00u, 0x18u, 0x0bu, 0x00u, 0x06u, 0x09u, 0xffu, 0xffu, 0x01u, 0x06u, 0x0au, 0x02u, 0xfeu, 0x18u, 0x01u,
    0x01u, 0x00u, 0x06u, 0x06u, 0xffu, 0x18u, 0x24u, 0x02u, 0x00u, 0x06u, 0xffu, 0xffu, 0x03u, 0x11u, 0x08u, 0xffu,
    0x03u, 0x19u, 0x09u, 0xffu, 0x09u, 0x1eu, 0x01u, 0xffu, 0x08u, 0x05u, 0x03u, 0xffu, 0x0eu, 0x0eu, 0x00u, 0xffu,
    0x0eu, 0x11u, 0x00u, 0xffu, 0x14u, 0x13u, 0x07u, 0xffu, 0x09u, 0x0au, 0x02u, 0xffu, 0x15u, 0x05u, 0x02u, 0xffu,
    0xffu, 0x05u, 0x01u, 0x0eu, 0x0fu, 0xf4u, 0xc1u, 0x0eu, 0xe4u, 0xc2u, 0x0eu, 0xd4u, 0xc3u, 0x0eu, 0x7eu, 0xc2u,
    0x0du, 0x6eu, 0xc3u, 0x0du, 0xc4u, 0xc4u, 0x0eu, 0xd6u, 0xc4u, 0x10u, 0xffu, 0x1fu, 0xc4u, 0x45u, 0xffu, 0x00u,
    0x44u, 0x00u, 0xcau, 0x0eu, 0x0eu, 0x00u, 0x0cu, 0x0au, 0xffu, 0x1eu, 0x28u, 0xdfu, 0x07u, 0x00u, 0x01u, 0x0bu,
    0x1fu, 0x0cu, 0x01u, 0x01u, 0x02u, 0x06u, 0x06u, 0xffu, 0x0fu, 0x24u, 0x00u, 0x00u, 0x06u, 0xffu, 0x18u, 0x13u,
    0x01u, 0x00u, 0x03u, 0x03u, 0x03u, 0x03u, 0x03u, 0xffu, 0xffu, 0x09u, 0x0au, 0x02u, 0xffu, 0x05u, 0x17u, 0x00u,
    0xffu, 0x05u, 0x1au, 0x00u, 0xffu, 0x05u, 0x1du, 0x00u, 0xffu, 0x0cu, 0x17u, 0x08u, 0xffu, 0x0cu, 0x1fu, 0x06u,
    0xffu, 0x06u, 0x20u, 0x09u, 0xffu, 0x15u, 0x20u, 0x02u, 0xffu, 0xffu, 0x03u, 0x0du, 0x05u, 0x09u, 0xf1u, 0xc1u,
    0x02u, 0xf7u, 0xc1u, 0x02u, 0xfdu, 0xc1u, 0x02u, 0x03u, 0xc2u, 0x02u, 0x09u, 0xc2u, 0x02u, 0x0fu, 0xc2u, 0x02u,
    0x8cu, 0xc2u, 0x02u, 0xe1u, 0xc2u, 0x02u, 0xe7u, 0xc2u, 0x02u, 0xedu, 0xc2u, 0x02u, 0xf3u, 0xc2u, 0x02u, 0xf9u,
    0xc2u, 0x02u, 0xfeu, 0xc2u, 0x03u, 0x7cu, 0xc3u, 0x02u, 0xd1u, 0xc3u, 0x02u, 0xd7u, 0xc3u, 0x02u, 0xddu, 0xc3u,
    0x02u, 0xe3u, 0xc3u, 0x02u, 0xe9u, 0xc3u, 0x02u, 0xefu, 0xc3u, 0x02u, 0x6cu, 0xc4u, 0x02u, 0xc1u, 0xc4u, 0x02u,
    0xc7u, 0xc4u, 0x02u, 0xcdu, 0xc4u, 0x02u, 0xd3u, 0xc4u, 0x02u, 0xd9u, 0xc4u, 0x02u, 0xdfu, 0xc4u, 0x02u, 0xffu,
    0x28u, 0xc1u, 0x45u, 0xffu, 0x18u, 0x3cu, 0x3au, 0x3au, 0x00u, 0x0eu, 0x00u, 0x0cu, 0x08u, 0x00u, 0x12u, 0x14u,
    0x00u, 0x18u, 0x08u, 0x00u, 0x18u, 0x14u, 0xffu, 0xffu, 0x07u, 0x08u, 0x06u, 0x0eu, 0xfeu, 0x0cu, 0x04u, 0x01u,
    0x02u, 0x06u, 0x06u, 0xffu, 0x12u, 0x0au, 0x01u, 0x01u, 0x06u, 0x06u, 0xffu, 0x18u, 0x10u, 0x01u, 0x00u, 0x06u,
    0x06u, 0xffu, 0x0cu, 0x16u, 0x01u, 0x02u, 0x06u, 0x06u, 0xffu, 0x12u, 0x1cu, 0x02u, 0x01u, 0x06u, 0xffu, 0xffu,
    0x03u, 0x07u, 0x02u, 0xffu, 0x09u, 0x02u, 0x01u, 0xffu, 0x09u, 0x0du, 0x01u, 0xffu, 0x09u, 0x19u, 0x01u, 0xffu,
    0x0fu, 0x02u, 0x01u, 0xffu, 0x0fu, 0x0du, 0x01u, 0xffu, 0x0fu, 0x19u, 0x01u, 0xffu, 0x15u, 0x02u, 0x01u, 0xffu,
    0x15u, 0x0du, 0x01u, 0xffu, 0x15u, 0x19u, 0x01u, 0xffu, 0xffu, 0x05u, 0x01u, 0x0eu, 0x0bu, 0xf4u, 0xc1u, 0x02u,
    0x13u, 0xc2u, 0x03u, 0x71u, 0xc2u, 0x05u, 0x81u, 0xc2u, 0x05u, 0xe4u, 0xc2u, 0x02u, 0xf1u, 0xc2u, 0x05u, 0x01u,
    0xc3u, 0x05u, 0x61u, 0xc3u, 0x05u, 0x71u, 0xc3u, 0x05u, 0xd4u, 0xc3u, 0x02u, 0xe1u, 0xc3u, 0x05u, 0x51u, 0xc4u,
    0x05u, 0x61u, 0xc4u, 0x0du, 0xc4u, 0xc4u, 0x02u, 0xcfu, 0xc4u, 0x07u, 0xffu, 0x4fu, 0xc1u, 0x46u, 0xffu, 0x18u,
    0x3cu, 0x3au, 0x3au, 0x00u, 0x0eu, 0x00u, 0x15u, 0x1cu, 0x00u, 0x18u, 0x13u, 0xffu, 0x24u, 0x8cu, 0x81u, 0x07u,
    0x08u, 0x06u, 0x03u, 0x3fu, 0x06u, 0x01u, 0x00u, 0x03u, 0x06u, 0x06u, 0x06u, 0xffu, 0xffu, 0x03u, 0x23u, 0x02u,
    0xffu, 0x11u, 0x1du, 0x00u, 0xffu, 0x11u, 0x20u, 0x00u, 0xffu, 0x11u, 0x23u, 0x00u, 0xffu, 0x15u, 0x04u, 0x06u,
    0xffu, 0xffu, 0x07u, 0x0cu, 0x02u, 0x08u, 0xc1u, 0xc4u, 0x11u, 0xd6u, 0xc4u, 0x10u, 0xe2u, 0xc3u, 0x00u, 0xe6u,
    0xc3u, 0x00u, 0xd4u, 0xc3u, 0x08u, 0xecu, 0xc3u, 0x07u, 0xefu, 0xc2u, 0x09u, 0xe7u, 0xc2u, 0x03u, 0xfdu, 0xc2u,
    0x03u, 0xf4u, 0xc1u, 0x1fu, 0xffu, 0xf8u, 0xc3u, 0x45u, 0x1fu, 0xc4u, 0x45u, 0xffu, 0x18u, 0x3cu, 0xcau, 0xcau,
    0x00u, 0x0eu, 0x00u, 0x06u, 0x0bu, 0x00u, 0x0cu, 0x16u, 0x00u, 0x12u, 0x05u, 0x00u, 0x12u, 0x1du, 0xffu, 0xffu,
    0x0au, 0x09u, 0x01u, 0x02u, 0xfeu, 0x18u, 0x13u, 0x00u, 0x00u, 0x06u, 0xffu, 0x12u, 0x01u, 0x01u, 0x00u, 0x06u,
    0xffu, 0x12u, 0x24u, 0x01u, 0x00u, 0x06u, 0xffu, 0xffu, 0x02u, 0x0fu, 0x0au, 0xffu, 0x15u, 0x19u, 0x02u, 0xffu,
    0x02u, 0x19u, 0x0bu, 0xffu, 0xffu, 0x07u, 0x01u, 0x0eu, 0x0bu, 0xf1u, 0xc1u, 0x03u, 0x03u, 0xc2u, 0x03u, 0x0fu,
    0xc2u, 0x07u, 0x72u, 0xc2u, 0x05u, 0x83u, 0xc2u, 0x02u, 0xe1u, 0xc2u, 0x04u, 0xf3u, 0xc2u, 0x03u, 0x04u, 0xc3u,
    0x02u, 0x63u, 0xc3u, 0x03u, 0x73u, 0xc3u, 0x02u, 0xd1u, 0xc3u, 0x05u, 0xe3u, 0xc3u, 0x03u, 0x54u, 0xc4u, 0x02u,
    0x41u, 0xc4u, 0x02u, 0xc1u, 0xc4u, 0x06u, 0xd3u, 0xc4u, 0x03u, 0xdeu, 0xc4u, 0x02u, 0xffu, 0x28u, 0xc1u, 0x45u,
    0x4fu, 0xc1u, 0x45u, 0xffu, 0x18u, 0x3cu, 0x3au, 0x3au, 0x00u, 0x0eu, 0x00u, 0x18u, 0x03u, 0xffu, 0x1eu, 0xebu,
    0xe1u, 0x0cu, 0x00u, 0x02u, 0x07u, 0x1fu, 0xffu, 0x03u, 0x02u, 0x02u, 0xffu, 0xffu, 0x03u, 0x01u, 0x08u, 0x0fu,
    0xf1u, 0xc1u, 0x0eu, 0x03u, 0xc2u, 0x00u, 0x07u, 0xc2u, 0x0fu, 0xf3u, 0xc2u, 0x00u, 0xf7u, 0xc2u, 0x0fu, 0x0du,
    0xc3u, 0x04u, 0xc5u, 0xc3u, 0x04u, 0xd1u, 0xc3u, 0x0eu, 0xe3u, 0xc3u, 0x00u, 0xc1u, 0xc4u, 0x0eu, 0xd3u, 0xc4u,
    0x00u, 0xd7u, 0xc4u, 0x0fu, 0xffu, 0x28u, 0xc1u, 0x45u, 0x1fu, 0xc4u, 0x45u, 0xffu, 0x18u, 0x3cu, 0x3au, 0xcau,
    0x00u, 0x0eu, 0x00u, 0x06u, 0x19u, 0x00u, 0x0cu, 0x1eu, 0x00u, 0x12u, 0x06u, 0x00u, 0x18u, 0x05u, 0xffu, 0xffu,
    0x0eu, 0x01u, 0x05u, 0x0du, 0xfeu, 0x06u, 0x10u, 0x00u, 0x03u, 0x06u, 0x06u, 0x06u, 0xffu, 0x18u, 0x14u, 0x00u,
    0x00u, 0x06u, 0x06u, 0x06u, 0xffu, 0xffu, 0x15u, 0x23u, 0x02u, 0xffu, 0x02u, 0x1eu, 0x00u, 0xffu, 0x08u, 0x1eu,
    0x00u, 0xffu, 0x0du, 0x1eu, 0x00u, 0xffu, 0x09u, 0x06u, 0x00u, 0xffu, 0x0eu, 0x06u, 0x00u, 0xffu, 0x03u, 0x02u,
    0x02u, 0xffu, 0xffu, 0x05u, 0x0fu, 0x0eu, 0x0eu, 0xf7u, 0xc1u, 0x08u, 0x0cu, 0xc2u, 0x04u, 0x14u, 0xc2u, 0x02u,
    0xf3u, 0xc2u, 0x0du, 0x04u, 0xc3u, 0x02u, 0xd7u, 0xc3u, 0x08u, 0xecu, 0xc3u, 0x04u, 0xc1u, 0xc4u, 0x02u, 0xc7u,
    0xc4u, 0x19u, 0xe4u, 0xc4u, 0x02u, 0xffu, 0x4fu, 0xc1u, 0x45u, 0xf8u, 0xc3u, 0x45u, 0xffu, 0x18u, 0x3cu, 0xcau,
    0x3au, 0x00u, 0x0eu, 0x00u, 0x06u, 0x0fu, 0x00u, 0x0cu, 0x1du, 0x00u, 0x12u, 0x1du, 0xffu, 0xffu, 0x08u, 0x07u,
    0x02u, 0x04u, 0xfeu, 0x18u, 0x04u, 0x00u, 0x00u, 0x06u, 0x0cu, 0xffu, 0x06u, 0x10u, 0x00u, 0x01u, 0x0cu, 0xffu,
    0x18u, 0x21u, 0x00u, 0x00u, 0x06u, 0x06u, 0x06u, 0xffu, 0xffu, 0x04u, 0x08u, 0x13u, 0xffu, 0x03u, 0x0du, 0x12u,
    0xffu, 0x0au, 0x13u, 0x11u, 0xffu, 0x09u, 0x19u, 0x10u, 0xffu, 0x0au, 0x25u, 0x13u, 0xffu, 0x15u, 0x08u, 0x02u,
    0xffu, 0xffu, 0x05u, 0x01u, 0x0eu, 0x0bu, 0xf1u, 0xc1u, 0x03u, 0x0du, 0xc2u, 0x09u, 0x70u, 0xc2u, 0x11u, 0xfdu,
    0xc2u, 0x09u, 0x69u, 0xc3u, 0x08u, 0xd4u, 0xc3u, 0x09u, 0xedu, 0xc3u, 0x09u, 0xc4u, 0xc4u, 0x15u, 0xddu, 0xc4u,
    0x09u, 0xffu, 0xf8u, 0xc3u, 0x46u, 0x1fu, 0xc4u, 0x45u, 0xffu, 0x0eu, 0x3cu, 0xcau, 0xcau, 0x00u, 0x0eu, 0x00u,
    0x0cu, 0x1eu, 0x00u, 0x0fu, 0x12u, 0x00u, 0x12u, 0x05u, 0x00u, 0x09u, 0x09u, 0xffu, 0xffu, 0x00u, 0x03u, 0x07u,
    0x01u, 0xfeu, 0x18u, 0x01u, 0x00u, 0x00u, 0x06u, 0xffu, 0x12u, 0x0eu, 0x00u, 0x00u, 0x03u, 0xffu, 0x0fu, 0x1au,
    0x00u, 0x02u, 0x06u, 0x03u, 0x03u, 0x03u, 0x03u, 0xffu, 0xffu, 0x03u, 0x02u, 0x06u, 0xffu, 0x02u, 0x1eu, 0x00u,
    0xffu, 0x05u, 0x0fu, 0x03u, 0xffu, 0x15u, 0x05u, 0x02u, 0xffu, 0xffu, 0x03u, 0x0eu, 0x0cu, 0x08u, 0xf1u, 0xc1u,
    0x10u, 0x05u, 0xc2u, 0x11u, 0xe1u, 0xc2u, 0x07u, 0xecu, 0xc2u, 0x05u, 0xf5u, 0xc2u, 0x07u, 0x00u, 0xc3u, 0x06u,
    0xd1u, 0xc3u, 0x07u, 0xdcu, 0xc3u, 0x10u, 0xf0u, 0xc3u, 0x06u, 0xc1u, 0xc4u, 0x07u, 0xccu, 0xc4u, 0x10u, 0xe0u,
    0xc4u, 0x06u, 0xffu, 0x4fu, 0xc1u, 0x45u, 0xffu, 0x18u, 0x3cu, 0x3au, 0x3au, 0x00u, 0x0eu, 0x00u, 0x0cu, 0x02u,
    0x00u, 0x0cu, 0x21u, 0x00u, 0x12u, 0x13u, 0x00u, 0x18u, 0x0fu, 0xffu, 0xffu, 0x06u, 0x01u, 0x07u, 0x0eu, 0xfeu,
    0x06u, 0x12u, 0x00u, 0x01u, 0x06u, 0xffu, 0x12u, 0x09u, 0x01u, 0x01u, 0x06u, 0xffu, 0x12u, 0x1du, 0x01u, 0x01u,
    0x06u, 0xffu, 0xffu, 0x03u, 0x01u, 0x02u, 0xffu, 0x14u, 0x01u, 0x0cu, 0xffu, 0x14u, 0x11u, 0x0du, 0xffu, 0x17u,
    0x15u, 0x0eu, 0xffu, 0x16u, 0x24u, 0x0fu, 0xffu, 0xffu, 0x07u, 0x01u, 0x08u, 0x02u, 0x02u, 0xc2u, 0x11u, 0xe1u,
    0xc2u, 0x05u, 0xf2u, 0xc2u, 0x02u, 0x01u, 0xc3u, 0x02u, 0xd1u, 0xc3u, 0x02u, 0xd7u, 0xc3u, 0x07u, 0xc1u, 0xc4u,
    0x02u, 0xe1u, 0xc4u, 0x05u, 0xd2u, 0xc4u, 0x02u, 0xe2u, 0xc3u, 0x02u, 0xffu, 0x4fu, 0xc1u, 0x46u, 0xf8u, 0xc3u,
    0x45u, 0xffu, 0x18u, 0x4au, 0xcau, 0x3au, 0x00u, 0x0eu, 0x00u, 0x0cu, 0x13u, 0xffu, 0xffu, 0x0au, 0x01u, 0x00u,
    0x07u, 0x1eu, 0x18u, 0x04u, 0x00u, 0x00u, 0x06u, 0xffu, 0x12u, 0x0fu, 0x02u, 0x01u, 0x06u, 0xffu, 0x18u, 0x15u,
    0x01u, 0x00u, 0x06u, 0xffu, 0x0cu, 0x24u, 0x00u, 0x00u, 0x06u, 0xffu, 0xffu, 0x15u, 0x01u, 0x02u, 0xffu, 0x03u,
    0x20u, 0x02u, 0xffu, 0x09u, 0x02u, 0x06u, 0xffu, 0x15u, 0x22u, 0x06u, 0xffu, 0xffu, 0x03u, 0x01u, 0x08u, 0x0au,
    0xa4u, 0xc1u, 0x03u, 0xfeu, 0xc1u, 0x02u, 0x0du, 0xc2u, 0x09u, 0x73u, 0xc2u, 0x02u, 0x82u, 0xc2u, 0x02u, 0xe8u,
    0xc2u, 0x02u, 0xf7u, 0xc2u, 0x02u, 0xfdu, 0xc2u, 0x06u, 0x34u, 0xc3u, 0x03u, 0xe7u, 0xc3u, 0x0cu, 0xc1u, 0xc4u,
    0x01u, 0xc6u, 0xc4u, 0x0au, 0xd7u, 0xc4u, 0x0cu, 0xffu, 0xf8u, 0xc3u, 0x46u, 0xffu, 0x18u, 0x3cu, 0xcau, 0x3au,
    0x00u, 0x0eu, 0x00u, 0x06u, 0x22u, 0x00u, 0x12u, 0x1bu, 0x00u, 0x18u, 0x20u, 0xffu, 0xffu, 0x01u, 0x04u, 0x07u,
    0x08u, 0x7eu, 0x0eu, 0x01u, 0x00u, 0x00u, 0x0au, 0xffu, 0x18u, 0x11u, 0x01u, 0x00u, 0x06u, 0x06u, 0xffu, 0x18u,
    0x14u, 0x01u, 0x00u, 0x06u, 0xffu, 0x12u, 0x24u, 0x01u, 0x01u, 0x06u, 0xffu, 0x18u, 0x03u, 0x00u, 0x00u, 0x05u,
    0xffu, 0xffu, 0x15u, 0x07u, 0x02u, 0xffu, 0x01u, 0x05u, 0x01u, 0xffu, 0x02u, 0x24u, 0x00u, 0xffu, 0x08u, 0x1eu,
    0x03u, 0xffu, 0x15u, 0x1au, 0x08u, 0xffu, 0xffu, 0x03u, 0x01u, 0x0eu, 0x0cu, 0xf4u, 0xc1u, 0x02u, 0xf9u, 0xc1u,
    0x01u, 0xfdu, 0xc1u, 0x01u, 0x01u, 0xc2u, 0x01u, 0x05u, 0xc2u, 0x01u, 0x09u, 0xc2u, 0x01u, 0x0du, 0xc2u, 0x09u,
    0xe4u, 0xc2u, 0x1fu, 0xd4u, 0xc3u, 0x09u, 0xe3u, 0xc3u, 0x02u, 0xebu, 0xc3u, 0x08u, 0xc4u, 0xc4u, 0x22u, 0xffu,
    0xf8u, 0xc3u, 0x46u, 0xffu, 0x0eu, 0x3cu, 0xcau, 0xcau, 0x00u, 0x0eu, 0x00u, 0x0cu, 0x06u, 0x00u, 0x12u, 0x07u,
    0x00u, 0x12u, 0x1du, 0xffu, 0xffu, 0x01u, 0x0au, 0x06u, 0x03u, 0xfeu, 0x0cu, 0x01u, 0x00u, 0x00u, 0x06u, 0xffu,
    0x12u, 0x24u, 0x00u, 0x00u, 0x06u, 0xffu, 0x18u, 0x01u, 0x00u, 0x00u, 0x06u, 0xffu, 0xffu, 0x15u, 0x06u, 0x02u,
    0xffu, 0x02u, 0x20u, 0x0bu, 0xffu, 0x09u, 0x0cu, 0x08u, 0xffu, 0x07u, 0x19u, 0x14u, 0xffu, 0xffu, 0x03u, 0x01u,
    0x09u, 0x0fu, 0xf1u, 0xc1u, 0x03u, 0xf8u, 0xc1u, 0x19u, 0x15u, 0xc2u, 0x01u, 0xe8u, 0xc2u, 0x08u, 0xfeu, 0xc2u,
    0x03u, 0x05u, 0xc3u, 0x01u, 0x72u, 0xc3u, 0x03u, 0xd1u, 0xc3u, 0x00u, 0xd8u, 0xc3u, 0x08u, 0xeeu, 0xc3u, 0x03u,
    0xf5u, 0xc3u, 0x01u, 0x62u, 0xc4u, 0x03u, 0xc1u, 0xc4u, 0x00u, 0xc5u, 0xc4u, 0x0bu, 0xdeu, 0xc4u, 0x03u, 0xe5u,
    0xc4u, 0x01u, 0xffu, 0x28u, 0xc1u, 0x45u, 0x4fu, 0xc1u, 0x45u, 0xffu, 0x18u, 0x3cu, 0x3au, 0x3au, 0x00u, 0x0eu,
    0x00u, 0x0cu, 0x10u, 0x00u, 0x12u, 0x10u, 0xffu, 0xffu, 0x06u, 0x0eu, 0x0au, 0x09u, 0x3eu, 0x06u, 0x05u, 0x00u,
    0x02u, 0x06u, 0x06u, 0xffu, 0x12u, 0x02u, 0x00u, 0x01u, 0x06u, 0xffu, 0x06u, 0x22u, 0x00u, 0x03u, 0x06u, 0x06u,
    0x06u, 0xffu, 0x0fu, 0x17u, 0x00u, 0x01u, 0x06u, 0xffu, 0xffu, 0x0au, 0x08u, 0x04u, 0xffu, 0x0fu, 0x0au, 0x05u,
    0xffu, 0x13u, 0x09u, 0x15u, 0xfeu, 0x03u, 0x0bu, 0x02u, 0xffu, 0xffu, 0x07u, 0x01u, 0x0cu, 0x0bu, 0xf4u, 0xc1u,
    0x0du, 0x05u, 0xc2u, 0x0eu, 0xe4u, 0xc2u, 0x0du, 0xf5u, 0xc2u, 0x0eu, 0xd4u, 0xc3u, 0x0du, 0xe5u, 0xc3u, 0x0eu,
    0xc4u, 0xc4u, 0x0du, 0xd5u, 0xc4u, 0x0eu, 0xffu, 0x1fu, 0xc4u, 0x45u, 0xffu, 0x00u, 0x28u, 0x00u, 0xcau, 0x0eu,
    0x0eu, 0x00u, 0x06u, 0x10u, 0x00u, 0x0cu, 0x0au, 0x00u, 0x12u, 0x19u, 0x00u, 0x18u, 0x0fu, 0xffu, 0xffu, 0x08u,
    0x00u, 0x02u, 0x01u, 0xfeu, 0x18u, 0x01u, 0x02u, 0x00u, 0x06u, 0xffu, 0x18u, 0x12u, 0x02u, 0x00u, 0x06u, 0xffu,
    0x18u, 0x24u, 0x02u, 0x00u, 0x06u, 0xffu, 0xffu, 0x03u, 0x06u, 0x16u, 0xffu, 0x02u, 0x0du, 0x17u, 0xffu, 0x15u,
    0x20u, 0x02u, 0xffu, 0x02u, 0x18u, 0x07u, 0xffu, 0xffu, 0x05u, 0x0fu, 0x09u, 0x0fu, 0xf1u, 0xc1u, 0x13u, 0x08u,
    0xc2u, 0x06u, 0x12u, 0xc2u, 0x04u, 0xe4u, 0xc2u, 0x06u, 0xeeu, 0xc2u, 0x06u, 0xf8u, 0xc2u, 0x06u, 0x02u, 0xc3u,
    0x04u, 0xd4u, 0xc3u, 0x06u, 0xdeu, 0xc3u, 0x06u, 0xe8u, 0xc3u, 0x06u, 0xf2u, 0xc3u, 0x04u, 0xc4u, 0xc4u, 0x06u,
    0xceu, 0xc4u, 0x18u, 0xffu, 0x4fu, 0xc1u, 0x45u, 0xf8u, 0xc3u, 0x45u, 0xffu, 0x0eu, 0x3cu, 0xcau, 0x3au, 0x00u,
    0x0eu, 0x00u, 0x06u, 0x08u, 0x00u, 0x0cu, 0x1cu, 0x00u, 0x12u, 0x11u, 0x00u, 0x18u, 0x1au, 0xffu, 0xffu, 0x01u,
    0x0eu, 0x0eu, 0x04u, 0xfeu, 0x18u, 0x01u, 0x01u, 0x00u, 0x06u, 0xffu, 0x18u, 0x0bu, 0x01u, 0x00u, 0x06u, 0xffu,
    0x12u, 0x15u, 0x01u, 0x00u, 0x06u, 0xffu, 0x12u, 0x1fu, 0x01u, 0x00u, 0x06u, 0xffu, 0xffu, 0x0du, 0x06u, 0x14u,
    0xffu, 0x07u, 0x23u, 0x14u, 0xffu, 0x15u, 0x1eu, 0x08u, 0xffu, 0x04u, 0x02u, 0x13u, 0xffu, 0x03u, 0x09u, 0x12u,
    0xffu, 0x04u, 0x11u, 0x13u, 0xffu, 0x15u, 0x05u, 0x02u, 0xffu, 0xffu, 0x07u, 0x01u, 0x0au, 0x0au, 0x90u, 0xc1u,
    0x02u, 0xc9u, 0xc1u, 0x04u, 0xfdu, 0xc1u, 0x02u, 0x0eu, 0xc2u, 0x08u, 0x72u, 0xc2u, 0x02u, 0x7cu, 0xc2u, 0x02u,
    0xe7u, 0xc2u, 0x02u, 0xfau, 0xc2u, 0x0cu, 0x5cu, 0xc3u, 0x02u, 0x68u, 0xc3u, 0x02u, 0xd1u, 0xc3u, 0x02u, 0xe6u,
    0xc3u, 0x10u, 0xc1u, 0xc4u, 0x02u, 0xc7u, 0xc4u, 0x02u, 0xcdu, 0xc4u, 0x02u, 0xd9u, 0xc4u, 0x02u, 0xdfu, 0xc4u,
    0x02u, 0xe5u, 0xc4u, 0x02u, 0xffu, 0xf8u, 0xc3u, 0x45u, 0x1fu, 0xc4u, 0x46u, 0xffu, 0x18u, 0x3cu, 0xcau, 0xcau,
    0x00u, 0x0eu, 0x00u, 0x06u, 0x20u, 0x00u, 0x0cu, 0x1fu, 0x00u, 0x12u, 0x1eu, 0xffu, 0xffu, 0x02u, 0x0au, 0x04u,
    0x01u, 0x7eu, 0x18u, 0x13u, 0x00u, 0x00u, 0x06u, 0x03u, 0xffu, 0xffu, 0x01u, 0x02u, 0x07u, 0xffu, 0x02u, 0x1fu,
    0x03u, 0xffu, 0x08u, 0x1cu, 0x00u, 0xffu, 0x08u, 0x1fu, 0x00u, 0xffu, 0x09u, 0x22u, 0x01u, 0xffu, 0x0fu, 0x19u,
    0x08u, 0xffu, 0x0fu, 0x20u, 0x09u, 0xffu, 0x15u, 0x0du, 0x02u, 0xffu, 0xffu, 0x07u, 0x01u, 0x0eu, 0x0eu, 0xf1u,
    0xc1u, 0x12u, 0x07u, 0xc2u, 0x07u, 0x12u, 0xc2u, 0x04u, 0xe1u, 0xc2u, 0x12u, 0xf7u, 0xc2u, 0x07u, 0x02u, 0xc3u,
    0x04u, 0xd1u, 0xc3u, 0x03u, 0xd8u, 0xc3u, 0x01u, 0xddu, 0xc3u, 0x01u, 0xe2u, 0xc3u, 0x01u, 0xe7u, 0xc3u, 0x07u,
    0xf2u, 0xc3u, 0x04u, 0xc1u, 0xc4u, 0x03u, 0xc8u, 0xc4u, 0x01u, 0xcdu, 0xc4u, 0x01u, 0xd2u, 0xc4u, 0x14u, 0xffu,
    0x28u, 0xc1u, 0x45u, 0x4fu, 0xc1u, 0x45u, 0xffu, 0x18u, 0x3cu, 0x3au, 0x3au, 0x00u, 0x0eu, 0x00u, 0x0cu, 0x1bu,
    0x00u, 0x12u, 0x09u, 0x00u, 0x12u, 0x1bu, 0x00u, 0x18u, 0x09u, 0xffu, 0xffu, 0x05u, 0x03u, 0x0du, 0x0au, 0xfeu,
    0x0cu, 0x14u, 0x01u, 0x01u, 0x06u, 0xffu, 0x0cu, 0x1fu, 0x01u, 0x01u, 0x06u, 0xffu, 0x12u, 0x05u, 0x00u, 0x01u,
    0x06u, 0xffu, 0x12u, 0x0au, 0x00u, 0x01u, 0x06u, 0xffu, 0x12u, 0x0fu, 0x00u, 0x01u, 0x06u, 0xffu, 0xffu, 0x09u,
    0x05u, 0x08u, 0xffu, 0x09u, 0x0du, 0x06u, 0xffu, 0x0eu, 0x23u, 0x00u, 0xffu, 0x15u, 0x02u, 0x01u, 0xffu, 0x14u,
    0x1au, 0x03u, 0xffu, 0x03u, 0x19u, 0x02u, 0xffu, 0x15u, 0x16u, 0x02u, 0xffu, 0xffu, 0x03u, 0x0fu, 0x09u, 0x09u,
    0xbdu, 0xc1u, 0x09u, 0xc9u, 0xc1u, 0x0bu, 0x27u, 0xc2u, 0x09u, 0x83u, 0xc2u, 0x0bu, 0x94u, 0xc2u, 0x08u, 0xefu,
    0xc2u, 0x09u, 0x5cu, 0xc3u, 0x08u, 0x73u, 0xc3u, 0x0bu, 0xdfu, 0xc3u, 0x09u, 0x4cu, 0xc4u, 0x08u, 0xceu, 0xc4u,
    0x18u, 0xffu, 0x1fu, 0xc4u, 0x45u, 0xffu, 0x00u, 0x44u, 0x00u, 0xcau, 0x0eu, 0x0eu, 0x00u, 0x05u, 0x09u, 0x00u,
    0x12u, 0x11u, 0x00u, 0x0cu, 0x14u, 0x00u, 0x0fu, 0x22u, 0xffu, 0xffu, 0x00u, 0x08u, 0x07u, 0x01u, 0xfeu, 0x15u,
    0x01u, 0x00u, 0x00u, 0x06u, 0x05u, 0xffu, 0xffu, 0x00u, 0x03u, 0x14u, 0xffu, 0x04u, 0x13u, 0x05u, 0xffu, 0x07u,
    0x1eu, 0x04u, 0xffu, 0x06u, 0x24u, 0x10u, 0xffu, 0x0au, 0x1du, 0x14u, 0xffu, 0x15u, 0x20u, 0x02u, 0xffu, 0xffu,
    0x05u, 0x0cu, 0x02u, 0x0fu, 0xf1u, 0xc1u, 0x22u, 0xe1u, 0xc2u, 0x06u, 0xebu, 0xc2u, 0x07u, 0xf6u, 0xc2u, 0x06u,
    0x00u, 0xc3u, 0x03u, 0xdbu, 0xc3u, 0x07u, 0xe6u, 0xc3u, 0x06u, 0xf0u, 0xc3u, 0x06u, 0x49u, 0xc4u, 0x03u, 0xc4u,
    0xc4u, 0x22u, 0xffu, 0x28u, 0xc1u, 0x45u, 0xffu, 0x18u, 0x3cu, 0x3au, 0x3au, 0x00u, 0x0eu, 0x00u, 0x06u, 0x22u,
    0x00u, 0x0cu, 0x19u, 0x00u, 0x12u, 0x0fu, 0x00u, 0x18u, 0x14u, 0xffu, 0xffu, 0x03u, 0x0au, 0x00u, 0x01u, 0xfeu,
    0x06u, 0x24u, 0x00u, 0x01u, 0x06u, 0xffu, 0x0cu, 0x08u, 0x00u, 0x01u, 0x06u, 0xffu, 0x0cu, 0x13u, 0x00u, 0x01u,
    0x06u, 0xffu, 0x0cu, 0x1du, 0x00u, 0x01u, 0x06u, 0xffu, 0xffu, 0x03u, 0x03u, 0x02u, 0xffu, 0x16u, 0x0bu, 0x11u,
    0xffu, 0x14u, 0x12u, 0x0au, 0xffu, 0x14u, 0x1cu, 0x0bu, 0xffu, 0x15u, 0x07u, 0x02u, 0xffu, 0xffu, 0x07u, 0x08u,
    0x0au, 0x02u, 0xf1u, 0xc1u, 0x10u, 0x05u, 0xc2u, 0x11u, 0xe1u, 0xc2u, 0x10u, 0xf5u, 0xc2u, 0x11u, 0xd1u, 0xc3u,
    0x10u, 0xe5u, 0xc3u, 0x11u, 0xc1u, 0xc4u, 0x10u, 0xd5u, 0xc4u, 0x11u, 0xffu, 0x28u, 0xc1u, 0x45u, 0xffu, 0x18u,
    0x3cu, 0x3au, 0x3au, 0x00u, 0x0eu, 0xffu, 0x1eu, 0x78u, 0x03u, 0x09u, 0x01u, 0x02u, 0x07u, 0x0fu, 0x06u, 0x12u,
    0x00u, 0x03u, 0x06u, 0x06u, 0x06u, 0xffu, 0xffu, 0x0fu, 0x04u, 0x05u, 0xffu, 0x0eu, 0x1fu, 0x0du, 0xffu, 0x11u,
    0x1eu, 0x0eu, 0xffu, 0x14u, 0x01u, 0x0cu, 0xffu, 0x17u, 0x23u, 0x0eu, 0xffu, 0x16u, 0x24u, 0x0fu, 0xffu, 0x03u,
    0x03u, 0x02u, 0xffu, 0xffu, 0x05u, 0x07u, 0x0cu, 0x09u, 0xf1u, 0xc1u, 0x02u, 0xf7u, 0xc1u, 0x02u, 0xfdu, 0xc1u,
    0x02u, 0x03u, 0xc2u, 0x02u, 0x09u, 0xc2u, 0x03u, 0x10u, 0xc2u, 0x06u, 0xe1u, 0xc2u, 0x02u, 0xe7u, 0xc2u, 0x02u,
    0xedu, 0xc2u, 0x02u, 0xf3u, 0xc2u, 0x02u, 0xf9u, 0xc2u, 0x03u, 0x00u, 0xc3u, 0x06u, 0xd1u, 0xc3u, 0x02u, 0xd7u,
    0xc3u, 0x02u, 0xddu, 0xc3u, 0x02u, 0xe3u, 0xc3u, 0x02u, 0xe9u, 0xc3u, 0x03u, 0xf0u, 0xc3u, 0x06u, 0xc1u, 0xc4u,
    0x02u, 0xc7u, 0xc4u, 0x02u, 0xcdu, 0xc4u, 0x02u, 0xd3u, 0xc4u, 0x02u, 0xd9u, 0xc4u, 0x03u, 0xe0u, 0xc4u, 0x06u,
    0xffu, 0x28u, 0xc1u, 0x45u, 0x1fu, 0xc4u, 0x45u, 0xffu, 0x18u, 0x3cu, 0x3au, 0xcau, 0x00u, 0x0eu, 0x00u, 0x0cu,
    0x14u, 0x00u, 0x12u, 0x0eu, 0xffu, 0x1eu, 0x28u, 0xa0u, 0x0eu, 0x06u, 0x03u, 0x00u, 0x3fu, 0x0cu, 0x04u, 0x01u,
    0x02u, 0x06u, 0x06u, 0xffu, 0x12u, 0x0au, 0x01u, 0x01u, 0x06u, 0x06u, 0xffu, 0x18u, 0x10u, 0x01u, 0x00u, 0x06u,
    0x06u, 0xffu, 0x18u, 0x16u, 0x01u, 0x00u, 0x06u, 0x06u, 0xffu, 0x12u, 0x1du, 0x01u, 0x01u, 0x06u, 0x06u, 0xffu,
    0xffu, 0x03u, 0x20u, 0x16u, 0xffu, 0x08u, 0x22u, 0x17u, 0xffu, 0x0fu, 0x20u, 0x08u, 0xffu, 0x15u, 0x22u, 0x02u,
    0xffu, 0xffu, 0x05u, 0x0du, 0x0eu, 0x0eu, 0x91u, 0xc2u, 0x01u, 0x13u, 0xc2u, 0x03u, 0x4eu, 0xc2u, 0x0du, 0x09u,
    0xc3u, 0x01u, 0x11u, 0xc3u, 0x15u, 0x2au, 0xc3u, 0x04u, 0xf9u, 0xc3u, 0x04u, 0x01u, 0xc4u, 0x15u, 0x1au, 0xc4u,
    0x04u, 0xc1u, 0xc4u, 0x04u, 0xc9u, 0xc4u, 0x15u, 0xe2u, 0xc4u, 0x04u, 0xffu, 0x4fu, 0xc1u, 0x45u, 0xffu, 0x18u,
    0x3cu, 0x3au, 0x3au, 0x00u, 0x0eu, 0x00u, 0x08u, 0x13u, 0x00u, 0x0du, 0x13u, 0x00u, 0x13u, 0x13u, 0x00u, 0x18u,
    0x13u, 0xffu, 0xffu, 0x00u, 0x0cu, 0x01u, 0x03u, 0xfeu, 0x18u, 0x06u, 0x00u, 0x00u, 0x05u, 0x06u, 0xffu, 0x0au,
    0x03u, 0x00u, 0x01u, 0x03u, 0xffu, 0x18u, 0x1fu, 0x00u, 0x00u, 0x05u, 0x06u, 0xffu, 0xffu, 0x03u, 0x24u, 0x02u,
    0xffu, 0x0au, 0x0au, 0x08u, 0xffu, 0x0eu, 0x0bu, 0x14u, 0xffu, 0x0eu, 0x18u, 0x14u, 0xffu, 0x16u, 0x0cu, 0x11u,
    0xffu, 0x14u, 0x17u, 0x0bu, 0xffu, 0x15u, 0x23u, 0x02u, 0xffu, 0x15u, 0x02u, 0x02u, 0xffu, 0xffu, 0x03u, 0x01u,
    0x09u, 0x0fu, 0xf1u, 0xc1u, 0x08u, 0xfdu, 0xc1u, 0x01u, 0x02u, 0xc2u, 0x01u, 0x07u, 0xc2u, 0x09u, 0xe5u, 0xc2u,
    0x04u, 0xedu, 0xc2u, 0x01u, 0xf2u, 0xc2u, 0x01u, 0xf7u, 0xc2u, 0x0cu, 0xd1u, 0xc3u, 0x08u, 0xddu, 0xc3u, 0x01u,
    0xe2u, 0xc3u, 0x01u, 0xe7u, 0xc3u, 0x01u, 0xecu, 0xc3u, 0x0au, 0xc1u, 0xc4u, 0x17u, 0xe1u, 0xc4u, 0x05u, 0xffu,
    0x28u, 0xc1u, 0x45u, 0x1fu, 0xc4u, 0x45u, 0xffu, 0x18u, 0x3cu, 0x3au, 0xcau, 0x01u, 0x0fu, 0x00u, 0x0cu, 0x1cu,
    0x00u, 0x12u, 0x03u, 0x00u, 0x18u, 0x09u, 0xffu, 0x00u, 0x3cu, 0x3cu, 0x06u, 0x0eu, 0x01u, 0x0cu, 0x7fu, 0x0cu,
    0x0au, 0x01u, 0x01u, 0x06u, 0xffu, 0x12u, 0x0fu, 0x01u, 0x00u, 0x06u, 0xffu, 0x0cu, 0x14u, 0x01u, 0x01u, 0x06u,
    0xffu, 0x18u, 0x19u, 0x00u, 0x00u, 0x06u, 0xffu, 0xffu, 0x03u, 0x01u, 0x02u, 0xffu, 0x0au, 0x1cu, 0x04u, 0xffu,
    0x0fu, 0x06u, 0x05u, 0xffu, 0x14u, 0x02u, 0x07u, 0xffu, 0x15u, 0x23u, 0x02u, 0xffu, 0xffu, 0x03u, 0x01u, 0x0eu,
    0x0fu, 0xf1u, 0xc1u, 0x01u, 0xf6u, 0xc1u, 0x00u, 0xfau, 0xc1u, 0x00u, 0xfeu, 0xc1u, 0x18u, 0xeeu, 0xc2u, 0x15u,
    0xdeu, 0xc3u, 0x0au, 0xedu, 0xc3u, 0x06u, 0x61u, 0xc4u, 0x03u, 0xc1u, 0xc4u, 0x01u, 0xc6u, 0xc4u, 0x00u, 0xcau,
    0xc4u, 0x00u, 0xceu, 0xc4u, 0x0au, 0xddu, 0xc4u, 0x09u, 0xffu, 0x28u, 0xc1u, 0x45u, 0x4fu, 0xc1u, 0x45u, 0xffu,
    0x14u, 0x3cu, 0x3au, 0x3au, 0x00u, 0x0eu, 0x00u, 0x0cu, 0x14u, 0x00u, 0x12u, 0x14u, 0x00u, 0x18u, 0x0fu, 0xffu,
    0xffu, 0x0eu, 0x01u, 0x04u, 0x06u, 0x7eu, 0x12u, 0x24u, 0x00u, 0x00u, 0x06u, 0xffu, 0x18u, 0x03u, 0x00u, 0x00u,
    0x12u, 0xffu, 0x18u, 0x07u, 0x00u, 0x00u, 0x12u, 0xffu, 0x18u, 0x0bu, 0x00u, 0x00u, 0x12u, 0xffu, 0xffu, 0x03u,
    0x0eu, 0x02u, 0xffu, 0x08u, 0x13u, 0x03u, 0xffu, 0x09u, 0x19u, 0x09u, 0xffu, 0x0fu, 0x10u, 0x06u, 0xffu, 0x0fu,
    0x1eu, 0x01u, 0xffu, 0x0fu, 0x21u, 0x01u, 0xffu, 0x15u, 0x1fu, 0x02u, 0xffu, 0xffu, 0x03u, 0x01u, 0x0eu, 0x0cu,
    0xf1u, 0xc1u, 0x08u, 0xfdu, 0xc1u, 0x0du, 0x0eu, 0xc2u, 0x08u, 0xe4u, 0xc2u, 0x05u, 0xedu, 0xc2u, 0x0du, 0xfeu,
    0xc2u, 0x05u, 0xd4u, 0xc3u, 0x0du, 0xe5u, 0xc3u, 0x0eu, 0xc1u, 0xc4u, 0x10u, 0xd5u, 0xc4u, 0x11u, 0xffu, 0x4fu,
    0xc1u, 0x45u, 0xf8u, 0xc3u, 0x45u, 0xffu, 0x0eu, 0x3cu, 0xcau, 0x3au, 0x00u, 0x0eu, 0x00u, 0x06u, 0x14u, 0x00u,
    0x0cu, 0x11u, 0x00u, 0x12u, 0x1bu, 0x00u, 0x18u, 0x1bu, 0xffu, 0xffu, 0x05u, 0x07u, 0x0au, 0x02u, 0xfeu, 0x0cu,
    0x0au, 0x00u, 0x00u, 0x06u, 0xffu, 0x0cu, 0x1bu, 0x00u, 0x00u, 0x06u, 0xffu, 0x12u, 0x01u, 0x00u, 0x00u, 0x06u,
    0xffu, 0x12u, 0x24u, 0x00u, 0x00u, 0x06u, 0xffu, 0x18u, 0x12u, 0x00u, 0x00u, 0x06u, 0xffu, 0xffu, 0x03u, 0x21u,
    0x02u, 0xffu, 0x09u, 0x0eu, 0x08u, 0xffu, 0x08u, 0x16u, 0x07u, 0xffu, 0x15u, 0x07u, 0x02u, 0xffu, 0xffu, 0x05u,
    0x01u, 0x0fu, 0x0eu, 0xf1u, 0xc1u, 0x13u, 0x08u, 0xc2u, 0x01u, 0x0du, 0xc2u, 0x09u, 0xe1u, 0xc2u, 0x09u, 0xeeu,
    0xc2u, 0x01u, 0xf3u, 0xc2u, 0x01u, 0xf8u, 0xc2u, 0x01u, 0xfdu, 0xc2u, 0x09u, 0xd4u, 0xc3u, 0x01u, 0xd9u, 0xc3u,
    0x01u, 0xdeu, 0xc3u, 0x01u, 0xe3u, 0xc3u, 0x13u, 0xc4u, 0xc4u, 0x01u, 0xc9u, 0xc4u, 0x1du, 0xffu, 0x28u, 0xc1u,
    0x45u, 0xffu, 0x18u, 0x3cu, 0x3au, 0x3au, 0x00u, 0x0eu, 0x00u, 0x06u, 0x1fu, 0x00u, 0x0cu, 0x06u, 0x00u, 0x12u,
    0x17u, 0x00u, 0x18u, 0x0fu, 0xffu, 0xffu, 0x06u, 0x01u, 0x0du, 0x06u, 0xfeu, 0x0cu, 0x15u, 0x00u, 0x00u, 0x06u,
    0xffu, 0x0cu, 0x1au, 0x00u, 0x00u, 0x06u, 0xffu, 0x12u, 0x0bu, 0x00u, 0x00u, 0x06u, 0xffu, 0x12u, 0x10u, 0x00u,
    0x00u, 0x06u, 0xffu, 0x18u, 0x01u, 0x00u, 0x00u, 0x06u, 0xffu, 0x18u, 0x06u, 0x00u, 0x00u, 0x06u, 0xffu, 0xffu,
    0x03u, 0x05u, 0x02u, 0xffu, 0x0fu, 0x19u, 0x08u, 0xffu, 0x0fu, 0x21u, 0x09u, 0xffu, 0x14u, 0x0eu, 0x03u, 0xffu,
    0x15u, 0x14u, 0x06u, 0xffu, 0x15u, 0x18u, 0x06u, 0xffu, 0x15u, 0x1cu, 0x06u, 0xffu, 0x15u, 0x0au, 0x02u, 0xffu,
    0xffu, 0x03u, 0x0eu, 0x09u, 0x0fu, 0xf4u, 0xc1u, 0x1fu, 0xe4u, 0xc2u, 0x1fu, 0xd4u, 0xc3u, 0x1fu, 0xc4u, 0xc4u,
    0x1fu, 0xffu, 0x28u, 0xc1u, 0x45u, 0x1fu, 0xc4u, 0x45u, 0xffu, 0x0eu, 0x4au, 0x3au, 0xcau, 0x00u, 0x0eu, 0x00u,
    0x06u, 0x12u, 0x00u, 0x0cu, 0x1cu, 0x00u, 0x12u, 0x08u, 0x00u, 0x18u, 0x12u, 0xffu, 0xffu, 0x01u, 0x00u, 0x04u,
    0x06u, 0xfeu, 0x0cu, 0x01u, 0x01u, 0x02u, 0x06u, 0x06u, 0xffu, 0x18u, 0x24u, 0x02u, 0x00u, 0x06u, 0xffu, 0xffu,
    0x03u, 0x05u, 0x02u, 0xffu, 0x15u, 0x20u, 0x02u, 0xffu, 0x07u, 0x1au, 0x14u, 0xffu, 0x0du, 0x11u, 0x14u, 0xffu,
    0x13u, 0x0bu, 0x14u, 0xffu, 0x0eu, 0x16u, 0x0bu, 0xffu, 0xffu, 0x07u, 0x0fu, 0x02u, 0x0cu, 0xf4u, 0xc1u, 0x0au,
    0xb9u, 0xc1u, 0x0au, 0x80u, 0xc2u, 0x0bu, 0x48u, 0xc3u, 0x0bu, 0x84u, 0xc3u, 0x09u, 0x0cu, 0xc4u, 0x0du, 0xc4u,
    0xc4u, 0x0au, 0xd2u, 0xc4u, 0x14u, 0xffu, 0xf8u, 0xc3u, 0x45u, 0x1fu, 0xc4u, 0x45u, 0xffu, 0x0eu, 0x3cu, 0xcau,
    0xcau, 0x00u, 0x0eu, 0x00u, 0x06u, 0x0au, 0x00u, 0x09u, 0x1eu, 0x00u, 0x13u, 0x18u, 0xffu, 0xffu, 0x09u, 0x01u,
    0x0au, 0x07u, 0x7eu, 0x18u, 0x01u, 0x00u, 0x00u, 0x08u, 0x0au, 0xffu, 0x06u, 0x0fu, 0x00u, 0x01u, 0x12u, 0xffu,
    0xffu, 0x15u, 0x06u, 0x02u, 0xffu, 0x02u, 0x1bu, 0x04u, 0xffu, 0x0bu, 0x1eu, 0x05u, 0xffu, 0x0fu, 0x15u, 0x0au,
    0xffu, 0xffu, 0x05u, 0x01u, 0x0eu, 0x0eu, 0xf4u, 0xc1u, 0x10u, 0x0eu, 0xc2u, 0x08u, 0xe4u, 0xc2u, 0x12u, 0xfdu,
    0xc2u, 0x06u, 0xd4u, 0xc3u, 0x14u, 0xedu, 0xc3u, 0x06u, 0xc4u, 0xc4u, 0x16u, 0xddu, 0xc4u, 0x06u, 0xffu, 0x4fu,
    0xc1u, 0x45u, 0xffu, 0x18u, 0x3cu, 0x3au, 0x3au, 0x00u, 0x0eu, 0x00u, 0x0cu, 0x0au, 0x00u, 0x18u, 0x0au, 0x00u,
    0x12u, 0x20u, 0xffu, 0xffu, 0x06u, 0x03u, 0x0du, 0x00u, 0x7eu, 0x18u, 0x01u, 0x00u, 0x00u, 0x06u, 0x06u, 0x06u,
    0xffu, 0x18u, 0x24u, 0x00u, 0x00u, 0x06u, 0x06u, 0xffu, 0xffu, 0x03u, 0x22u, 0x02u, 0xffu, 0x08u, 0x07u, 0x00u,
    0xffu, 0x09u, 0x1fu, 0x06u, 0xffu, 0x0eu, 0x07u, 0x03u, 0xffu, 0x15u, 0x09u, 0x08u, 0xffu, 0x15u, 0x12u, 0x02u,
    0xffu, 0x15u, 0x1du, 0x02u, 0xffu, 0xffu, 0x03u, 0x0eu, 0x0fu, 0x0eu, 0xc1u, 0xc4u, 0x25u, 0xffu, 0xf8u, 0xc3u,
    0x46u, 0xffu, 0x0eu, 0x3cu, 0xcau, 0xcau, 0x00u, 0x0eu, 0xffu, 0xffu, 0x09u, 0x0au, 0x0du, 0x0du, 0xeeu, 0xffu,
    0x04u, 0x04u, 0x18u, 0xffu, 0x04u, 0x08u, 0x19u, 0xffu, 0x04u, 0x0cu, 0x18u, 0xffu, 0x04u, 0x10u, 0x19u, 0xffu,
    0x04u, 0x14u, 0x18u, 0xffu, 0x04u, 0x18u, 0x19u, 0xffu, 0x04u, 0x1cu, 0x18u, 0xffu, 0x04u, 0x20u, 0x19u, 0xffu,
    0x07u, 0x04u, 0x19u, 0xffu, 0x07u, 0x08u, 0x18u, 0xffu, 0x07u, 0x0cu, 0x19u, 0xffu, 0x07u, 0x10u, 0x18u, 0xffu,
    0x07u, 0x14u, 0x19u, 0xffu, 0x07u, 0x18u, 0x18u, 0xffu, 0x07u, 0x1cu, 0x19u, 0xffu, 0x07u, 0x20u, 0x18u, 0xffu,
    0x0au, 0x04u, 0x18u, 0xffu, 0x0au, 0x08u, 0x19u, 0xffu, 0x0au, 0x0cu, 0x18u, 0xffu, 0x0au, 0x10u, 0x19u, 0xffu,
    0x0au, 0x14u, 0x18u, 0xffu, 0x0au, 0x18u, 0x19u, 0xffu, 0x0au, 0x1cu, 0x18u, 0xffu, 0x0au, 0x20u, 0x19u, 0xffu,
    0x0du, 0x04u, 0x19u, 0xffu, 0x0du, 0x08u, 0x18u, 0xffu, 0x0du, 0x0cu, 0x19u, 0xffu, 0x0du, 0x10u, 0x18u, 0xffu,
    0x0du, 0x14u, 0x19u, 0xffu, 0x0du, 0x18u, 0x18u, 0xffu, 0x0du, 0x1cu, 0x19u, 0xffu, 0x0du, 0x20u, 0x18u, 0xffu,
    0x12u, 0x11u, 0x1au, 0xfbu, 0xffu, 0x07u, 0x0eu, 0x0fu, 0x0eu, 0xc1u, 0xc4u, 0x25u, 0xffu, 0x1fu, 0xc4u, 0x45u,
    0xffu, 0x00u, 0x44u, 0x00u, 0xcau, 0x0eu, 0x0eu, 0xffu, 0xffu, 0x09u, 0x0au, 0x0du, 0x0du, 0xeeu, 0xffu, 0x04u,
    0x04u, 0x18u, 0xffu, 0x04u, 0x08u, 0x19u, 0xffu, 0x04u, 0x0cu, 0x18u, 0xffu, 0x04u, 0x10u, 0x19u, 0xffu, 0x04u,
    0x14u, 0x18u, 0xffu, 0x04u, 0x18u, 0x19u, 0xffu, 0x04u, 0x1cu, 0x18u, 0xffu, 0x04u, 0x20u, 0x19u, 0xffu, 0x07u,
    0x04u, 0x19u, 0xffu, 0x07u, 0x08u, 0x18u, 0xffu, 0x07u, 0x0cu, 0x19u, 0xffu, 0x07u, 0x10u, 0x18u, 0xffu, 0x07u,
    0x14u, 0x19u, 0xffu, 0x07u, 0x18u, 0x18u, 0xffu, 0x07u, 0x1cu, 0x19u, 0xffu, 0x07u, 0x20u, 0x18u, 0xffu, 0x0au,
    0x04u, 0x18u, 0xffu, 0x0au, 0x08u, 0x19u, 0xffu, 0x0au, 0x0cu, 0x18u, 0xffu, 0x0au, 0x10u, 0x19u, 0xffu, 0x0au,
    0x14u, 0x18u, 0xffu, 0x0au, 0x18u, 0x19u, 0xffu, 0x0au, 0x1cu, 0x18u, 0xffu, 0x0au, 0x20u, 0x19u, 0xffu, 0x0du,
    0x04u, 0x19u, 0xffu, 0x0du, 0x08u, 0x18u, 0xffu, 0x0du, 0x0cu, 0x19u, 0xffu, 0x0du, 0x10u, 0x18u, 0xffu, 0x0du,
    0x14u, 0x19u, 0xffu, 0x0du, 0x18u, 0x18u, 0xffu, 0x0du, 0x1cu, 0x19u, 0xffu, 0x0du, 0x20u, 0x18u, 0xffu, 0x12u,
    0x11u, 0x1au, 0xfbu, 0xffu
};

static const uint16_t im_room_ptrs[32] = {
    0x070au, 0x0addu, 0x0392u, 0x078bu, 0x0cb9u, 0x05aeu, 0x01f2u, 0x0255u,
    0x0c61u, 0x0b5cu, 0x0a5eu, 0x0688u, 0x0944u, 0x0323u, 0x02acu, 0x0468u,
    0x0bcfu, 0x0d76u, 0x0880u, 0x04ccu, 0x08eeu, 0x0547u, 0x00cau, 0x0000u,
    0x0d12u, 0x062au, 0x0189u, 0x0e15u, 0x09e2u, 0x081cu, 0x03fau, 0x0061u
};

static const uint8_t im_lift_reset_data[630] = {
    0x18u, 0x01u, 0x01u, 0x00u, 0x06u, 0x06u, 0xffu, 0x18u, 0x24u, 0x02u, 0x00u, 0x06u, 0xffu, 0xffu, 0x0cu, 0x01u,
    0x01u, 0x02u, 0x06u, 0x06u, 0xffu, 0x0fu, 0x24u, 0x00u, 0x00u, 0x06u, 0xffu, 0x18u, 0x13u, 0x01u, 0x00u, 0x03u,
    0x03u, 0x03u, 0x03u, 0x03u, 0xffu, 0xffu, 0x0cu, 0x04u, 0x01u, 0x02u, 0x06u, 0x06u, 0xffu, 0x12u, 0x0au, 0x01u,
    0x01u, 0x06u, 0x06u, 0xffu, 0x18u, 0x10u, 0x01u, 0x00u, 0x06u, 0x06u, 0xffu, 0x0cu, 0x16u, 0x01u, 0x02u, 0x06u,
    0x06u, 0xffu, 0x12u, 0x1cu, 0x02u, 0x01u, 0x06u, 0xffu, 0xffu, 0x06u, 0x01u, 0x00u, 0x03u, 0x06u, 0x06u, 0x06u,
    0xffu, 0xffu, 0x18u, 0x13u, 0x00u, 0x00u, 0x06u, 0xffu, 0x12u, 0x01u, 0x01u, 0x00u, 0x06u, 0xffu, 0x12u, 0x24u,
    0x01u, 0x00u, 0x06u, 0xffu, 0xffu, 0x06u, 0x10u, 0x00u, 0x03u, 0x06u, 0x06u, 0x06u, 0xffu, 0x18u, 0x14u, 0x00u,
    0x00u, 0x06u, 0x06u, 0x06u, 0xffu, 0xffu, 0x18u, 0x04u, 0x00u, 0x00u, 0x06u, 0x0cu, 0xffu, 0x06u, 0x10u, 0x00u,
    0x01u, 0x0cu, 0xffu, 0x18u, 0x21u, 0x00u, 0x00u, 0x06u, 0x06u, 0x06u, 0xffu, 0xffu, 0x18u, 0x01u, 0x00u, 0x00u,
    0x06u, 0xffu, 0x12u, 0x0eu, 0x00u, 0x00u, 0x03u, 0xffu, 0x0fu, 0x1au, 0x00u, 0x02u, 0x06u, 0x03u, 0x03u, 0x03u,
    0x03u, 0xffu, 0xffu, 0x06u, 0x12u, 0x00u, 0x01u, 0x06u, 0xffu, 0x12u, 0x09u, 0x01u, 0x01u, 0x06u, 0xffu, 0x12u,
    0x1du, 0x01u, 0x01u, 0x06u, 0xffu, 0xffu, 0x18u, 0x04u, 0x00u, 0x00u, 0x06u, 0xffu, 0x12u, 0x0fu, 0x02u, 0x01u,
    0x06u, 0xffu, 0x18u, 0x15u, 0x01u, 0x00u, 0x06u, 0xffu, 0x0cu, 0x24u, 0x00u, 0x00u, 0x06u, 0xffu, 0xffu, 0x0eu,
    0x01u, 0x00u, 0x00u, 0x0au, 0xffu, 0x18u, 0x11u, 0x01u, 0x00u, 0x06u, 0x06u, 0xffu, 0x18u, 0x14u, 0x01u, 0x00u,
    0x06u, 0xffu, 0x12u, 0x24u, 0x01u, 0x01u, 0x06u, 0xffu, 0x18u, 0x03u, 0x00u, 0x00u, 0x05u, 0xffu, 0xffu, 0x0cu,
    0x01u, 0x00u, 0x00u, 0x06u, 0xffu, 0x12u, 0x24u, 0x00u, 0x00u, 0x06u, 0xffu, 0x18u, 0x01u, 0x00u, 0x00u, 0x06u,
    0xffu, 0xffu, 0x06u, 0x05u, 0x00u, 0x02u, 0x06u, 0x06u, 0xffu, 0x12u, 0x02u, 0x00u, 0x01u, 0x06u, 0xffu, 0x06u,
    0x22u, 0x00u, 0x03u, 0x06u, 0x06u, 0x06u, 0xffu, 0x0fu, 0x17u, 0x00u, 0x01u, 0x06u, 0xffu, 0xffu, 0x18u, 0x01u,
    0x02u, 0x00u, 0x06u, 0xffu, 0x18u, 0x12u, 0x02u, 0x00u, 0x06u, 0xffu, 0x18u, 0x24u, 0x02u, 0x00u, 0x06u, 0xffu,
    0xffu, 0x18u, 0x01u, 0x01u, 0x00u, 0x06u, 0xffu, 0x18u, 0x0bu, 0x01u, 0x00u, 0x06u, 0xffu, 0x12u, 0x15u, 0x01u,
    0x00u, 0x06u, 0xffu, 0x12u, 0x1fu, 0x01u, 0x00u, 0x06u, 0xffu, 0xffu, 0x18u, 0x13u, 0x00u, 0x00u, 0x06u, 0x03u,
    0xffu, 0xffu, 0x0cu, 0x14u, 0x01u, 0x01u, 0x06u, 0xffu, 0x0cu, 0x1fu, 0x01u, 0x01u, 0x06u, 0xffu, 0x12u, 0x05u,
    0x00u, 0x01u, 0x06u, 0xffu, 0x12u, 0x0au, 0x00u, 0x01u, 0x06u, 0xffu, 0x12u, 0x0fu, 0x00u, 0x01u, 0x06u, 0xffu,
    0xffu, 0x15u, 0x01u, 0x00u, 0x00u, 0x06u, 0x05u, 0xffu, 0xffu, 0x06u, 0x24u, 0x00u, 0x01u, 0x06u, 0xffu, 0x0cu,
    0x08u, 0x00u, 0x01u, 0x06u, 0xffu, 0x0cu, 0x13u, 0x00u, 0x01u, 0x06u, 0xffu, 0x0cu, 0x1du, 0x00u, 0x01u, 0x06u,
    0xffu, 0xffu, 0x06u, 0x12u, 0x00u, 0x03u, 0x06u, 0x06u, 0x06u, 0xffu, 0xffu, 0x0cu, 0x04u, 0x01u, 0x02u, 0x06u,
    0x06u, 0xffu, 0x12u, 0x0au, 0x01u, 0x01u, 0x06u, 0x06u, 0xffu, 0x18u, 0x10u, 0x01u, 0x00u, 0x06u, 0x06u, 0xffu,
    0x18u, 0x16u, 0x01u, 0x00u, 0x06u, 0x06u, 0xffu, 0x12u, 0x1du, 0x01u, 0x01u, 0x06u, 0x06u, 0xffu, 0xffu, 0x18u,
    0x06u, 0x00u, 0x00u, 0x05u, 0x06u, 0xffu, 0x0au, 0x03u, 0x00u, 0x01u, 0x03u, 0xffu, 0x18u, 0x1fu, 0x00u, 0x00u,
    0x05u, 0x06u, 0xffu, 0xffu, 0x0cu, 0x0au, 0x01u, 0x01u, 0x06u, 0xffu, 0x12u, 0x0fu, 0x01u, 0x00u, 0x06u, 0xffu,
    0x0cu, 0x14u, 0x01u, 0x01u, 0x06u, 0xffu, 0x18u, 0x19u, 0x00u, 0x00u, 0x06u, 0xffu, 0xffu, 0x12u, 0x24u, 0x00u,
    0x00u, 0x06u, 0xffu, 0x18u, 0x03u, 0x00u, 0x00u, 0x12u, 0xffu, 0x18u, 0x07u, 0x00u, 0x00u, 0x12u, 0xffu, 0x18u,
    0x0bu, 0x00u, 0x00u, 0x12u, 0xffu, 0xffu, 0x0cu, 0x0au, 0x00u, 0x00u, 0x06u, 0xffu, 0x0cu, 0x1bu, 0x00u, 0x00u,
    0x06u, 0xffu, 0x12u, 0x01u, 0x00u, 0x00u, 0x06u, 0xffu, 0x12u, 0x24u, 0x00u, 0x00u, 0x06u, 0xffu, 0x18u, 0x12u,
    0x00u, 0x00u, 0x06u, 0xffu, 0xffu, 0x0cu, 0x15u, 0x00u, 0x00u, 0x06u, 0xffu, 0x0cu, 0x1au, 0x00u, 0x00u, 0x06u,
    0xffu, 0x12u, 0x0bu, 0x00u, 0x00u, 0x06u, 0xffu, 0x12u, 0x10u, 0x00u, 0x00u, 0x06u, 0xffu, 0x18u, 0x01u, 0x00u,
    0x00u, 0x06u, 0xffu, 0x18u, 0x06u, 0x00u, 0x00u, 0x06u, 0xffu, 0xffu, 0x0cu, 0x01u, 0x01u, 0x02u, 0x06u, 0x06u,
    0xffu, 0x18u, 0x24u, 0x02u, 0x00u, 0x06u, 0xffu, 0xffu, 0x18u, 0x01u, 0x00u, 0x00u, 0x08u, 0x0au, 0xffu, 0x06u,
    0x0fu, 0x00u, 0x01u, 0x12u, 0xffu, 0xffu, 0x18u, 0x01u, 0x00u, 0x00u, 0x06u, 0x06u, 0x06u, 0xffu, 0x18u, 0x24u,
    0x00u, 0x00u, 0x06u, 0x06u, 0xffu, 0xffu
};

static const uint16_t im_lift_reset_offsets[29] = {
    0x002eu, 0x0091u, 0x013du, 0x01d4u, 0x0235u, 0x02f5u, 0x0363u, 0x03d2u,
    0x0440u, 0x04a2u, 0x0512u, 0x058au, 0x05fdu, 0x0664u, 0x06d4u, 0x0762u,
    0x07e0u, 0x085fu, 0x08c0u, 0x091eu, 0x09adu, 0x0a28u, 0x0aafu, 0x0b26u,
    0x0b9fu, 0x0c1bu, 0x0c92u, 0x0cf3u, 0x0d49u
};

static const uint16_t im_robot_room_offsets[30] = {
    0x001bu, 0x0085u, 0x012au, 0x01c5u, 0x0222u, 0x029au, 0x02e2u, 0x0353u,
    0x03bfu, 0x042du, 0x0498u, 0x0502u, 0x057au, 0x05f0u, 0x0651u, 0x06c1u,
    0x0752u, 0x07cdu, 0x084cu, 0x08adu, 0x0915u, 0x099eu, 0x0a15u, 0x0a9du,
    0x0b16u, 0x0b8cu, 0x0c08u, 0x0c7fu, 0x0ce3u, 0x0d39u
};

static const uint8_t im_robot_type_tbl[32] = {
    0x06u, 0x0fu, 0x71u, 0x76u, 0x79u, 0x03u, 0x7cu, 0x93u, 0x91u, 0x8fu, 0x50u, 0xeeu, 0xf0u, 0xf2u, 0x9fu, 0x50u,
    0x00u, 0x04u, 0x19u, 0x1bu, 0x1du, 0xb1u, 0xb3u, 0xb5u, 0xbfu, 0xddu, 0xc7u, 0xd2u, 0x30u, 0xa7u, 0x04u, 0x04u
};

static const uint16_t im_furn_item_offsets[128] = {
    0x003fu, 0x0043u, 0x0047u, 0x004bu, 0x004fu, 0x0053u, 0x0057u, 0x00b0u,
    0x00b4u, 0x00b8u, 0x00bcu, 0x00c0u, 0x00c4u, 0x0167u, 0x016bu, 0x016fu,
    0x0173u, 0x0177u, 0x017bu, 0x017fu, 0x0183u, 0x0187u, 0x01e4u, 0x01e8u,
    0x01ecu, 0x01f0u, 0x024bu, 0x0253u, 0x030du, 0x0311u, 0x0315u, 0x0319u,
    0x031du, 0x031du, 0x037cu, 0x0380u, 0x0384u, 0x0388u, 0x038cu, 0x03ecu,
    0x03f0u, 0x03f4u, 0x045au, 0x045eu, 0x0462u, 0x0466u, 0x04c6u, 0x04cau,
    0x0539u, 0x053du, 0x0541u, 0x0545u, 0x05a4u, 0x05a8u, 0x05acu, 0x061cu,
    0x0620u, 0x0620u, 0x067au, 0x067eu, 0x0686u, 0x06f0u, 0x06f4u, 0x06f8u,
    0x06fcu, 0x0700u, 0x0704u, 0x076du, 0x0771u, 0x0775u, 0x0779u, 0x077du,
    0x0781u, 0x0785u, 0x0802u, 0x0806u, 0x080au, 0x080eu, 0x0812u, 0x086au,
    0x086eu, 0x0872u, 0x0876u, 0x087au, 0x08e0u, 0x08e4u, 0x08e8u, 0x092au,
    0x092eu, 0x0932u, 0x0936u, 0x093au, 0x093eu, 0x09d4u, 0x09d8u, 0x09dcu,
    0x0a44u, 0x0a48u, 0x0a4cu, 0x0a50u, 0x0a54u, 0x0acfu, 0x0ad3u, 0x0ad7u,
    0x0b46u, 0x0b4au, 0x0b4eu, 0x0b52u, 0x0b56u, 0x0bc5u, 0x0bc9u, 0x0c47u,
    0x0c4bu, 0x0c4fu, 0x0c53u, 0x0c57u, 0x0c5bu, 0x0cabu, 0x0cafu, 0x0cb3u,
    0x0cb7u, 0x0d08u, 0x0d0cu, 0x0d10u, 0x0d60u, 0x0d64u, 0x0d68u, 0x0d6cu
};

static const uint16_t im_furn_art_off[27] = {
    0x0000u, 0x0018u, 0x0024u, 0x0036u, 0x0126u, 0x013eu, 0x005eu, 0x0070u,
    0x0090u, 0x00bau, 0x00c6u, 0x010eu, 0x0150u, 0x0180u, 0x01a0u, 0x01a2u,
    0x01c6u, 0x01aeu, 0x01d2u, 0x01deu, 0x01e6u, 0x0204u, 0x027cu, 0x02a0u,
    0x02b8u, 0x02d0u, 0x02e8u
};

static const uint8_t im_furn_cnt[27] = {
    0x0bu, 0x05u, 0x08u, 0x13u, 0x0bu, 0x08u, 0x08u, 0x0fu, 0x14u, 0x05u, 0x23u, 0x0bu, 0x17u, 0x0fu, 0x00u, 0x05u,
    0x05u, 0x0bu, 0x05u, 0x03u, 0x0eu, 0x1du, 0x11u, 0x0bu, 0x0bu, 0x0bu, 0x23u
};

static const uint8_t im_furn_w[27] = {
    0x02u, 0x01u, 0x02u, 0x04u, 0x05u, 0x02u, 0x02u, 0x03u, 0x06u, 0x01u, 0x08u, 0x02u, 0x05u, 0x03u, 0x00u, 0x02u,
    0x01u, 0x05u, 0x01u, 0x01u, 0x02u, 0x05u, 0x05u, 0x02u, 0x03u, 0x03u, 0x05u
};

static const uint8_t im_furn_stime[27] = {
    0x50u, 0x30u, 0xffu, 0x20u, 0x90u, 0xc0u, 0x60u, 0x70u, 0xf0u, 0x40u, 0xd0u, 0x70u, 0x10u, 0xa0u, 0x40u, 0x30u,
    0x20u, 0x90u, 0x40u, 0x20u, 0xe0u, 0x00u, 0xe0u, 0xb0u, 0x00u, 0x00u, 0x00u
};

static const uint8_t im_furn_art[816] = {
    0x0cu, 0x0cu, 0x0fu, 0x0cu, 0x0cu, 0x0fu, 0x0cu, 0x0cu, 0x0fu, 0x0eu, 0x0eu, 0x0eu, 0x14u, 0x13u, 0x12u, 0x17u,
    0x16u, 0x15u, 0x1au, 0x19u, 0x18u, 0x1cu, 0x1cu, 0x1bu, 0x0eu, 0x0eu, 0x0eu, 0x0eu, 0x0du, 0x0du, 0x1eu, 0x1du,
    0x20u, 0x1fu, 0x21u, 0x21u, 0x08u, 0x08u, 0x08u, 0x0eu, 0x0eu, 0x0eu, 0x08u, 0x08u, 0x08u, 0x24u, 0x23u, 0x22u,
    0x27u, 0x26u, 0x25u, 0x29u, 0x2au, 0x28u, 0x0eu, 0x0eu, 0x0eu, 0x0eu, 0x0eu, 0x0eu, 0x0eu, 0x0eu, 0x0eu, 0x0eu,
    0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x0eu, 0x0eu, 0x0eu, 0x0eu, 0x0eu, 0x2bu, 0x2bu, 0x2bu, 0x2bu, 0x2bu, 0x52u,
    0x52u, 0x52u, 0x52u, 0x2cu, 0x2du, 0x2eu, 0x2eu, 0x2eu, 0x2fu, 0x30u, 0x30u, 0x30u, 0x30u, 0x30u, 0x08u, 0x08u,
    0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x53u, 0x31u, 0x53u, 0x34u, 0x33u, 0x32u, 0x37u, 0x36u, 0x35u,
    0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x0cu, 0x0fu, 0x0du, 0x0eu, 0x08u, 0x08u, 0x08u, 0x08u,
    0x3bu, 0x3au, 0x39u, 0x38u, 0x52u, 0x52u, 0x52u, 0x3cu, 0x40u, 0x3fu, 0x3eu, 0x3du, 0x43u, 0x42u, 0x42u, 0x41u,
    0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x0cu, 0x0cu, 0x0cu, 0x08u, 0x08u, 0x08u, 0x08u,
    0x0cu, 0x0cu, 0x0cu, 0x08u, 0x08u, 0x53u, 0x57u, 0x56u, 0x55u, 0x54u, 0x53u, 0x53u, 0x5eu, 0x5du, 0x5cu, 0x5bu,
    0x5au, 0x59u, 0x58u, 0x65u, 0x64u, 0x63u, 0x62u, 0x61u, 0x60u, 0x5fu, 0x0eu, 0x0eu, 0x0eu, 0x0eu, 0x08u, 0x08u,
    0x67u, 0x66u, 0x69u, 0x68u, 0x6bu, 0x6au, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x09u,
    0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u,
    0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x6eu, 0x6du, 0x6du, 0x6du, 0x6du, 0x6du,
    0x6du, 0x6du, 0x6cu, 0x73u, 0x70u, 0x72u, 0x71u, 0x70u, 0x72u, 0x71u, 0x70u, 0x6fu, 0x53u, 0x75u, 0x7au, 0x79u,
    0x78u, 0x77u, 0x76u, 0x75u, 0x74u, 0x53u, 0x7cu, 0x81u, 0x80u, 0x7fu, 0x7eu, 0x7du, 0x7cu, 0x7bu, 0x01u, 0x01u,
    0x01u, 0x06u, 0x0eu, 0x06u, 0x06u, 0x0eu, 0x06u, 0x0eu, 0x0eu, 0x0eu, 0x83u, 0x82u, 0x53u, 0x53u, 0x85u, 0x84u,
    0x88u, 0x87u, 0x86u, 0x8bu, 0x8au, 0x89u, 0x06u, 0x06u, 0x06u, 0x06u, 0x06u, 0x06u, 0x08u, 0x08u, 0x08u, 0x08u,
    0x08u, 0x08u, 0x8cu, 0x8du, 0x8du, 0x8du, 0x8eu, 0x8fu, 0x90u, 0x91u, 0x91u, 0x91u, 0x91u, 0x92u, 0x08u, 0x08u,
    0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x93u, 0x94u, 0x95u, 0x96u, 0x97u, 0x98u, 0x99u, 0x9au, 0x9bu,
    0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u,
    0x09u, 0x01u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0xa9u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0xaau, 0x53u,
    0x53u, 0xabu, 0x53u, 0x53u, 0xacu, 0xadu, 0xadu, 0xaeu, 0xadu, 0xafu, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u,
    0x01u, 0x01u, 0x01u, 0x01u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u,
    0x53u, 0x9cu, 0x9du, 0x53u, 0x53u, 0x9eu, 0x9fu, 0x53u, 0xa0u, 0xa1u, 0xa2u, 0xa3u, 0xa4u, 0xa5u, 0xa6u, 0xa7u,
    0x0eu, 0xa8u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x01u, 0xb0u, 0xb1u, 0xb2u, 0xb3u, 0xb4u, 0xb5u, 0x03u, 0x06u,
    0x06u, 0x06u, 0x06u, 0x03u, 0x0bu, 0x0bu, 0x0bu, 0x0bu, 0x0bu, 0x0bu, 0xb6u, 0xb7u, 0x52u, 0x52u, 0xb8u, 0xb9u,
    0xbau, 0xbbu, 0xbbu, 0xbbu, 0xbbu, 0xbcu, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0xbdu, 0x53u, 0x53u, 0xbeu,
    0x53u, 0xbfu, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0xc0u, 0xc1u, 0xc2u, 0xc3u, 0xc4u, 0xc5u, 0x08u, 0x08u,
    0x08u, 0x08u, 0xc6u, 0xc7u, 0xc8u, 0xc9u, 0x08u, 0x0au, 0x0du, 0x0eu, 0x0au, 0x0du, 0x0eu, 0x0eu, 0x0au, 0x0du,
    0x0fu, 0x09u, 0x0du, 0x0fu, 0x09u, 0xcau, 0xcbu, 0xccu, 0xcdu, 0xceu, 0xcfu, 0xd0u, 0xd1u, 0xd2u, 0xd3u, 0xd4u,
    0xd5u, 0xd6u, 0xd7u, 0xd8u, 0x08u, 0x0eu, 0x0eu, 0x0eu, 0x0eu, 0x08u, 0x08u, 0x0eu, 0x0eu, 0x0eu, 0x0eu, 0x08u,
    0x08u, 0x0eu, 0x0eu, 0x0eu, 0x0eu, 0x08u, 0x08u, 0x0eu, 0x0eu, 0x0eu, 0x0eu, 0x08u, 0x08u, 0x0eu, 0x0eu, 0x0eu,
    0x0eu, 0x08u, 0xd9u, 0x44u, 0x44u, 0x44u, 0x44u, 0xddu, 0xdeu, 0x52u, 0x52u, 0x52u, 0x52u, 0xe3u, 0xdeu, 0x52u,
    0x52u, 0x52u, 0x52u, 0xe3u, 0xdeu, 0x52u, 0x52u, 0x52u, 0x52u, 0xe3u, 0xe9u, 0xffu, 0xffu, 0xffu, 0xffu, 0xecu,
    0x08u, 0x01u, 0x01u, 0x01u, 0x01u, 0x08u, 0x08u, 0x01u, 0x01u, 0x01u, 0x01u, 0x08u, 0x08u, 0x01u, 0x01u, 0x01u,
    0x01u, 0x08u, 0x08u, 0x01u, 0x01u, 0x01u, 0x01u, 0x08u, 0x08u, 0x01u, 0x01u, 0x01u, 0x01u, 0x08u, 0xd9u, 0xdau,
    0xdbu, 0xdbu, 0xdcu, 0xddu, 0xdeu, 0xdfu, 0xe0u, 0xe1u, 0xe2u, 0xe3u, 0xdeu, 0x52u, 0xe4u, 0x52u, 0xedu, 0xe3u,
    0xdeu, 0xe5u, 0xe6u, 0xe7u, 0xe8u, 0xe3u, 0xe9u, 0xeau, 0x52u, 0x52u, 0xebu, 0xecu, 0x08u, 0x08u, 0x08u, 0x08u,
    0x08u, 0x0bu, 0x0bu, 0x0bu, 0x0bu, 0x0bu, 0x0bu, 0x0bu, 0x0bu, 0x0bu, 0x0bu, 0x0bu, 0x0bu, 0x0bu, 0x53u, 0x53u,
    0xeeu, 0xefu, 0xf0u, 0xf1u, 0xa0u, 0xf2u, 0xf3u, 0xf4u, 0xf5u, 0xf6u, 0xa4u, 0xa5u, 0xa6u, 0xf7u, 0xf8u, 0xf9u,
    0x08u, 0x08u, 0x0bu, 0x08u, 0x08u, 0x0bu, 0x08u, 0x08u, 0x0bu, 0x08u, 0x08u, 0x08u, 0xfau, 0xfau, 0xfbu, 0xfcu,
    0xfcu, 0xfdu, 0xfau, 0xfau, 0xfeu, 0x41u, 0x41u, 0x41u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u,
    0x08u, 0x08u, 0x08u, 0x08u, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u,
    0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x09u, 0x52u, 0x52u, 0x52u, 0x52u,
    0x52u, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u, 0x52u, 0x00u, 0x00u, 0x01u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x01u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x01u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x0eu, 0x0eu, 0x00u, 0x00u,
    0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x0cu, 0x0cu, 0x0cu, 0x0cu, 0x0cu, 0x0cu, 0x53u, 0x53u, 0x0eu, 0x0eu,
    0x53u, 0x53u, 0x53u, 0x53u, 0x0eu, 0x0eu, 0x53u, 0x53u, 0x53u, 0x53u, 0x0eu, 0x0eu, 0x53u, 0x53u, 0x53u, 0x53u,
    0x0fu, 0x0fu, 0x53u, 0x53u, 0x08u, 0x09u, 0x0au, 0x0au, 0x0bu, 0x0cu, 0x53u, 0x0du, 0x0du, 0x0du, 0x0du, 0x53u
};

static const uint8_t im_simon_tiles[144] = {
    0x00u, 0x00u, 0xaau, 0x6au, 0x5au, 0x5fu, 0x5fu, 0x5fu, 0x00u, 0x00u, 0xaau, 0xaau, 0xaau, 0xffu, 0xffu, 0xffu,
    0x00u, 0x00u, 0xaau, 0xaau, 0xaau, 0xfau, 0xfau, 0xfau, 0x5fu, 0x5fu, 0x5fu, 0x5fu, 0x5fu, 0x5fu, 0x5fu, 0x5fu,
    0xfau, 0xfau, 0xfau, 0xfau, 0xfau, 0xfau, 0xfau, 0xfau, 0x5fu, 0x5fu, 0x5fu, 0x55u, 0x55u, 0x55u, 0x00u, 0x00u,
    0xffu, 0xffu, 0xffu, 0x55u, 0x55u, 0x55u, 0x00u, 0x00u, 0xfau, 0xfau, 0xfau, 0x5au, 0x56u, 0x55u, 0x00u, 0x00u,
    0x55u, 0x5du, 0x55u, 0x57u, 0x55u, 0x55u, 0x15u, 0x00u, 0x55u, 0xd5u, 0x55u, 0x75u, 0x55u, 0xd5u, 0x55u, 0xaau,
    0x55u, 0x55u, 0x55u, 0x55u, 0x55u, 0x55u, 0x55u, 0xaau, 0x55u, 0x57u, 0x55u, 0x5du, 0x55u, 0x57u, 0x55u, 0xaau,
    0x55u, 0x75u, 0x55u, 0xd5u, 0x55u, 0x55u, 0x54u, 0x00u, 0xffu, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x18u, 0x18u, 0x18u, 0x18u, 0x18u, 0x18u, 0x18u, 0x18u, 0x3cu, 0xffu, 0x3cu, 0xffu, 0x3cu, 0xffu, 0x3cu, 0xffu,
    0xaau, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xaau, 0xffu, 0xffu, 0xffu, 0x55u, 0x55u, 0x55u, 0xffu, 0x14u
};

/* $2763..$3062: 16 punchcard cutout masks in lossless row-RLE (197 unique 6-byte
 * rows + 214 (count, row_id) runs for rows 1..19; rows 0 & 20 are $FF border). */

static const uint8_t im_cutout_rows[1182] = {
    0xffu, 0xffu, 0xffu, 0xffu, 0x80u, 0x03u, 0xffu, 0xffu, 0xffu, 0xffu, 0x00u, 0x03u,
    0xffu, 0xffu, 0xffu, 0xfeu, 0x00u, 0x03u, 0xffu, 0xffu, 0xffu, 0xfcu, 0x00u, 0x03u,
    0xffu, 0xffu, 0xffu, 0xf8u, 0x00u, 0x03u, 0xffu, 0xffu, 0xffu, 0xf0u, 0x00u, 0x03u,
    0xffu, 0xffu, 0xffu, 0xe0u, 0x00u, 0x03u, 0xffu, 0xffu, 0xffu, 0xc0u, 0x00u, 0x03u,
    0xffu, 0xffu, 0xffu, 0x80u, 0x00u, 0x03u, 0xffu, 0xffu, 0xffu, 0x00u, 0x00u, 0x03u,
    0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xc0u, 0x00u, 0x00u, 0xffu, 0xf0u, 0x03u,
    0xc0u, 0x00u, 0x00u, 0x00u, 0x00u, 0x03u, 0xc1u, 0x80u, 0x01u, 0x80u, 0x00u, 0x03u,
    0xc3u, 0xc0u, 0x03u, 0xc0u, 0x00u, 0x03u, 0xc7u, 0xe0u, 0x07u, 0xe0u, 0x00u, 0x03u,
    0xcfu, 0xf0u, 0x0fu, 0xf0u, 0x00u, 0x03u, 0xdfu, 0xf8u, 0x1fu, 0xffu, 0xffu, 0xffu,
    0xffu, 0xfcu, 0x3fu, 0xffu, 0xffu, 0xffu, 0xffu, 0xfeu, 0x7fu, 0xffu, 0xffu, 0xffu,
    0xfeu, 0x7fu, 0xfeu, 0x7fu, 0xffu, 0xffu, 0xfcu, 0x3fu, 0xfcu, 0x3fu, 0xffu, 0xffu,
    0xf8u, 0x1fu, 0xf8u, 0x1fu, 0xffu, 0xffu, 0xf0u, 0x0fu, 0xf0u, 0x00u, 0x00u, 0x03u,
    0xe0u, 0x07u, 0xe0u, 0x00u, 0x00u, 0x03u, 0xc0u, 0x03u, 0xc0u, 0x00u, 0x00u, 0x03u,
    0xc0u, 0x01u, 0x80u, 0x00u, 0x00u, 0x03u, 0xc1u, 0xf0u, 0x00u, 0x00u, 0x00u, 0x03u,
    0xc1u, 0xf0u, 0x7fu, 0xffu, 0xffu, 0x83u, 0xc1u, 0xf0u, 0x00u, 0x00u, 0x0fu, 0x83u,
    0xc1u, 0xffu, 0xffu, 0xffu, 0xffu, 0x83u, 0xc0u, 0xffu, 0x00u, 0xffu, 0x00u, 0x03u,
    0xc1u, 0xfeu, 0x01u, 0xffu, 0x80u, 0x03u, 0xc3u, 0xfcu, 0x03u, 0xffu, 0xc0u, 0x03u,
    0xc7u, 0xf8u, 0x07u, 0xffu, 0xe0u, 0x03u, 0xcfu, 0xf0u, 0x0fu, 0xffu, 0xf0u, 0x03u,
    0xdfu, 0xe0u, 0x1fu, 0xe7u, 0xf8u, 0x03u, 0xffu, 0xc0u, 0x3fu, 0xc3u, 0xfcu, 0x03u,
    0xffu, 0x80u, 0x7fu, 0x81u, 0xfeu, 0x03u, 0xffu, 0x00u, 0xffu, 0x00u, 0xffu, 0x03u,
    0xfeu, 0x01u, 0xfeu, 0x00u, 0x7fu, 0x83u, 0xffu, 0xffu, 0xffu, 0x00u, 0x7fu, 0x83u,
    0xffu, 0xffu, 0xfeu, 0x00u, 0xffu, 0x83u, 0xdfu, 0xffu, 0xfeu, 0x00u, 0xffu, 0x83u,
    0xcfu, 0xffu, 0xfcu, 0x00u, 0xffu, 0x83u, 0xc7u, 0xffu, 0xf8u, 0x00u, 0xffu, 0x03u,
    0xc1u, 0xffu, 0xe0u, 0x01u, 0xffu, 0x03u, 0xc0u, 0x3fu, 0x00u, 0x01u, 0xffu, 0x03u,
    0xc0u, 0x00u, 0x00u, 0x03u, 0xffu, 0x03u, 0xc0u, 0x00u, 0x00u, 0x07u, 0xfeu, 0x03u,
    0xc0u, 0x00u, 0x00u, 0x0fu, 0xfeu, 0x03u, 0xc0u, 0x00u, 0x00u, 0x3fu, 0xfeu, 0x03u,
    0xc0u, 0x00u, 0x00u, 0xffu, 0xfcu, 0x03u, 0xc0u, 0x00u, 0x03u, 0xffu, 0xfcu, 0x07u,
    0xc0u, 0x00u, 0x1fu, 0xffu, 0xf8u, 0x07u, 0xc0u, 0x01u, 0xffu, 0xffu, 0xf0u, 0x0fu,
    0xc0u, 0x7fu, 0xffu, 0xffu, 0xc0u, 0x1fu, 0xffu, 0xffu, 0xfcu, 0x3fu, 0xffu, 0xffu,
    0xffu, 0xffu, 0xf0u, 0x0fu, 0xffu, 0xffu, 0xffu, 0xffu, 0xc0u, 0x03u, 0xffu, 0xffu,
    0xffu, 0xffu, 0x00u, 0x00u, 0xffu, 0xffu, 0xffu, 0xfcu, 0x00u, 0x00u, 0x3fu, 0xffu,
    0xffu, 0xf0u, 0x00u, 0x00u, 0x0fu, 0xffu, 0xffu, 0xc0u, 0x00u, 0x00u, 0x03u, 0xffu,
    0xffu, 0x00u, 0x00u, 0x00u, 0x00u, 0xffu, 0xfcu, 0x00u, 0x00u, 0x00u, 0x00u, 0x3fu,
    0xf0u, 0x00u, 0x00u, 0x00u, 0x00u, 0x0fu, 0xfcu, 0x00u, 0x00u, 0x7fu, 0xffu, 0x03u,
    0xffu, 0x00u, 0x00u, 0x7fu, 0xffu, 0x03u, 0xffu, 0xc0u, 0x00u, 0x7fu, 0xffu, 0x03u,
    0xffu, 0xf0u, 0x00u, 0x7fu, 0xffu, 0x03u, 0xffu, 0xfcu, 0x00u, 0x7fu, 0xffu, 0x03u,
    0xffu, 0xffu, 0x00u, 0x7fu, 0xffu, 0x03u, 0xffu, 0xffu, 0xc0u, 0x00u, 0x00u, 0x03u,
    0xffu, 0xffu, 0xf0u, 0x00u, 0x00u, 0x03u, 0xffu, 0xffu, 0xfcu, 0x00u, 0x00u, 0x03u,
    0xffu, 0xffu, 0xffu, 0xc1u, 0xf0u, 0x7fu, 0x00u, 0x00u, 0x00u, 0x01u, 0xf0u, 0x7fu,
    0xffu, 0xffu, 0xffu, 0xffu, 0xf0u, 0x7fu, 0xc0u, 0x00u, 0x00u, 0x00u, 0x00u, 0x7fu,
    0x00u, 0x03u, 0xfcu, 0x0fu, 0xf0u, 0x3fu, 0x00u, 0x07u, 0xf8u, 0x1fu, 0xe0u, 0x7fu,
    0x00u, 0x0fu, 0xf0u, 0x3fu, 0xc0u, 0xffu, 0x00u, 0x1fu, 0xe0u, 0x7fu, 0x81u, 0xffu,
    0x00u, 0x3fu, 0xc0u, 0xffu, 0x03u, 0xffu, 0x00u, 0x7fu, 0x81u, 0xfeu, 0x07u, 0xfbu,
    0x00u, 0xffu, 0x03u, 0xfcu, 0x0fu, 0xf3u, 0xc1u, 0xfeu, 0x07u, 0xf8u, 0x1fu, 0xe3u,
    0xc3u, 0xfcu, 0x0fu, 0xf0u, 0x3fu, 0xc3u, 0xc7u, 0xf8u, 0x1fu, 0xe0u, 0x7fu, 0x83u,
    0xcfu, 0xf0u, 0x3fu, 0xc0u, 0xffu, 0x03u, 0xc0u, 0x00u, 0x00u, 0x00u, 0xffu, 0x03u,
    0xc1u, 0x80u, 0x60u, 0x18u, 0x06u, 0x03u, 0xc3u, 0xc0u, 0xf0u, 0x3cu, 0x0fu, 0x03u,
    0xc7u, 0xe1u, 0xf8u, 0x7eu, 0x1fu, 0x87u, 0xcfu, 0xf3u, 0xfcu, 0xffu, 0x3fu, 0xcfu,
    0xffu, 0xf0u, 0x00u, 0x00u, 0x00u, 0x7fu, 0xffu, 0xf0u, 0x00u, 0x00u, 0x00u, 0x1fu,
    0xffu, 0xe0u, 0x78u, 0x00u, 0x00u, 0x0fu, 0xffu, 0xc0u, 0xfcu, 0x00u, 0x00u, 0x07u,
    0xffu, 0x01u, 0xfeu, 0x00u, 0x00u, 0x07u, 0xffu, 0x03u, 0xfeu, 0x00u, 0x00u, 0x03u,
    0xffu, 0x87u, 0xfcu, 0x0fu, 0x80u, 0x03u, 0xffu, 0xffu, 0xf8u, 0x1fu, 0xe0u, 0x03u,
    0xffu, 0xffu, 0xe0u, 0x3fu, 0xf0u, 0x03u, 0xffu, 0xffu, 0xc0u, 0x7fu, 0xf8u, 0x03u,
    0xffu, 0xffu, 0xe0u, 0xffu, 0xf8u, 0x03u, 0xffu, 0xffu, 0xffu, 0xffu, 0xf8u, 0x03u,
    0xffu, 0xffu, 0xffu, 0xfeu, 0x70u, 0x03u, 0xc0u, 0x3fu, 0xf8u, 0x1fu, 0xffu, 0xc3u,
    0xc0u, 0xffu, 0xf8u, 0x1fu, 0xffu, 0xc3u, 0xc1u, 0xffu, 0xf8u, 0x1fu, 0xffu, 0xc3u,
    0xc3u, 0xffu, 0xf8u, 0x1fu, 0xffu, 0xc3u, 0xc1u, 0xffu, 0xf8u, 0x0fu, 0xffu, 0x83u,
    0xc0u, 0xffu, 0xf8u, 0x07u, 0xffu, 0x03u, 0xc0u, 0x3fu, 0xf8u, 0x01u, 0xfcu, 0x03u,
    0xffu, 0x00u, 0x60u, 0x00u, 0x0fu, 0xffu, 0xfeu, 0x00u, 0xf8u, 0x00u, 0x03u, 0xffu,
    0xfcu, 0x01u, 0xfeu, 0x00u, 0x00u, 0x3fu, 0xf0u, 0x00u, 0xffu, 0x80u, 0x00u, 0x0fu,
    0xe0u, 0x00u, 0x3fu, 0xe0u, 0x00u, 0x03u, 0xf8u, 0x00u, 0x0fu, 0xf8u, 0x00u, 0x03u,
    0xfeu, 0x00u, 0x03u, 0xfeu, 0x00u, 0x03u, 0xfeu, 0x00u, 0x00u, 0xffu, 0x80u, 0x03u,
    0xffu, 0x80u, 0x00u, 0x3fu, 0xe0u, 0x03u, 0xffu, 0xe0u, 0x00u, 0x0fu, 0xf8u, 0x03u,
    0xffu, 0xf8u, 0x00u, 0x03u, 0xfcu, 0x03u, 0xffu, 0xfeu, 0x00u, 0x00u, 0xf8u, 0x03u,
    0xffu, 0xffu, 0x80u, 0x00u, 0x30u, 0x03u, 0xffu, 0xffu, 0xe0u, 0x00u, 0x00u, 0x07u,
    0xffu, 0xffu, 0xf8u, 0x00u, 0x00u, 0x0fu, 0xffu, 0xffu, 0xfeu, 0x00u, 0x00u, 0x1fu,
    0xffu, 0xffu, 0xffu, 0x80u, 0x00u, 0x3fu, 0xffu, 0xffu, 0xffu, 0xe0u, 0x00u, 0x7fu,
    0xffu, 0xffu, 0xffu, 0xf8u, 0x00u, 0xffu, 0xffu, 0x00u, 0x00u, 0x00u, 0x00u, 0x03u,
    0xffu, 0x80u, 0x00u, 0x00u, 0x00u, 0x03u, 0xffu, 0xc0u, 0x00u, 0x3fu, 0xffu, 0x83u,
    0xdfu, 0xc0u, 0x00u, 0x7fu, 0xffu, 0xc3u, 0xdfu, 0xe0u, 0x00u, 0xffu, 0xffu, 0xe3u,
    0xcfu, 0xe0u, 0x01u, 0xffu, 0xffu, 0xf3u, 0xcfu, 0xf0u, 0x03u, 0xffu, 0xffu, 0xfbu,
    0xc7u, 0xf0u, 0x07u, 0xf0u, 0x0fu, 0xf3u, 0xc7u, 0xffu, 0xffu, 0xe0u, 0x1fu, 0xe3u,
    0xc3u, 0xffu, 0xffu, 0xc0u, 0x3fu, 0xc3u, 0xc3u, 0xffu, 0xffu, 0x80u, 0x7fu, 0x83u,
    0xc1u, 0xffu, 0xffu, 0x00u, 0xffu, 0x03u, 0xc1u, 0xffu, 0xfeu, 0x01u, 0xfeu, 0x03u,
    0xc0u, 0x00u, 0x00u, 0x03u, 0xfcu, 0x03u, 0xc0u, 0x00u, 0x00u, 0x07u, 0xf8u, 0x03u,
    0xc0u, 0x00u, 0x00u, 0x0fu, 0xf0u, 0x03u, 0xc0u, 0x00u, 0x00u, 0x1fu, 0xc0u, 0x03u,
    0xffu, 0x80u, 0x7fu, 0xe0u, 0x07u, 0xffu, 0xffu, 0x00u, 0xffu, 0xc0u, 0x1fu, 0xffu,
    0xffu, 0x01u, 0xffu, 0x80u, 0x7fu, 0xffu, 0xfeu, 0x01u, 0xffu, 0x00u, 0xffu, 0xffu,
    0xfeu, 0x03u, 0xfeu, 0x01u, 0xffu, 0xfbu, 0xfcu, 0x03u, 0xfcu, 0x03u, 0xffu, 0xe3u,
    0xfcu, 0x07u, 0xf8u, 0x07u, 0xffu, 0x83u, 0xf8u, 0x07u, 0xf8u, 0x0fu, 0xfeu, 0x03u,
    0xf8u, 0x0fu, 0xf0u, 0x0fu, 0xfcu, 0x03u, 0xf0u, 0x0fu, 0xf0u, 0x1fu, 0xf8u, 0x03u,
    0xf0u, 0x1fu, 0xe0u, 0x3fu, 0xf0u, 0x03u, 0xf0u, 0x1fu, 0xe0u, 0x3fu, 0xe0u, 0x0fu,
    0xe0u, 0x3fu, 0xc0u, 0x7fu, 0xc0u, 0x1fu, 0xe0u, 0x3fu, 0xc0u, 0x7fu, 0x80u, 0x3fu,
    0xe0u, 0x3fu, 0x80u, 0xffu, 0x80u, 0x7fu, 0xc0u, 0x7fu, 0x80u, 0xffu, 0x00u, 0xffu,
    0xc0u, 0x7fu, 0x80u, 0xffu, 0x01u, 0xffu, 0xc0u, 0x7fu, 0x01u, 0xfeu, 0x01u, 0xffu,
    0xc0u, 0x7fu, 0x01u, 0xfeu, 0x03u, 0xffu, 0xc0u, 0x3eu, 0x07u, 0xc0u, 0x1fu, 0xffu,
    0xc0u, 0x7cu, 0x07u, 0xc0u, 0x03u, 0xffu, 0xf8u, 0x7cu, 0x0fu, 0xf8u, 0x00u, 0x7fu,
    0xffu, 0xf8u, 0x0fu, 0xffu, 0x00u, 0x0fu, 0xffu, 0xf8u, 0x01u, 0xffu, 0xe0u, 0x03u,
    0xffu, 0xfcu, 0x00u, 0x3fu, 0xfcu, 0x03u, 0xc7u, 0xffu, 0x80u, 0x07u, 0xffu, 0x83u,
    0xc3u, 0xffu, 0xf0u, 0x00u, 0xffu, 0xf3u, 0xc3u, 0xffu, 0xfeu, 0x00u, 0x1fu, 0xffu,
    0xc7u, 0xc3u, 0xffu, 0xc0u, 0x03u, 0xffu, 0xc7u, 0xc0u, 0x7fu, 0xf8u, 0x00u, 0x7fu,
    0xcfu, 0x80u, 0x0fu, 0xffu, 0x00u, 0x0fu, 0xcfu, 0x80u, 0x01u, 0xffu, 0xe0u, 0x03u,
    0xdfu, 0x00u, 0x00u, 0x3fu, 0xfcu, 0x03u, 0xdfu, 0x03u, 0x80u, 0x07u, 0xffu, 0x83u,
    0xfeu, 0x07u, 0xf0u, 0x00u, 0xffu, 0xf3u, 0xfeu, 0x07u, 0xfeu, 0x00u, 0x1fu, 0xffu,
    0xfcu, 0x0fu, 0xffu, 0xc0u, 0x03u, 0xffu, 0xfcu, 0x0fu, 0xffu, 0xf8u, 0x00u, 0x7fu,
    0xffu, 0xffu, 0xf8u, 0x00u, 0x00u, 0x03u, 0xffu, 0xffu, 0xe0u, 0x3cu, 0x00u, 0x03u,
    0xffu, 0xffu, 0xe0u, 0xfeu, 0x00u, 0x03u, 0xffu, 0xffu, 0xf1u, 0xffu, 0x00u, 0x03u,
    0xffu, 0xffu, 0xe3u, 0xfeu, 0x00u, 0x03u, 0xffu, 0xffu, 0xc0u, 0xfcu, 0x00u, 0x03u,
    0xffu, 0xffu, 0x80u, 0x00u, 0x00u, 0x03u,
};

static const uint8_t im_cutout_runs[428] = {
    0x01u, 0x00u, 0x01u, 0x01u, 0x01u, 0x02u, 0x01u, 0x03u, 0x01u, 0x04u, 0x01u, 0x05u,
    0x01u, 0x06u, 0x01u, 0x07u, 0x01u, 0x08u, 0x0au, 0x09u, 0x09u, 0x0au, 0x05u, 0x0bu,
    0x05u, 0x0cu, 0x02u, 0x0cu, 0x01u, 0x0du, 0x01u, 0x0eu, 0x01u, 0x0fu, 0x01u, 0x10u,
    0x01u, 0x11u, 0x01u, 0x12u, 0x01u, 0x13u, 0x01u, 0x0au, 0x01u, 0x14u, 0x01u, 0x15u,
    0x01u, 0x16u, 0x01u, 0x17u, 0x01u, 0x18u, 0x01u, 0x19u, 0x01u, 0x1au, 0x02u, 0x0cu,
    0x04u, 0x1bu, 0x04u, 0x1cu, 0x03u, 0x1du, 0x04u, 0x1eu, 0x04u, 0x0cu, 0x02u, 0x1fu,
    0x02u, 0x20u, 0x02u, 0x21u, 0x02u, 0x22u, 0x02u, 0x23u, 0x02u, 0x24u, 0x02u, 0x25u,
    0x02u, 0x26u, 0x02u, 0x27u, 0x01u, 0x28u, 0x04u, 0x29u, 0x01u, 0x2au, 0x01u, 0x2bu,
    0x01u, 0x2cu, 0x01u, 0x2du, 0x01u, 0x2eu, 0x01u, 0x2fu, 0x01u, 0x30u, 0x01u, 0x31u,
    0x01u, 0x32u, 0x01u, 0x33u, 0x01u, 0x34u, 0x01u, 0x35u, 0x01u, 0x36u, 0x01u, 0x37u,
    0x01u, 0x38u, 0x01u, 0x39u, 0x01u, 0x3au, 0x01u, 0x3bu, 0x01u, 0x3cu, 0x01u, 0x3du,
    0x01u, 0x3eu, 0x01u, 0x3fu, 0x01u, 0x40u, 0x01u, 0x41u, 0x01u, 0x42u, 0x01u, 0x43u,
    0x01u, 0x44u, 0x01u, 0x45u, 0x01u, 0x46u, 0x01u, 0x47u, 0x01u, 0x48u, 0x01u, 0x49u,
    0x01u, 0x4au, 0x01u, 0x4bu, 0x03u, 0x4cu, 0x04u, 0x4du, 0x04u, 0x4eu, 0x04u, 0x4fu,
    0x04u, 0x0au, 0x01u, 0x50u, 0x01u, 0x51u, 0x01u, 0x52u, 0x01u, 0x53u, 0x01u, 0x54u,
    0x01u, 0x55u, 0x01u, 0x56u, 0x01u, 0x57u, 0x01u, 0x58u, 0x01u, 0x59u, 0x01u, 0x5au,
    0x01u, 0x5bu, 0x03u, 0x0cu, 0x01u, 0x5cu, 0x01u, 0x5du, 0x01u, 0x5eu, 0x01u, 0x5fu,
    0x01u, 0x60u, 0x01u, 0x61u, 0x01u, 0x62u, 0x01u, 0x63u, 0x01u, 0x64u, 0x02u, 0x65u,
    0x01u, 0x66u, 0x01u, 0x67u, 0x01u, 0x68u, 0x02u, 0x69u, 0x01u, 0x6au, 0x01u, 0x6bu,
    0x01u, 0x6cu, 0x01u, 0x03u, 0x02u, 0x04u, 0x01u, 0x03u, 0x03u, 0x0cu, 0x01u, 0x6du,
    0x01u, 0x6eu, 0x02u, 0x6fu, 0x05u, 0x70u, 0x02u, 0x71u, 0x01u, 0x72u, 0x01u, 0x73u,
    0x03u, 0x0cu, 0x01u, 0x74u, 0x01u, 0x75u, 0x01u, 0x76u, 0x01u, 0x77u, 0x01u, 0x78u,
    0x01u, 0x79u, 0x01u, 0x7au, 0x01u, 0x7bu, 0x01u, 0x7cu, 0x01u, 0x7du, 0x01u, 0x7eu,
    0x01u, 0x7fu, 0x01u, 0x80u, 0x01u, 0x81u, 0x01u, 0x82u, 0x01u, 0x83u, 0x01u, 0x84u,
    0x01u, 0x85u, 0x01u, 0x86u, 0x02u, 0x87u, 0x02u, 0x88u, 0x01u, 0x89u, 0x01u, 0x8au,
    0x01u, 0x8bu, 0x01u, 0x8cu, 0x01u, 0x8du, 0x01u, 0x8eu, 0x01u, 0x8fu, 0x01u, 0x90u,
    0x01u, 0x91u, 0x01u, 0x92u, 0x01u, 0x93u, 0x01u, 0x94u, 0x01u, 0x95u, 0x01u, 0x96u,
    0x01u, 0x97u, 0x01u, 0x98u, 0x01u, 0x99u, 0x01u, 0x9au, 0x01u, 0x9bu, 0x01u, 0x9cu,
    0x01u, 0x9du, 0x01u, 0x9eu, 0x01u, 0x9fu, 0x01u, 0xa0u, 0x01u, 0xa1u, 0x01u, 0xa2u,
    0x01u, 0xa3u, 0x01u, 0xa4u, 0x01u, 0xa5u, 0x01u, 0xa6u, 0x01u, 0xa7u, 0x01u, 0xa8u,
    0x01u, 0xa9u, 0x01u, 0xaau, 0x01u, 0xabu, 0x01u, 0xacu, 0x01u, 0xadu, 0x01u, 0xaeu,
    0x01u, 0xafu, 0x01u, 0xb0u, 0x01u, 0xb1u, 0x01u, 0xb2u, 0x01u, 0xb3u, 0x01u, 0xb4u,
    0x01u, 0xb5u, 0x01u, 0xb6u, 0x01u, 0xb7u, 0x01u, 0xb8u, 0x01u, 0xb9u, 0x01u, 0xbau,
    0x01u, 0xbbu, 0x01u, 0xbcu, 0x01u, 0xbdu, 0x03u, 0x4bu, 0x01u, 0xbeu, 0x01u, 0x4au,
    0x01u, 0xbfu, 0x01u, 0xc0u, 0x01u, 0xc1u, 0x03u, 0x01u, 0x01u, 0x02u, 0x01u, 0xc2u,
    0x01u, 0xc3u, 0x02u, 0xc4u, 0x02u, 0x49u, 0x01u, 0xc4u,
};

static const uint16_t im_cutout_off[17] = {
    0x0000u, 0x0014u, 0x001au, 0x003cu, 0x0046u, 0x005au, 0x007au, 0x00a0u,
    0x00aau, 0x00ccu, 0x00ecu, 0x00feu, 0x0124u, 0x0146u, 0x016cu, 0x0192u,
    0x01acu,
};

/* $2112..$2211 robot AI VM bytecode and $2232..$232B orb AI VM bytecode. */
static const uint8_t im_robot_vm[256] = {
    0x90u, 0x81u, 0xfeu, 0x92u, 0x8fu, 0xfeu, 0x91u, 0x83u, 0x99u, 0xfdu, 0x9au, 0xfbu, 0x95u, 0xa8u, 0xf8u, 0x91u,
    0x83u, 0x99u, 0xfdu, 0x9au, 0xfbu, 0xa4u, 0x95u, 0xa8u, 0xf7u, 0x93u, 0xc3u, 0x92u, 0xc1u, 0x91u, 0x65u, 0x9bu,
    0xcau, 0x1fu, 0x99u, 0xfbu, 0x45u, 0x9bu, 0xc4u, 0x3fu, 0x99u, 0xfbu, 0xf3u, 0x93u, 0x8fu, 0x9bu, 0xfdu, 0xedu,
    0x91u, 0x1fu, 0x9bu, 0xd6u, 0x98u, 0xc6u, 0x43u, 0xabu, 0x9bu, 0xd0u, 0x63u, 0xf5u, 0x45u, 0x3fu, 0x9bu, 0xcau,
    0x98u, 0xc6u, 0x63u, 0xabu, 0x9bu, 0xc4u, 0x43u, 0xf5u, 0x65u, 0xe7u, 0x93u, 0x84u, 0x99u, 0xfdu, 0x65u, 0xe0u,
    0x91u, 0x1fu, 0x9bu, 0xd6u, 0x98u, 0xc6u, 0x43u, 0xabu, 0x9bu, 0xd0u, 0x63u, 0xf5u, 0x45u, 0x3fu, 0x9bu, 0xcau,
    0x98u, 0xc6u, 0x63u, 0xabu, 0x9bu, 0xc4u, 0x43u, 0xf5u, 0x65u, 0xe7u, 0x80u, 0x95u, 0x65u, 0x9au, 0xe2u, 0x45u,
    0xecu, 0x45u, 0x97u, 0x65u, 0x97u, 0xfbu, 0x96u, 0xafu, 0xfdu, 0x96u, 0xb5u, 0xfdu, 0x91u, 0x65u, 0x03u, 0x9bu,
    0xc9u, 0x99u, 0xfbu, 0x45u, 0x23u, 0x9bu, 0xc3u, 0x99u, 0xfbu, 0xf3u, 0x95u, 0xa8u, 0x9bu, 0xfcu, 0xeeu, 0x93u,
    0xc3u, 0x92u, 0xc1u, 0x91u, 0x1fu, 0x95u, 0x99u, 0xfcu, 0x45u, 0x2fu, 0x95u, 0x99u, 0xfcu, 0x65u, 0xf5u, 0xafu,
    0x95u, 0x9cu, 0xfcu, 0x45u, 0xfcu, 0x65u, 0xf8u, 0x45u, 0x9bu, 0xc3u, 0x65u, 0x9au, 0xfau, 0x9cu, 0xc6u, 0x9cu,
    0xc2u, 0x93u, 0xc3u, 0x92u, 0xc1u, 0x91u, 0x1fu, 0x99u, 0xfdu, 0x45u, 0x3fu, 0x99u, 0xfdu, 0x65u, 0xf7u, 0x91u,
    0x1fu, 0x1fu, 0x45u, 0x3fu, 0x3fu, 0x65u, 0xf9u, 0x91u, 0x1fu, 0x99u, 0xfdu, 0x45u, 0x92u, 0x3fu, 0x99u, 0xfdu,
    0x65u, 0xf5u, 0x91u, 0x1fu, 0x99u, 0xfdu, 0x45u, 0x93u, 0x3fu, 0x99u, 0xfdu, 0x65u, 0xf5u, 0x45u, 0xa1u, 0x9au,
    0xfdu, 0x93u, 0x3fu, 0x99u, 0xfdu, 0xa1u, 0x9bu, 0xfdu, 0x65u, 0x91u, 0x1fu, 0x99u, 0xfdu, 0xefu, 0x93u, 0xc3u,
    0x92u, 0xc1u, 0x91u, 0x1fu, 0x99u, 0xfdu, 0x95u, 0x45u, 0x95u, 0x3fu, 0x99u, 0xfdu, 0x95u, 0x65u, 0x95u, 0xf3u
};

static const uint8_t im_orb_vm[250] = {
    0x05u, 0x10u, 0x02u, 0x01u, 0x00u, 0x01u, 0x07u, 0x01u, 0x04u, 0x02u, 0x03u, 0x02u, 0x00u, 0x30u, 0x05u, 0x20u,
    0x02u, 0x01u, 0x00u, 0x01u, 0x07u, 0x01u, 0x04u, 0x02u, 0x03u, 0x10u, 0x00u, 0x30u, 0x03u, 0x00u, 0x02u, 0x01u,
    0x00u, 0x01u, 0x03u, 0x1eu, 0x01u, 0x2fu, 0x01u, 0x2eu, 0x01u, 0x2fu, 0x01u, 0x2eu, 0x01u, 0x2fu, 0x01u, 0x2eu,
    0x01u, 0x2fu, 0x01u, 0x2eu, 0x01u, 0x2fu, 0x01u, 0x2eu, 0x01u, 0x2fu, 0x01u, 0x2eu, 0x01u, 0x2fu, 0x01u, 0x2eu,
    0x01u, 0x2fu, 0x01u, 0x2eu, 0x01u, 0x2fu, 0x01u, 0x2fu, 0x01u, 0x2fu, 0x01u, 0x2fu, 0x01u, 0x20u, 0x01u, 0x2fu,
    0x01u, 0x20u, 0x01u, 0x20u, 0x01u, 0x20u, 0x01u, 0x20u, 0x01u, 0x21u, 0x01u, 0x20u, 0x01u, 0x21u, 0x01u, 0x21u,
    0x01u, 0x31u, 0x01u, 0x22u, 0x01u, 0x23u, 0x01u, 0x15u, 0x01u, 0x06u, 0x01u, 0xf5u, 0x01u, 0xe4u, 0x01u, 0xe2u,
    0x01u, 0xd1u, 0x01u, 0xe1u, 0x01u, 0xe1u, 0x01u, 0xe0u, 0x01u, 0xe1u, 0x01u, 0xe0u, 0x01u, 0xe0u, 0x01u, 0xe0u,
    0x01u, 0xe0u, 0x01u, 0xefu, 0x01u, 0xe0u, 0x01u, 0xefu, 0x01u, 0xefu, 0x01u, 0xefu, 0x01u, 0xefu, 0x01u, 0xeeu,
    0x01u, 0xefu, 0x01u, 0xeeu, 0x01u, 0xefu, 0x01u, 0xeeu, 0x01u, 0xefu, 0x01u, 0xeeu, 0x01u, 0xefu, 0x01u, 0xeeu,
    0x01u, 0xefu, 0x01u, 0xeeu, 0x01u, 0xefu, 0x01u, 0xeeu, 0x01u, 0xefu, 0x01u, 0xeeu, 0x01u, 0xefu, 0x01u, 0xefu,
    0x01u, 0xefu, 0x01u, 0xefu, 0x01u, 0xefu, 0x01u, 0xe0u, 0x01u, 0xefu, 0x01u, 0xe0u, 0x01u, 0xe0u, 0x01u, 0xe0u,
    0x01u, 0xe0u, 0x01u, 0xe1u, 0x01u, 0xe0u, 0x01u, 0xe1u, 0x01u, 0xe1u, 0x01u, 0xd1u, 0x01u, 0xe2u, 0x01u, 0xe3u,
    0x01u, 0xf5u, 0x01u, 0x06u, 0x01u, 0x15u, 0x01u, 0x23u, 0x01u, 0x22u, 0x01u, 0x21u, 0x01u, 0x31u, 0x01u, 0x21u,
    0x01u, 0x20u, 0x01u, 0x21u, 0x01u, 0x20u, 0x01u, 0x20u, 0x01u, 0x20u, 0x01u, 0x20u, 0x01u, 0x2fu, 0x01u, 0x20u,
    0x01u, 0x2fu, 0x01u, 0x2fu, 0x01u, 0x2fu, 0x01u, 0x2fu, 0x03u, 0x24u
};

/* $82D6..$82E6: mix a 16-bit LFSR with the adapter's timing sample. */
uint8_t im_prng(uint8_t raster)
{
    uint8_t lo = im_state.rng_lo;
    uint8_t hi = im_state.rng_hi;
    uint8_t feedback = (uint8_t)((((lo >> 2) ^ (lo >> 1) ^ lo) ^ 1u) & 1u);
    uint8_t hi_msb = (uint8_t)(hi >> 7);
    im_state.rng_hi = (uint8_t)((hi << 1) | feedback);
    im_state.rng_lo = (uint8_t)((lo >> 1) | (hi_msb << 7));
    return (uint8_t)(im_state.rng_lo ^ raster);
}

/* $84EA..$8515: advance both frame LFSRs ($E1 and $E3). */
void im_lfsr_tick(void)
{
    uint8_t e1 = im_state.lfsr_a;
    uint8_t carry = (uint8_t)(e1 & 1u);
    uint8_t half = (uint8_t)(e1 >> 1);
    uint8_t e3 = im_state.lfsr_b;
    uint8_t fb3 = (uint8_t)((((e3 >> 2) ^ e3) & 1u) << 5);

    im_state.lfsr_a = (uint8_t)(half | (((uint8_t)(half + carry) << 2) & 0x07u));
    im_state.lfsr_b = (uint8_t)((e3 | fb3) >> 1);
}

/* $3939..$3948: Populate the 256-byte horizontal bit-reversal LUT ($C500). */
void im_init_bitrev(void)
{
    uint8_t i = 0u;
    for (;;) {
        uint8_t src = i;
        uint8_t rev = 0u;
        uint8_t bit;
        for (bit = 0u; bit < 8u; ++bit) {
            rev = (uint8_t)((rev >> 1) | (src & 0x80u));
            src = (uint8_t)(src << 1);
        }
        im_bitrev[i] = rev;
        if (i == 255u) break;
        ++i;
    }
}

/* $82AB..$82D5: Compute $5C50 + (slot * 128) + ((slot << 4) & 0xFF).
 * For slot < 16 this is exact $5C50 + slot * 144; for slot >= 16 the original
 * drops the upper nibble of (slot << 4) because $E5 is shifted into (slot * 128). */
uint16_t im_piece_addr(uint8_t slot)
{
    uint16_t s128 = (uint16_t)slot << 7;
    uint8_t s16_lo = (uint8_t)(slot << 4);
    return (uint16_t)(0x5c50u + (uint16_t)(s128 + s16_lo));
}

/* $83C2..$83E9: Add packed-BCD minutes (e.g. $01, $02, $10) to the game clock.
 * Valid BCD minutes $00..$59 roll over into BCD hours $12->$01..$06; reaching
 * $06:00 sets the timeout flag ($43 = $FF). */
void im_clock_add_minutes(uint8_t bcd_minutes)
{
    uint8_t min = eb_bcd_add8(im_state.clock_min, bcd_minutes);
    if (min >= 0x60u) {
        uint8_t hour;
        min = (uint8_t)(min - 0x60u);
        hour = eb_bcd_add8(im_state.clock_hour, 0x01u);
        if (hour >= 0x13u) {
            hour = 0x01u;
        }
        im_state.clock_hour = hour;
        im_state.hours_elapsed = (uint8_t)(im_state.hours_elapsed + 1u);
    }
    im_state.clock_min = min;
    if (im_state.clock_hour == 0x06u) {
        im_state.timeout = 0xffu;
    }
}

/* $8398..$83E9: Advance the 6-hour BCD game clock by one 60 Hz frame. */
void im_clock_tick(void)
{
    uint8_t sec;
    if (im_state.clock_paused != 0u || im_state.clock_hour == 0x06u) {
        return;
    }
    im_state.clock_frame = (uint8_t)(im_state.clock_frame + 1u);
    if (im_state.clock_frame != 60u) {
        return;
    }
    im_state.clock_frame = 0u;
    sec = eb_bcd_add8(im_state.clock_sec, 0x01u);
    if (sec < 0x60u) {
        im_state.clock_sec = sec;
        return;
    }
    im_state.clock_sec = 0u;
    im_clock_add_minutes(0x01u);
}

/* Compact 1000-byte fill/copy helpers (4x250 uint8_t loops for 6502). */
static void im_fill_buf1000(uint8_t *dst, uint8_t ch)
{
    uint8_t page;
    for (page = 0u; page < 4u; ++page) {
        uint8_t k = 250u;
        do {
            --k;
            dst[k] = ch;
        } while (k != 0u);
        dst += 250u;
    }
}

static void im_copy_buf1000(uint8_t *dst, const uint8_t *src)
{
    uint8_t page;
    for (page = 0u; page < 4u; ++page) {
        uint8_t k = 250u;
        do {
            --k;
            dst[k] = src[k];
        } while (k != 0u);
        dst += 250u;
        src += 250u;
    }
}

/* $84C2/$84C4: Fill the tile grid with ch ($53 for clear). */
void im_fill_screen(uint8_t ch)
{
    im_fill_buf1000(im_screen, ch);
}

void im_clear_screen(void)
{
    im_fill_buf1000(im_screen, IM_BLANK_TILE);
}

/* $84D6: Fill the color grid with the default palette ID. */
void im_clear_color(void)
{
    im_fill_buf1000(im_color, 0x09u);
}

/* $7218..$7235: Clear the 8x22 pocket-computer window at row 16, column 6. */
void im_clear_pocket_window(void)
{
    uint16_t row_off = 0x0286u;
    uint8_t row;
    uint8_t col;
    for (row = 0u; row < 8u; ++row) {
        for (col = 0u; col < 22u; ++col) {
            im_screen[row_off + col] = IM_BLANK_TILE;
        }
        row_off = (uint16_t)(row_off + IM_SCREEN_STRIDE);
    }
    im_state.memory_slot = 0xffu;
}

/* $970E..$971F: Initialize default logical sprite images and colors (slots 1..3). */
void im_sprite_defaults(void)
{
    uint8_t i;
    for (i = 0u; i < 3u; ++i) {
        im_sprites.image[i + 1u] = im_agent_images[i];
        im_sprites.color[i + 1u] = im_agent_colors[i];
    }
}

/* $AFE5..$B02A: Place logical elevator cab (sprite 0) and cable hook (sprite 7). */
void im_setup_elevator_sprites(void)
{
    im_sprites.expand_x = 0x00u;
    im_sprites.expand_y = 0x01u;
    im_sprites.multicolor = 0x01u;
    im_sprites.x_msb &= 0x7eu;

    im_sprites.x_lo[7] = 0xacu;
    im_sprites.y[7] = 0x4du;
    im_sprites.image[7] = 0x11u;
    im_sprites.color[7] = 0x01u;

    im_sprites.x_lo[0] = 0xa0u;
    im_sprites.y[0] = 0x5eu;
    im_sprites.image[0] = 0x12u;
    im_sprites.color[0] = im_state.bg1_color;
    im_state.spr_shared_col = im_state.bg2_color;
}

/* $7294..$72A1: Reset Snooze/Lift Init digit tiles in pocket-computer buffer. */
void im_reset_pocket_digits(void)
{
    im_pocket_screen[0x0126u] = 0x80u; /* $3439 + $00 -> '0' */
    im_pocket_screen[0x0133u] = 0x80u; /* $3439 + $0D -> '0' */
}

/* $72E5..$731B: Copy the pocket computer UI into rows 15..24. */
void im_draw_pocket_chrome(void)
{
    uint16_t i;
    const uint8_t *rp = im_pocket_color_rle;
    uint8_t *cp = im_color + 0x0258u;
    for (i = 0u; i < 400u; ++i) {
        im_screen[0x0258u + i] = im_pocket_screen[i];
    }
    while (*rp != 0u) {
        uint8_t cnt = *rp++;
        uint8_t val = *rp++;
        while (cnt > 0u) {
            *cp++ = val;
            --cnt;
        }
    }
    im_state.selected_slot = 0xffu;
    im_state.memory_slot = 0xffu;
}

/* $7857..$786C: Draw the 8-tile shaft top cap at row 0 cols 16..23. */
void im_draw_top_cap(void)
{
    uint8_t i;
    for (i = 0u; i < 8u; ++i) {
        im_screen[0x0010u + i] = im_shaft_top_cap[i];
    }
    im_color[0x0013u] = 0x0fu;
    im_color[0x0014u] = 0x0fu;
    im_state.top_cap = (uint8_t)(im_state.top_cap + 1u);
}

/* $73CA..$73E3: Step elevator cable phase ($1B) and vertical scroll ($1C/$28). */
void im_shaft_step(void)
{
    im_state.shaft_step = (uint8_t)(im_state.shaft_step + 1u);
    if (im_state.shaft_step >= 6u) {
        im_state.shaft_step = 0u;
        im_state.elev_y = (uint8_t)(im_state.elev_y + 1u);
    }
    im_state.shaft_phase = (uint8_t)(im_state.shaft_phase + 1u);
    if (im_state.shaft_phase >= 3u) {
        im_state.shaft_phase = 0u;
    }
}

/* $787A..$78A3: Probe the corridor map ($FC08 + row*136) for delta_y. */
static uint8_t im_map_probe_delta(uint8_t y, uint8_t base_y)
{
    uint8_t dy;
    uint8_t row;
    uint8_t dx;
    uint16_t off;
    if (y < base_y) {
        return 0xffu;
    }
    dy = (uint8_t)(y - base_y);
    row = (uint8_t)(dy >> 3);
    if (row >= IM_MAP_ROWS) {
        return 0xffu;
    }
    dx = (uint8_t)((uint8_t)(im_state.elev_x - 0x6bu) + (dy & 7u));
    off = (uint16_t)(im_map_row_off[row] + 8u + dx);
    if (off >= IM_MAP_BYTES) {
        return 0xffu;
    }
    return im_map[off];
}

/* $786D: Probe map above elevator ($28 - $BB). */
uint8_t im_map_probe_top(void)
{
    return im_map_probe_delta(im_state.elev_y, 0xbbu);
}

/* $7875: Probe map at elevator ($28 - $B8). */
uint8_t im_map_probe_bot(void)
{
    return im_map_probe_delta(im_state.elev_y, 0xb8u);
}

/* $78B0..$78D1: Convert elevator ($27, $28) into 6x9 room-grid index (0..53). */
uint8_t im_room_grid_index(void)
{
    uint8_t dy = im_state.elev_y >= 0xb8u ? (uint8_t)(im_state.elev_y - 0xb8u) : 0u;
    uint8_t row_times8 = (uint8_t)(dy & 0xf8u);
    uint8_t row = (uint8_t)(row_times8 >> 3);
    uint8_t col = (uint8_t)((uint8_t)(im_state.elev_x - 0x6bu) >> 4);
    return (uint8_t)((uint8_t)(row_times8 + row) + col);
}

/* $7850..$786C: Draw top cap if map above elevator is solid ($FF). */
void im_check_top_cap(void)
{
    if (im_map_probe_top() == 0xffu) {
        im_draw_top_cap();
    }
}

/* $78D2 / $78DC: Look up corridor wall color for side (0=right, 1=left). */
static uint8_t im_corridor_room_color(uint8_t side, uint8_t base_y)
{
    uint8_t dy = im_state.elev_y >= base_y ? (uint8_t)(im_state.elev_y - base_y) : 0u;
    uint8_t row_times8 = (uint8_t)(dy & 0xf8u);
    uint8_t row = (uint8_t)(row_times8 >> 3);
    uint8_t col = (uint8_t)((uint8_t)(im_state.elev_x - 0x6bu) >> 4);
    uint8_t idx = (uint8_t)((uint8_t)(row_times8 + row) + col);
    uint8_t room;
    if (side == 0u) {
        idx = (uint8_t)(idx + 1u);
    }
    room = im_room_grid[idx];
    return im_room_wall_color[room & 31u];
}

/* $744B..$74BF: Scroll left (cols 0..16) and right (cols 23..39) shaft sides
 * up by one tile row (rows 0..13), clearing top cap if drawn. */
void im_scroll_shaft_up(void)
{
    uint8_t row;
    uint8_t col;
    uint8_t *ds = im_screen;
    uint8_t *dc = im_color;
    if (im_state.top_cap != 0u) {
        for (col = 0u; col < 6u; ++col) {
            im_screen[0x0011u + col] = im_shaft_tiles[col];
        }
        im_color[0x0013u] = 0x00u;
        im_color[0x0014u] = 0x00u;
        im_state.top_cap = 0u;
    }
    for (row = 0u; row < 14u; ++row) {
        for (col = 0u; col < 17u; ++col) {
            ds[col] = ds[IM_SCREEN_STRIDE + col];
            dc[col] = dc[IM_SCREEN_STRIDE + col];
            ds[23u + col] = ds[IM_SCREEN_STRIDE + 23u + col];
            dc[23u + col] = dc[IM_SCREEN_STRIDE + 23u + col];
        }
        ds += IM_SCREEN_STRIDE;
        dc += IM_SCREEN_STRIDE;
    }
}

/* $74C0..$75A4: Move the tiles on both sides of the shaft down by one row. */
void im_scroll_shaft_down_screen(void)
{
    uint8_t row;
    uint8_t col;
    uint8_t *src = im_screen + 13u * IM_SCREEN_STRIDE;
    if (im_state.bot_cap != 0u) {
        for (col = 0u; col < 6u; ++col) {
            im_screen[0x0241u + col] = 0x28u;
        }
        im_state.bot_cap = 0u;
    }
    for (row = 0u; row < 14u; ++row) {
        for (col = 0u; col < 17u; ++col) {
            src[IM_SCREEN_STRIDE + col] = src[col];
            src[IM_SCREEN_STRIDE + 23u + col] = src[23u + col];
        }
        if (row != 13u) src -= IM_SCREEN_STRIDE;
    }
}

/* $7612: Paint 17 cells on row (1..14) for side (0=right, 1=left). */
static void im_paint_shaft_row17(uint8_t side, uint8_t row_idx, uint8_t color)
{
    uint16_t base = EB_HW_TILE_OFFSET(0u, (uint8_t)(row_idx + 1u), IM_SCREEN_STRIDE);
    uint8_t col = im_side_full[side];
    uint8_t i;
    for (i = 0u; i < 17u; ++i) {
        im_color[base + col] = color;
        col = (uint8_t)(col - 1u);
    }
}

/* $75A5..$7611: Update the colors incrementally when scrolling the shaft down. */
void im_scroll_shaft_down_color(void)
{
    uint8_t side_iter;
    for (side_iter = 2u; side_iter > 0u; --side_iter) {
        uint8_t side = (uint8_t)(side_iter - 1u);
        uint8_t r = im_state.corr_row[side];
        uint8_t rock_row = 0xffu;
        if ((r & 0x80u) != 0u) {
            rock_row = 13u;
        } else {
            if (r < 14u) {
                im_paint_shaft_row17(side, r, 0x08u);
            }
            if (r >= 1u && r < 15u) {
                im_paint_shaft_row17(side, (uint8_t)(r - 1u), 0x01u);
            }
            if (r >= 2u && r < 16u) {
                im_paint_shaft_row17(side, (uint8_t)(r - 2u), im_state.corr_color[side]);
            }
            if (r >= 7u && r < 21u) {
                im_paint_shaft_row17(side, (uint8_t)(r - 7u), 0x09u);
            }
            if (r >= 8u) {
                rock_row = (uint8_t)(r - 8u);
            }
        }
        if (rock_row != 0xffu) {
            uint16_t base = EB_HW_TILE_OFFSET(0u, (uint8_t)(rock_row + 1u), IM_SCREEN_STRIDE);
            uint8_t col = im_side_inner[side];
            uint8_t i;
            for (i = 0u; i < 16u; ++i) {
                im_color[base + col] = 0x01u;
                col = (uint8_t)(col - 1u);
            }
        }
    }
}

/* Helper: write cnt cells stepping col downward (tbl != NULL reads tbl[col],
 * otherwise writes constant fill_tile). */
static void im_write_shaft_run(uint8_t *scr, uint8_t *col_ram, const uint8_t *tbl,
                               uint8_t fill_tile, uint8_t col, uint8_t cnt, uint8_t color)
{
    uint8_t i;
    for (i = 0u; i < cnt; ++i) {
        scr[col] = (tbl != 0) ? tbl[col] : fill_tile;
        col_ram[col] = color;
        --col;
    }
}

/* Shared corridor/rock row renderer for top row 0 ($7749) and bottom row 14 ($7631).
 * kind: 0=door, 1=floor, 2=sill, 3=ceiling, 4=rock. */
static void im_draw_shaft_side(uint8_t *scr, uint8_t *col_ram, uint8_t side,
                               uint8_t kind, uint8_t is_top, uint8_t raster)
{
    uint8_t col;
    uint8_t bcol;
    uint8_t i;
    if (side >= 2u) return;
    col = im_side_inner[side];
    bcol = im_side_border[side];

    if (kind == 0u) {
        uint8_t c = im_state.corr_color[side];
        im_write_shaft_run(scr, col_ram, im_corridor_door_tiles, 0u, col, 16u, c);
        col_ram[bcol] = c;
        scr[bcol] = 0x28u;
    } else if (kind == 1u) {
        im_write_shaft_run(scr, col_ram, im_corridor_floor_tiles, 0u, im_side_full[side], 17u, 0x01u);
    } else if (kind == 2u) {
        im_write_shaft_run(scr, col_ram, 0, 0x21u, col, 16u, 0x08u);
        scr[bcol] = 0x23u;
        col_ram[bcol] = 0x08u;
    } else if (kind == 3u) {
        im_write_shaft_run(scr, col_ram, im_corridor_ceil_tiles, 0u, col, 16u, 0x09u);
        scr[bcol] = 0x22u;
        col_ram[bcol] = 0x08u;
    } else {
        uint8_t ph = im_state.shaft_phase;
        if ((im_state.shaft_step & 1u) == 0u) {
            for (i = 0u; i < 8u; ++i) {
                uint8_t t;
                (void)im_prng(raster);
                t = (uint8_t)((im_prng(raster) & 0x1cu) | is_top);
                scr[col] = t;
                col_ram[col] = 0x01u;
                --col;
                scr[col] = (uint8_t)(t + 2u);
                col_ram[col] = 0x01u;
                --col;
            }
        } else {
            const uint8_t *ref = is_top ? (scr + IM_SCREEN_STRIDE) : (scr - IM_SCREEN_STRIDE);
            uint8_t delta = is_top ? 0xffu : 0x01u;
            for (i = 0u; i < 16u; ++i) {
                scr[col] = (uint8_t)(ref[col] + delta);
                --col;
            }
        }
        if (ph < 3u) {
            scr[bcol] = im_shaft_border_tile[ph];
        }
        col_ram[bcol] = 0x08u;
    }
}

/* $7631..$7748: Draw newly exposed bottom row 14 on both sides. */
void im_draw_shaft_bottom_row(uint8_t raster)
{
    uint8_t side_iter;
    for (side_iter = 2u; side_iter > 0u; --side_iter) {
        uint8_t side = (uint8_t)(side_iter - 1u);
        uint8_t r = im_state.corr_row[side];
        uint8_t kind = 0xffu;

        if ((r & 0x80u) == 0u) {
            im_state.corr_row[side] = (uint8_t)(r - 1u);
            if (r == 0x15u) kind = 0u;
            else if (r == 0x10u) kind = 1u;
            else if (r == 0x0fu) kind = 2u;
            else if (r < 0x0fu) kind = 4u;
        } else if (im_state.shaft_step == 0u &&
                   (im_map_probe_bot() & im_side_mask[side]) == 0u) {
            im_state.corr_color[side] = im_corridor_room_color(side, 0xb6u);
            im_state.corr_row[side] = 0x15u;
            kind = 3u;
        } else {
            kind = 4u;
        }
        if (kind != 0xffu) {
            im_draw_shaft_side(im_screen + 0x0230u, im_color + 0x0230u, side, kind, 0u, raster);
        }
    }

    if (im_state.shaft_step == 4u) {
        if (im_state.elev_y >= 0xe6u ||
            im_map_probe_delta(im_state.elev_y, 0xb6u) == 0xffu) {
            uint8_t j;
            for (j = 0u; j < 8u; ++j) {
                im_screen[0x0240u + j] = im_shaft_bot_cap[j];
            }
            im_state.bot_cap = (uint8_t)(im_state.bot_cap + 1u);
        }
    }
}

/* $7749..$784F: Draw newly exposed top row 0 on both sides. */
void im_draw_shaft_top_row(uint8_t raster)
{
    uint8_t side_iter;
    for (side_iter = 2u; side_iter > 0u; --side_iter) {
        uint8_t side = (uint8_t)(side_iter - 1u);
        uint8_t r = im_state.corr_row[side];
        uint8_t kind = 0xffu;

        if ((r & 0x80u) == 0u) {
            uint8_t next = (uint8_t)(r + 1u);
            im_state.corr_row[side] = (next < 0x16u) ? next : 0xffu;
            if (r == 0x00u) kind = 1u;
            else if (r == 0x01u) kind = 0u;
            else if (r == 0x06u) kind = 3u;
            else if (r >= 0x07u) kind = 4u;
        } else if (im_state.shaft_step == 4u &&
                   (im_map_probe_top() & im_side_mask[side]) == 0u) {
            im_state.corr_color[side] = im_corridor_room_color(side, 0xbau);
            im_state.corr_row[side] = 0x00u;
            kind = 2u;
        } else {
            kind = 4u;
        }
        if (kind != 0xffu) {
            im_draw_shaft_side(im_screen, im_color, side, kind, 1u, raster);
        }
    }

    if (im_state.shaft_step == 5u) {
        im_check_top_cap();
    }
}

/* $72A2..$72E4: Draw the initial 15-row elevator shaft, scroll 17 rows into
 * position, apply top cap if set, and draw the pocket-computer chrome. */
void im_draw_elevator_screen(uint8_t raster)
{
    uint8_t row;
    uint8_t col;
    uint8_t step;
    uint16_t off = 0x0241u;
    uint8_t src = 89u;
    for (row = 0u; row < 15u; ++row) {
        for (col = 6u; col > 0u; --col) {
            im_screen[off + (uint8_t)(col - 1u)] = im_shaft_tiles[src];
            im_color[off + (uint8_t)(col - 1u)] = im_shaft_colors[src];
            src = (uint8_t)(src - 1u);
        }
        off = (uint16_t)(off - IM_SCREEN_STRIDE);
    }
    im_state.bot_cap = 0u;
    for (step = 0u; step < 17u; ++step) {
        im_scroll_shaft_up();
        im_draw_shaft_bottom_row(raster);
        im_shaft_step();
    }
    if (im_state.top_cap != 0u) {
        im_draw_top_cap();
    }
    im_draw_pocket_chrome();
}

/* $731C..$73BF: Draw rock wall + shaft backdrop across rows 15..24 during
 * opening sequence (before $72E5 draws the pocket computer). */
void im_draw_intro_backdrop(uint8_t raster)
{
    uint8_t *sp = im_screen + 0x0258u;
    uint8_t *cp = im_color + 0x0258u;
    uint8_t band;
    uint8_t col;

    for (band = 0u; band < 5u; ++band) {
        for (col = 0u; col < 80u; ++col) {
            cp[col] = 0x01u;
        }
        col = 38u;
        for (;;) {
            uint8_t t = (uint8_t)(im_prng(raster) & 0x1cu);
            sp[col] = t;
            sp[col + 1u] = (uint8_t)(t + 2u);
            if (col < 2u) break;
            col = (uint8_t)(col - 2u);
        }
        sp += 80u;
        cp += 80u;
    }

    sp = im_screen + 0x0258u;
    for (band = 0u; band < 5u; ++band) {
        for (col = 0u; col < IM_SCREEN_COLS; ++col) {
            sp[IM_SCREEN_STRIDE + col] = (uint8_t)(sp[col] + 1u);
        }
        sp += 80u;
    }

    if (im_state.bot_cap == 0u) {
        uint8_t row;
        sp = im_screen + 0x0268u;
        cp = im_color + 0x0268u;
        for (row = 0u; row < 10u; ++row) {
            uint8_t btile = im_intro_shaft_border[9u - row];
            for (col = 0u; col < 8u; ++col) {
                sp[col] = 0x28u;
                cp[col] = 0x08u;
            }
            sp[0] = btile;
            sp[7] = btile;
            sp += IM_SCREEN_STRIDE;
            cp += IM_SCREEN_STRIDE;
        }
    }
}

/* $7A34/$7A37..$7A54: Set preview color and paint the slot's 3x6 cells. */
void im_paint_piece_slot(uint8_t slot, uint8_t color)
{
    uint16_t off;
    uint8_t row;
    uint8_t col;
    if (slot >= IM_PIECE_SLOTS) {
        return;
    }
    im_state.slot_color[slot] = color;
    off = im_slot_color_off[slot];
    for (row = 0u; row < 3u; ++row) {
        for (col = 0u; col < 6u; ++col) {
            im_color[off + col] = color;
        }
        off = (uint16_t)(off + IM_SCREEN_STRIDE);
    }
}

/* $7934: Full 10-pass vertical flip of a 144-byte piece buffer. */
static void im_flip_buf_v(uint8_t *buf)
{
    uint8_t x = 0x28u;
    uint8_t y = 0x8cu;
    uint8_t pass;
    for (pass = 0u; pass < 10u; ++pass) {
        uint8_t col;
        for (col = 0u; col < 6u; ++col) {
            uint8_t tmp = buf[x];
            buf[x] = buf[y];
            buf[y] = tmp;
            x = (uint8_t)(x - 8u);
            y = (uint8_t)(y - 8u);
        }
        y = (uint8_t)(y + 0x2fu);
        x = (uint8_t)(x + 0x31u);
        if (x == 0x30u) {
            x = 0x58u;
        }
        if (y == 0x87u) {
            y = 0x5fu;
        }
    }
}

/* $7901/$7934: Full 10-pass vertical flip of a 144-byte piece in im_piece_work. */
void im_flip_piece_v(uint8_t slot)
{
    if (slot >= IM_PIECE_SLOTS) {
        return;
    }
    im_flip_buf_v(&im_piece_work[(uint16_t)slot * IM_CARD_BYTES]);
}

/* $7999: Full 21-pass horizontal flip of a 144-byte piece buffer using $C500. */
static void im_flip_buf_h(uint8_t *buf)
{
    uint8_t x = 0x00u;
    uint8_t y = 0x28u;
    uint8_t pass;
    for (pass = 0u; pass < 21u; ++pass) {
        uint8_t col;
        for (col = 0u; col < 3u; ++col) {
            uint8_t a = buf[x];
            uint8_t b = buf[y];
            buf[x] = im_bitrev[b];
            buf[y] = im_bitrev[a];
            x = (uint8_t)(x + 8u);
            y = (uint8_t)(y - 8u);
        }
        x = (uint8_t)(x - 0x17u);
        y = (uint8_t)(y + 0x19u);
        if (x == 0x08u) {
            x = 0x30u;
            y = 0x58u;
        }
        if (x == 0x38u) {
            x = 0x60u;
            y = 0x88u;
        }
    }
}

/* $7968/$7999: Full 21-pass horizontal flip of a 144-byte piece using $C500. */
void im_flip_piece_h(uint8_t slot)
{
    if (slot >= IM_PIECE_SLOTS) {
        return;
    }
    im_flip_buf_h(&im_piece_work[(uint16_t)slot * IM_CARD_BYTES]);
}

/* $B3E8: Uniform random floor 0..5. */
static uint8_t im_rand_floor(uint8_t raster)
{
    uint8_t v;
    for (;;) {
        v = (uint8_t)(im_prng(raster) & 7u);
        if (v < 6u) {
            return v;
        }
    }
}

/* $B50C: Offset into im_map ($FC00) for shaft x (0..8) and floor y (0..5). */
static uint16_t im_map_cell_off(uint8_t x, uint8_t y)
{
    uint16_t off = im_map_row_off[y];
    if (x != 0u) {
        off = (uint16_t)(off + (uint8_t)((uint8_t)(x << 4) - 8u));
    }
    return off;
}

/* $B4F6: Return 1 if room_id does NOT open toward the shaft described by flags. */
static uint8_t im_room_blocked(uint8_t flags, uint8_t room_id)
{
    if ((flags & 0x40u) != 0u) {
        if ((flags & 0x80u) != 0u) {
            return 0u;
        }
        return (room_id >= 16u && room_id < 24u) ? 1u : 0u;
    }
    return (room_id >= 24u) ? 1u : 0u;
}

/* $B52E: Stamp vertical elevator shaft lines into im_map at (x, y). */
static void im_stamp_shaft(uint8_t x, uint8_t y, uint8_t flags)
{
    uint8_t *cell = &im_map[im_map_cell_off(x, y)];
    uint8_t j;
    if ((flags & 0x40u) != 0u) {
        for (j = 0u; j < 8u; ++j) {
            cell[j] &= im_map_masks[160u + j];
        }
    }
    if ((flags & 0x80u) != 0u) {
        uint8_t *right = (x == 0u) ? (cell + 8u) : (cell + 16u);
        for (j = 0u; j < 8u; ++j) {
            right[j] &= im_map_masks[160u + j];
        }
    }
}

/* Active placement coordinates for im_place_room / im_connect_shaft, avoiding
 * pointer-indirection overhead on 8-bit targets (mirrors X/Y registers). */
static uint8_t im_gen_x;
static uint8_t im_gen_y;

/* $B446 + $B3F2: Place room_id at the first free slot from (im_gen_x, im_gen_y)
 * and stamp its corridors onto im_map. Updates im_gen_x/im_gen_y in place. */
static void im_place_room(uint8_t room_id)
{
    uint8_t x = im_gen_x;
    uint8_t y = im_gen_y;
    uint8_t tries;
    uint8_t grid_idx;
    uint8_t found = 0u;
    uint8_t *cell;
    uint8_t mask_base;
    uint8_t count;
    uint8_t j;

    while (found == 0u) {
        for (tries = 0u; tries < 6u; ++tries) {
            grid_idx = (uint8_t)(im_grid_row_off[y] + x);
            if ((im_room_grid[grid_idx] & 0x80u) != 0u) {
                im_room_grid[grid_idx] = room_id;
                found = 1u;
                break;
            }
            y = (uint8_t)(y + 1u);
            if (y >= 6u) {
                y = 0u;
            }
        }
        if (found == 0u) {
            x = (uint8_t)(x + 1u);
            if (x >= 8u) {
                x = 1u;
            }
        }
    }
    im_gen_x = x;
    im_gen_y = y;
    cell = &im_map[im_map_cell_off(x, y)];
    if (room_id < 16u) {
        mask_base = (room_id & 8u) != 0u ? 0x30u : 0x00u;
        if ((room_id & 1u) != 0u) {
            mask_base = (uint8_t)(mask_base + 0x18u);
        }
        count = 24u;
    } else {
        mask_base = 0x60u;
        if (room_id >= 24u) {
            if (x != 0u) {
                cell += 8u;
            }
            mask_base = 0x80u;
        }
        if ((room_id & 1u) != 0u) {
            mask_base = (uint8_t)(mask_base + 0x10u);
        }
        count = 16u;
    }
    for (j = 0u; j < count; ++j) {
        cell[j] &= im_map_masks[mask_base + j];
    }
}

/* $B47E: Connect room at (im_gen_x, im_gen_y) to nearest vertical shaft neighbor. */
static void im_connect_shaft(uint8_t flags)
{
    uint8_t x = im_gen_x;
    uint8_t y = im_gen_y;
    uint8_t idx = (uint8_t)(im_grid_row_off[y] + x);
    uint8_t scan_idx;
    uint8_t scan_y;

    if (flags != 0xc0u) {
        uint8_t adj_idx = (flags == 0x40u) ? (uint8_t)(idx - 1u) : (uint8_t)(idx + 1u);
        uint8_t adj = im_room_grid[adj_idx];
        if ((adj & 0x80u) == 0u && im_room_blocked(flags, adj) == 0u) {
            return;
        }
        idx = adj_idx;
    }

    scan_idx = idx;
    scan_y = y;
    while (scan_idx >= 9u) {
        uint8_t neighbor;
        scan_idx = (uint8_t)(scan_idx - 9u);
        scan_y = (uint8_t)(scan_y - 1u);
        neighbor = im_room_grid[scan_idx];
        if ((neighbor & 0x80u) == 0u && im_room_blocked(flags, neighbor) == 0u) {
            for (;;) {
                scan_y = (uint8_t)(scan_y + 1u);
                if (scan_y == y) {
                    return;
                }
                im_stamp_shaft(x, scan_y, flags);
            }
        }
    }

    scan_idx = idx;
    scan_y = y;
    while ((uint8_t)(scan_idx + 9u) < 54u) {
        uint8_t neighbor;
        scan_idx = (uint8_t)(scan_idx + 9u);
        scan_y = (uint8_t)(scan_y + 1u);
        neighbor = im_room_grid[scan_idx];
        if ((neighbor & 0x80u) == 0u && im_room_blocked(flags, neighbor) == 0u) {
            for (;;) {
                scan_y = (uint8_t)(scan_y - 1u);
                if (scan_y == y) {
                    return;
                }
                im_stamp_shaft(x, scan_y, flags);
            }
        }
    }
}

/* $B2B3..$B3E7: Procedurally shuffle all 32 rooms, lay out the 6x9 underground
 * complex, draw corridor/shaft bitmaps into im_map, and place the elevator. */
void im_generate_complex(uint8_t raster)
{
    uint16_t i;
    uint8_t pass;
    uint8_t x;
    uint8_t k;

    for (i = 0u; i < IM_ROOM_COUNT; ++i) {
        im_room_order[i] = (uint8_t)i;
    }
    for (pass = 0u; pass < 16u; ++pass) {
        uint8_t bank;
        for (bank = 0u; bank < 32u; bank = (uint8_t)(bank + 8u)) {
            uint8_t idx = (uint8_t)(im_prng(raster) & 7u);
            uint8_t tmp = im_room_order[bank + idx];
            im_room_order[bank + idx] = im_room_order[bank];
            im_room_order[bank] = tmp;
        }
    }
    for (i = 0u; i < IM_MAP_BYTES; ++i) {
        im_map[i] = 0xffu;
    }
    for (i = 0u; i < IM_GRID_BYTES; ++i) {
        im_room_grid[i] = 0xffu;
    }
    for (i = 0u; i < 102u; ++i) {
        im_map_meta[i] = 0xfcu;
    }

    /* Place rooms 0..6 across shafts 1..7. */
    for (x = 1u; x < 8u; ++x) {
        im_gen_x = x;
        im_gen_y = im_rand_floor(raster);
        im_place_room(im_room_order[x - 1u]);
        if (im_gen_x >= 2u) {
            im_connect_shaft(0x40u);
        }
    }

    /* Place rooms 15 down to 7 (double-sided) across shafts 1..7. */
    for (k = 9u; k > 0u; --k) {
        uint8_t e9 = (uint8_t)(k - 1u);
        im_gen_y = im_rand_floor(raster);
        for (;;) {
            x = (uint8_t)(im_prng(raster) & 7u);
            if (x != 0u) break;
        }
        im_gen_x = x;
        im_place_room(im_room_order[7u + e9]);
        im_connect_shaft(0xc0u);
    }

    /* Anchor left-edge room at (0, 0) and right-edge room at (8, rand). */
    im_gen_x = 0u;
    im_gen_y = 0u;
    im_place_room(im_room_order[24]);
    im_connect_shaft(0x80u);

    im_gen_x = 8u;
    im_gen_y = im_rand_floor(raster);
    im_place_room(im_room_order[16]);
    im_connect_shaft(0x40u);

    /* Place remaining single-door rooms (17..23 and 25..31). */
    for (k = 7u; k > 0u; --k) {
        for (;;) {
            x = (uint8_t)(im_prng(raster) & 0x0fu);
            if (x != 0u && x < 9u) break;
        }
        im_gen_x = x;
        im_gen_y = im_rand_floor(raster);
        im_place_room(im_room_order[16u + k]);
        im_connect_shaft(0x40u);

        im_gen_x = (uint8_t)(im_prng(raster) & 7u);
        im_gen_y = im_rand_floor(raster);
        im_place_room(im_room_order[24u + k]);
        im_connect_shaft(0x80u);
    }

    im_state.elev_x = 0x6bu;
    im_state.elev_y = 0xb8u;
}

/* $B0C3..$B0E8: Pick one of 8 secret 9-letter passwords and blank the display. */
void im_pick_password(uint8_t raster)
{
    uint8_t choice = (uint8_t)(im_prng(raster) & 7u);
    uint8_t base = (uint8_t)(choice * 9u);
    uint8_t i;
    EIGHTBIT_PROVE(base <= 63u);
    for (i = 0u; i < 9u; ++i) {
        im_password[i] = im_passwords[base + i];
        im_pocket_screen[0x014au + i] = IM_BLANK_TILE; /* $345D..$3465 */
    }
}

/* $B0E9..$B175: Generate all 9 punchcard master bitmaps ($C9F0..$CEFF). */
/* $B12D..$B175: Stamp solid 2px punchcard border onto a 144-byte buffer. */
static void im_apply_card_border(uint8_t *dst)
{
    uint8_t row;
    uint8_t col_off;
    uint8_t *row_ptr;
    for (col_off = 0u; col_off < 48u; col_off = (uint8_t)(col_off + 8u)) {
        dst[col_off] = 0xffu;
    }
    row_ptr = dst;
    for (row = 0u; row < 3u; ++row) {
        uint8_t j;
        for (j = 0u; j < 8u; ++j) {
            row_ptr[j] |= 0xc0u;
            row_ptr[40u + j] |= 0x03u; /* Sixth 8-byte glyph in the card bitmap. */
        }
        if (row < 2u) {
            row_ptr += 48u;
        }
    }
    for (col_off = 0u; col_off < 48u; col_off = (uint8_t)(col_off + 8u)) {
        row_ptr[col_off + 4u] = 0xffu;
        row_ptr[col_off + 5u] = 0x00u;
        row_ptr[col_off + 6u] = 0x00u;
        row_ptr[col_off + 7u] = 0x00u;
    }
}

void im_generate_cards(uint8_t raster)
{
    uint8_t *dst = im_cards;
    uint8_t cell;
    uint8_t card;
    for (cell = 0u; cell < 162u; ++cell) {
        uint8_t stamp = (uint8_t)((im_prng(raster) & 0x0fu) << 3);
        uint8_t j;
        for (j = 0u; j < 8u; ++j) {
            dst[j] = im_card_stamps[stamp + j];
        }
        dst += 8u;
    }
    dst = im_cards;
    for (card = 0u; card < IM_CARD_COUNT; ++card) {
        im_apply_card_border(dst);
        dst += IM_CARD_BYTES;
    }
}

/* $B22F..$B262: Claim symmetric color pair (base, partner) in im_pair_used. */
static uint8_t im_claim_pair(uint8_t base, uint8_t partner)
{
    uint8_t ab;
    uint8_t ba;
    if (partner == base) {
        return 0u;
    }
    ab = (uint8_t)((partner << 4) | base);
    if (im_pair_used[ab] != 0u) {
        return 0u;
    }
    ba = (uint8_t)((base << 4) | partner);
    if (im_pair_used[ba] != 0u) {
        return 0u;
    }
    im_pair_used[ba] = 0xffu;
    im_pair_used[ab] = 0xffu;
    return 1u;
}

/* $B176..$B21E: Assign colors, orientations, and non-colliding pairs for all
 * 36 puzzle pieces (9 letters x 4 pieces) in im_pieces ($BFC0..$C04F). */
void im_generate_puzzles(uint8_t raster)
{
    uint8_t colors[16];
    uint16_t i;
    uint8_t step;
    uint8_t letter;
    uint8_t off;

    for (i = 0u; i < 256u; ++i) {
        im_pair_used[i] = 0u;
    }
    for (step = 0u; step < 16u; ++step) {
        colors[step] = step;
    }
    for (step = 0u; step < 64u; ++step) {
        uint8_t idx = (uint8_t)(im_prng(raster) & 0x0fu);
        uint8_t tmp;
        if (idx < 3u) {
            idx = (uint8_t)(idx + 3u);
        }
        tmp = colors[idx];
        colors[idx] = colors[2];
        colors[2] = tmp;
    }

    off = 0x8cu;
    for (letter = 9u; letter > 0u; --letter) {
        uint8_t e4 = (uint8_t)(letter - 1u);
        uint8_t base_col = colors[e4];
        uint8_t sub;
        uint8_t partner;

        for (sub = 4u; sub > 0u; --sub) {
            uint8_t sub_idx = (uint8_t)(sub - 1u);
            im_pieces[off + 0u] = e4;
            im_pieces[off + 1u] = base_col;
            im_pieces[off + 3u] = (uint8_t)((im_prng(raster) & 0x0cu) | sub_idx);
            if (sub_idx != 0u) {
                off = (uint8_t)(off - 4u);
            }
        }

        for (;;) {
            partner = (uint8_t)(im_prng(raster) & 0x0fu);
            if (partner != im_pieces[off + 1u]) break;
        }
        while (im_claim_pair(im_pieces[off + 1u], partner) == 0u) {
            partner = (uint8_t)((partner + 1u) & 0x0fu);
        }
        im_pieces[off + 2u] = partner;
        im_pieces[off + 6u] = partner;

        for (;;) {
            partner = (uint8_t)(im_prng(raster) & 0x0fu);
            if (partner != im_pieces[off + 1u]) break;
        }
        while (im_claim_pair(im_pieces[off + 1u], partner) == 0u) {
            partner = (uint8_t)((partner + 1u) & 0x0fu);
        }
        im_pieces[off + 10u] = partner;
        im_pieces[off + 14u] = partner;

        off = (uint8_t)(off - 4u);
    }
}

/* $B29A: Pick a random unoccupied searchable furniture index (0..127) via $30F3. */
static uint8_t im_pick_empty_furniture_idx(uint8_t raster)
{
    for (;;) {
        uint8_t idx = (uint8_t)(im_prng(raster) >> 1);
        uint8_t slot = im_furn_slot_map[idx];
        if (im_furniture[slot] == IM_ITEM_EMPTY) {
            return idx;
        }
    }
}

/* $B263..$B299: Hide 36 puzzle pieces (0..35), 9 Lift Reset codes ($FC), and
 * 9 Snooze codes ($FD) across the searchable furniture slots. Writes both
 * im_furniture[126] and the live room descriptor heap im_room_heap. */
void im_hide_items(uint8_t raster)
{
    uint8_t i;
    uint8_t idx;
    for (i = 0u; i < IM_FURN_UNIQUE; ++i) {
        im_furniture[i] = IM_ITEM_EMPTY;
    }
    for (i = 0u; i < 128u; ++i) {
        im_room_heap[im_furn_item_offsets[i]] = IM_ITEM_EMPTY;
    }
    for (i = IM_PIECE_COUNT; i > 0u; --i) {
        idx = im_pick_empty_furniture_idx(raster);
        im_furniture[im_furn_slot_map[idx]] = (uint8_t)(i - 1u);
        im_room_heap[im_furn_item_offsets[idx]] = (uint8_t)(i - 1u);
    }
    for (i = 0u; i < 9u; ++i) {
        idx = im_pick_empty_furniture_idx(raster);
        im_furniture[im_furn_slot_map[idx]] = IM_ITEM_LIFT;
        im_room_heap[im_furn_item_offsets[idx]] = IM_ITEM_LIFT;
        idx = im_pick_empty_furniture_idx(raster);
        im_furniture[im_furn_slot_map[idx]] = IM_ITEM_SNOOZE;
        im_room_heap[im_furn_item_offsets[idx]] = IM_ITEM_SNOOZE;
    }
}

/* $B07E..$B0C2: Randomize robot behavior types across all 30 robot rooms. */
void im_init_robots(uint8_t raster)
{
    uint8_t i = 30u;
    while (i > 0u) {
        uint16_t base;
        uint16_t y = 0u;
        uint8_t orb_mask = 0u;
        --i;
        base = im_robot_room_offsets[i];
        while (im_room_heap[base + y] != 0xffu) {
            ++y;
        }
        ++y;
        if (im_room_heap[base + y] != 0xffu) {
            orb_mask = 0x10u;
        }
        y = 0u;
        while (im_room_heap[base + y] != 0xffu) {
            uint8_t t = (uint8_t)((im_prng(raster) & 0x1fu) | orb_mask);
            im_room_heap[base + y] = im_robot_type_tbl[t];
            y = (uint16_t)(y + 3u);
        }
    }
}

/* $B03B..$B07D: Reset all 29 room lift-platform state lists from $1D64. */
void im_reset_lifts(void)
{
    uint16_t src = 0u;
    uint8_t i;
    for (i = 0u; i < 29u; ++i) {
        uint16_t dst = im_lift_reset_offsets[i];
        uint8_t prev = 0u;
        for (;;) {
            uint8_t b = im_lift_reset_data[src];
            ++src;
            im_room_heap[dst] = b;
            ++dst;
            if (b == 0xffu && prev == 0xffu) {
                break;
            }
            prev = b;
        }
    }
}

/* $7236..$7248: Initialize a new mission's robots, lifts, password, punchcards,
 * 36 puzzle pieces, and hidden furniture items in exact original order. */
void im_init_mission(uint8_t raster)
{
    im_init_robots(raster);
    im_reset_lifts();
    im_pick_password(raster);
    im_generate_cards(raster);
    im_generate_puzzles(raster);
    im_hide_items(raster);
}

/* $AC1B..$AC4D helper: compute 40-column offset row * 40 + col. */
static uint16_t im_rowcol_off(uint8_t row, uint8_t col)
{
    return EB_HW_TILE_OFFSET(col, row, IM_SCREEN_STRIDE);
}

/* $A6FF: Shared zero-page descriptor cursor over im_room_heap. */
static CC8B_HOT const uint8_t *im_heap_p;

static uint8_t im_heap_next(void)
{
    return *im_heap_p++;
}

/* $AC4E/$A10F shared helper: draw or erase a stacked lift shaft (count+1 bars,
 * 6 rows apart) into dst_scr (im_room_screen or im_screen). */
static void im_draw_lift_stack(uint8_t *dst_scr, uint16_t off, uint8_t count, uint8_t erase)
{
    uint8_t *sp = dst_scr + off;
    uint8_t *cp = im_color + off;
    uint8_t k;
    uint8_t c = im_state.lift_color;
    for (k = 0u; k <= count; ++k) {
        if (erase != 0u) {
            sp[0] = IM_BLANK_TILE;
            sp[1] = IM_BLANK_TILE;
            sp[2] = IM_BLANK_TILE;
        } else {
            sp[0] = im_lift_tiles[0];
            sp[1] = im_lift_tiles[1];
            sp[2] = im_lift_tiles[2];
            if (im_state.term_ui_open == 0u) {
                cp[0] = c;
                cp[1] = c;
                cp[2] = c;
            }
        }
        sp -= 240u;
        cp -= 240u;
    }
}

static void im_agent_sub_y(uint8_t dy);
static void im_agent_add_y(uint8_t dy);

/* $AC61..$AC80: Draw a half-row split lift stack (lower split tiles $4F..$51
 * at lower_off and upper split tiles $4C..$4E at lower_off - 40). */
static void im_draw_lift_split(uint16_t lower_off, uint8_t count)
{
    uint8_t *sp = im_screen + lower_off;
    uint8_t *cp = im_color + lower_off;
    uint8_t c = im_state.lift_color;
    uint8_t k;
    for (k = 0u; k <= count; ++k) {
        uint8_t *up_s = sp - IM_SCREEN_STRIDE;
        uint8_t *up_c = cp - IM_SCREEN_STRIDE;
        sp[0] = im_lift_tiles[6];
        sp[1] = im_lift_tiles[7];
        sp[2] = im_lift_tiles[8];
        cp[0] = c;
        cp[1] = c;
        cp[2] = c;
        up_s[0] = im_lift_tiles[3];
        up_s[1] = im_lift_tiles[4];
        up_s[2] = im_lift_tiles[5];
        up_c[0] = c;
        up_c[1] = c;
        up_c[2] = c;
        sp -= 240u;
        cp -= 240u;
    }
}

/* $AD23..$AE1B: Advance smooth 4px/tick in-room lift animation by one step. */
static void im_lift_anim_tick(void)
{
    uint16_t off = im_rowcol_off(im_state.lift_anim_row, im_state.lift_anim_col);
    uint8_t cnt = im_state.lift_anim_cnt;

    if (im_state.lift_anim_dir == 1u) {
        if (im_state.lift_anim_phase == 0u) {
            im_draw_lift_split(off, cnt);
            im_agent_sub_y(4u);
            im_state.lift_anim_phase = 1u;
        } else {
            im_draw_lift_stack(im_screen, off, cnt, 1u);
            im_state.lift_anim_row = (uint8_t)(im_state.lift_anim_row - 1u);
            im_draw_lift_stack(im_screen, (uint16_t)(off - IM_SCREEN_STRIDE), cnt, 0u);
            im_agent_sub_y(4u);
            im_state.lift_anim_phase = 0u;
            im_state.lift_anim_rem = (uint8_t)(im_state.lift_anim_rem - 1u);
            if (im_state.lift_anim_rem == 0u) {
                im_state.lift_anim_dir = 0u;
            }
        }
    } else if (im_state.lift_anim_dir == 2u) {
        if (im_state.lift_anim_phase == 0u) {
            im_draw_lift_split((uint16_t)(off + IM_SCREEN_STRIDE), cnt);
            im_agent_add_y(4u);
            im_state.lift_anim_phase = 1u;
        } else {
            im_draw_lift_stack(im_screen, off, cnt, 1u);
            im_state.lift_anim_row = (uint8_t)(im_state.lift_anim_row + 1u);
            im_draw_lift_stack(im_screen, (uint16_t)(off + IM_SCREEN_STRIDE), cnt, 0u);
            im_agent_add_y(4u);
            im_state.lift_anim_phase = 0u;
            im_state.lift_anim_rem = (uint8_t)(im_state.lift_anim_rem - 1u);
            if (im_state.lift_anim_rem == 0u) {
                im_state.lift_anim_dir = 0u;
                im_state.invuln = 0u;
            }
        }
    }
}

/* Shared helper: draw or erase every lift shaft in the current room descriptor.
 * Advances im_heap_p past the $FF terminator of the lift section. */
static void im_draw_all_lifts(uint8_t *dst_scr, uint8_t erase)
{
    while ((*im_heap_p & 0x80u) == 0u) {
        uint8_t lrow = im_heap_p[0];
        uint8_t lcol = im_heap_p[1];
        uint8_t lcnt = im_heap_p[2];
        im_draw_lift_stack(dst_scr, im_rowcol_off(lrow, lcol), lcnt, erase);
        im_heap_p += 2u;
        while ((*im_heap_p & 0x80u) == 0u) {
            ++im_heap_p;
        }
        ++im_heap_p;
    }
    ++im_heap_p;
}

/* $ABDB: Load agent entry X/Y/MSB from the 6-byte doorway record at ep. */
static void im_load_agent_entry(const uint8_t *ep, uint8_t side, uint8_t sync_spr)
{
    uint8_t ax;
    uint8_t ay;
    uint8_t msb;
    if (side != 0u) {
        ++ep;
    }
    ax = ep[0];
    ay = ep[2];
    msb = ep[4];
    im_state.agent_x_lo[0] = ax;
    im_state.agent_x_lo[1] = ax;
    im_state.agent_x_lo[2] = ax;
    im_state.agent_y[1] = ay;
    im_state.agent_y[0] = (uint8_t)(ay + 0x0cu);
    im_state.agent_y[2] = (uint8_t)(ay + 0x15u);
    im_state.agent_x_msb = (uint8_t)(msb & 0x0eu);
    if (sync_spr != 0u) {
        im_sprites.x_msb = msb;
        im_sprites.x_lo[1] = ax;
        im_sprites.x_lo[2] = ax;
        im_sprites.x_lo[3] = ax;
        im_sprites.y[2] = ay;
        im_sprites.y[1] = im_state.agent_y[0];
        im_sprites.y[3] = im_state.agent_y[2];
    }
}

/* $A68B + $A714: Shared loader for room robots (sprites 4..7) and orb (sprite 0).
 * Reads from im_heap_p and leaves it right after the orb record. */
static void im_load_room_robots_and_orb(uint8_t enable_orb)
{
    uint8_t i;
    uint8_t r_idx = 0u;
    uint8_t r_cnt = 0u;
    uint8_t b;

    im_sprites.expand_x = 0x00u;
    im_sprites.expand_y = 0x00u;
    im_sprites.multicolor = 0xf0u;
    for (i = 4u; i < 8u; ++i) {
        im_sprites.image[i] = 0xc0u;
    }
    im_state.robot_list_end = 0xffu;
    for (;;) {
        uint8_t rtype = im_heap_next();
        uint8_t rrow;
        uint8_t rcol;
        uint8_t spr;
        uint16_t roff;
        uint16_t rx;
        if (rtype == 0xffu) break;
        rrow = im_heap_next();
        rcol = im_heap_next();
        roff = im_rowcol_off(rrow, rcol);
        rx = (uint16_t)((uint16_t)(rcol + 2u) << 3);
        r_cnt &= 3u;
        spr = (uint8_t)(4u + r_cnt);
        if (r_cnt >= 4u || spr >= 8u) break;
        im_robots.pc[r_cnt] = rtype;
        im_robots.flags[r_cnt] = 0x01u;
        im_robots.opcode[r_cnt] = 0xffu;
        im_robots.tile_lo[r_cnt] = (uint8_t)roff;
        im_robots.tile_hi[r_cnt] = (uint8_t)(roff >> 8);
        im_robots.sub_x[r_cnt] = 0x03u;
        im_sprites.y[spr] = (uint8_t)((uint8_t)(rrow << 3) + 0x1fu);
        im_sprites.x_lo[spr] = (uint8_t)rx;
        if ((rx & 0x0100u) != 0u) {
            im_sprites.x_msb |= im_bit_mask[spr];
        } else if (enable_orb != 0u) {
            im_sprites.x_msb &= (uint8_t)~im_bit_mask[spr];
        }
        im_state.robot_list_end = r_idx;
        r_idx = (uint8_t)(r_idx + 6u);
        ++r_cnt;
    }

    b = im_heap_next();
    if (b == 0xffu) {
        im_state.orb_active = 0xffu;
    } else {
        im_state.orb_type = b;
        im_sprites.x_lo[0] = im_heap_next();
        if (enable_orb != 0u) {
            im_sprites.x_msb &= 0xfeu;
            im_sprites.enabled |= 0x01u;
        }
        im_sprites.y[0] = im_heap_next();
        im_sprites.image[0] = 0x1fu;
        im_sprites.color[0] = 0x00u;
        im_sprites.multicolor = 0xf1u;
        im_state.orb_active = 0x00u;
    }
}

/* Shared furniture stamper/eraser used by im_build_room and im_search_step.
 * Returns the bottom-left screen offset (relative to dst_scr). */
static uint16_t im_stamp_furniture(uint8_t *dst_scr, uint8_t frow, uint8_t fcol,
                                   uint8_t fid, uint8_t blank_tiles, uint8_t write_color)
{
    uint16_t off = im_rowcol_off(frow, fcol);
    uint8_t cnt;
    uint8_t w;
    const uint8_t *cart;
    const uint8_t *sart;
    uint8_t *sp;
    uint8_t *cp;
    uint8_t y;
    if (fid >= 27u) return off;
    cnt = im_furn_cnt[fid];
    w = im_furn_w[fid];
    cart = im_furn_art + im_furn_art_off[fid];
    sart = cart + (uint16_t)cnt + 1u;
    sp = dst_scr + off;
    cp = im_color + off;
    y = w;
    for (;;) {
        sp[y] = blank_tiles ? IM_BLANK_TILE : sart[y];
        if (write_color) {
            cp[y] = cart[y];
        }
        if (cnt == 0u) break;
        --cnt;
        if (y > 0u) {
            --y;
        } else {
            sp += IM_SCREEN_STRIDE;
            cp += IM_SCREEN_STRIDE;
            cart += (uint8_t)(w + 1u);
            sart += (uint8_t)(w + 1u);
            y = w;
        }
    }
    return (uint16_t)(sp - dst_scr);
}

/* $A39C..$A73C (+ $ABDB, $A68B, $A714): Decompress room room_id (0..31) into
 * im_room_screen/im_color, initialize agent entry sprites, robots, orb, lifts,
 * searchable furniture table, and Simon-room display ($11/$1B). */
void im_build_room(uint8_t room_id, uint8_t entry_side)
{
    static const uint8_t simon_spr_img[4] = { 0x10u, 0x33u, 0x34u, 0x35u };
    static const uint8_t simon_spr_xy[8] = {
        0x3cu, 0x53u, 0xa0u, 0xe2u, 0xb8u, 0xe2u, 0xacu, 0xe2u
    };
    static const uint8_t simon_spr_col[4] = { 0x03u, 0x00u, 0x00u, 0x01u };
    uint8_t r;
    uint8_t plat_col;
    uint8_t furn_len;
    uint8_t b;
    uint8_t *sp;
    uint8_t *cp;

    im_state.room_mode = room_id;
    im_state.entry_side = entry_side;
    im_state.jump_state = 0x00u;
    im_state.footstep_sfx = 0u;
    im_state.lift_anim_dir = 0u;
    im_state.search_idx = 0xffu;
    im_state.search_popup = 0u;
    im_state.simon_req = 0u;
    im_state.simon_state = 0u;
    im_state.simon_freq = 0u;
    for (r = 0u; r < IM_SPRITE_COUNT; ++r) {
        im_sprites.y[r] = 0u;
    }
    im_state.in_room = (uint8_t)(im_state.in_room + 2u);
    im_fill_buf1000(im_room_screen, IM_BLANK_TILE);
    im_state.charset_sel = 1u; /* Room tile set */

    im_heap_p = im_room_heap + im_room_ptrs[room_id & 0x1fu];
    im_state.bg_color = im_heap_next();
    im_state.bg1_color = im_heap_next();
    im_state.bg2_color = im_heap_next();
    plat_col = im_heap_next();

    /* Platforms: (lo, hi in $C100..$C4FF, width_minus_1) terminated by $FF */
    for (;;) {
        uint8_t lo = im_heap_next();
        uint8_t hi;
        uint8_t w;
        uint16_t off;
        if (lo == 0xffu) break;
        hi = im_heap_next();
        w = im_heap_next();
        off = (uint16_t)(((uint16_t)(hi - 0xc1u) << 8) | lo);
        sp = im_room_screen + off;
        cp = im_color + off;
        for (;;) {
            sp[w] = 0x46u;
            cp[w] = plat_col;
            if (w == 0u) break;
            --w;
            sp[w] = 0x45u;
            cp[w] = plat_col;
            if (w == 0u) break;
            --w;
        }
    }

    /* Left/right room border walls ($47 col 0, $48 col 39) on all 25 rows */
    sp = im_room_screen;
    cp = im_color;
    for (r = 0u; r < 25u; ++r) {
        sp[0] = 0x47u;
        cp[0] = plat_col;
        sp[39] = 0x48u;
        cp[39] = plat_col;
        sp += IM_SCREEN_STRIDE;
        cp += IM_SCREEN_STRIDE;
    }

    /* Door openings: (lo, hi in $C100..$C4FF, sill_tile) terminated by $FF */
    for (;;) {
        uint8_t lo = im_heap_next();
        uint8_t hi;
        uint8_t sill;
        uint16_t off;
        uint8_t k;
        if (lo == 0xffu) break;
        hi = im_heap_next();
        sill = im_heap_next();
        off = (uint16_t)(((uint16_t)(hi - 0xc1u) << 8) | lo);
        sp = im_room_screen + off;
        for (k = 0u; k < 5u; ++k) {
            *sp = IM_BLANK_TILE;
            sp += IM_SCREEN_STRIDE;
        }
        *sp = sill;
    }

    /* $ABDB: Agent entry position for left (0) or right (1) door */
    im_load_agent_entry(im_heap_p, entry_side, 1u);
    im_heap_p += 6u;

    /* $A68B + $A714: Room robots & security orb */
    im_load_room_robots_and_orb(0u);

    /* Room sprite colors & enable mask */
    im_state.spr_shared_col = im_heap_next();
    im_state.spr_mc2_color = im_heap_next();
    b = im_heap_next();
    im_state.robot_color_a = b;
    for (r = 4u; r < 8u; ++r) {
        im_sprites.color[r] = b;
    }
    im_state.robot_color_b = im_heap_next();
    im_state.room_spr_en = im_heap_next();

    /* Lift shafts ($81/$82) */
    im_state.lift_desc_off = (uint16_t)(im_heap_p - im_room_heap);
    im_state.lift_color = (im_state.bg_color == 0x07u) ? 0x09u : 0x0fu;
    im_draw_all_lifts(im_room_screen, 0u);
    im_state.furn_desc_off = (uint16_t)(im_heap_p - im_room_heap);

    /* Search records store two inclusive offsets in the packed tile grid,
     * followed by the search duration and item ID. */
    furn_len = 0u;
    while ((*im_heap_p & 0x80u) == 0u) {
        uint8_t frow = im_heap_next();
        uint8_t fcol = im_heap_next();
        uint8_t fid = im_heap_next();
        uint8_t fitem = im_heap_next();
        uint16_t bot_off;
        if (fid >= 27u) break;
        bot_off = im_stamp_furniture(im_room_screen, frow, fcol, fid,
                                     (uint8_t)(fitem == 0xf0u), 1u);
        if (fid != 0x18u && fid != 0x19u) {
            uint16_t br = (uint16_t)(bot_off + im_furn_w[fid]);
            uint8_t *fp = im_room_furn + furn_len;
            fp[0] = (uint8_t)bot_off;
            fp[1] = (uint8_t)(bot_off >> 8);
            fp[2] = (uint8_t)br;
            fp[3] = (uint8_t)(br >> 8);
            fp[4] = im_furn_stime[fid];
            fp[5] = fitem;
            furn_len = (uint8_t)(furn_len + 6u);
        }
    }
    im_state.room_furn_len = furn_len;
    im_room_furn[furn_len] = 0xffu;

    /* Special musical Simon-Says checkerboard rooms ($11 and $1B) */
    if (room_id == 0x11u || room_id == 0x1bu) {
        uint8_t *s_top = im_room_screen + 0x007cu;
        uint8_t *c_top = im_color + 0x007cu;
        uint8_t *s_mid = im_room_screen + 0x0284u;
        uint8_t *c_mid = im_color + 0x0284u;
        uint8_t *s_bot = im_room_screen + 0x02acu;
        uint8_t *c_bot = im_color + 0x02acu;
        im_room_screen[0x007bu] = 0x00u;
        im_room_screen[0x009cu] = 0x02u;
        im_room_screen[0x02abu] = 0x05u;
        im_room_screen[0x02ccu] = 0x07u;
        for (r = 0u; r < 32u; ++r) {
            s_top[r] = 0x01u;
            c_top[r] = 0x0eu;
            s_mid[r] = 0x10u;
            c_mid[r] = 0x0cu;
            s_bot[r] = 0x06u;
            c_bot[r] = 0x0eu;
        }
        im_room_screen[0x02bbu] = 0x11u;
        im_room_screen[0x02bcu] = 0x11u;
        sp = im_room_screen + 0x007bu;
        cp = im_color + 0x007bu;
        cp[0] = 0x0eu;
        cp[0x21] = 0x0eu;
        for (r = 0u; r < 13u; ++r) {
            sp += IM_SCREEN_STRIDE;
            cp += IM_SCREEN_STRIDE;
            sp[0] = 0x03u;
            cp[0] = 0x0eu;
            sp[0x21] = 0x04u;
            cp[0x21] = 0x0eu;
        }
        cp[IM_SCREEN_STRIDE] = 0x0eu;
        cp[IM_SCREEN_STRIDE + 0x21u] = 0x0eu;
        for (r = 0u; r < 144u; ++r) {
            im_simon_buf[r] = im_simon_tiles[r];
        }
        for (r = 0u; r < 4u; ++r) {
            im_sprites.image[4u + r] = simon_spr_img[r];
            im_sprites.color[4u + r] = simon_spr_col[r];
            im_sprites.x_lo[4u + r] = simon_spr_xy[(uint8_t)(r << 1)];
            im_sprites.y[4u + r] = simon_spr_xy[(uint8_t)((r << 1) + 1u)];
        }
        im_sprites.multicolor = 0x80u;
        im_sprites.image[0] = 0x1eu;
    }
}

/* $A2ED instant reveal: copy im_room_screen -> im_screen, apply room sprite
 * enable mask, and decrement in_room (2 -> 1 entering room, 1 -> 0 exiting). */
void im_room_curtain_finish(void)
{
    im_copy_buf1000(im_screen, im_room_screen);
    if (im_state.in_room > 0u) {
        im_state.in_room = (uint8_t)(im_state.in_room - 1u);
    }
    im_state.agent_pose = 0x0eu;
    im_sprites.enabled = im_state.room_spr_en;
}

/* $B68F..$B74B: Draw the pocket-computer mini-map into rows 16..23 cols 7..27
 * and position sprite 6 as the "you are here" indicator. */
void im_draw_minimap(void)
{
    uint8_t *sp = im_screen + 0x0287u;
    uint8_t *cp = im_color + 0x0287u;
    uint8_t row;
    uint8_t col;
    uint8_t m = 0u;
    for (col = 0u; col <= 20u; ++col) {
        sp[col] = 0xf4u;
        cp[col] = 0x07u;
    }
    sp[0] = 0xf0u;
    sp[20] = 0xf1u;
    sp += IM_SCREEN_STRIDE;
    cp += IM_SCREEN_STRIDE;
    for (row = 0u; row < 6u; ++row) {
        sp[0] = 0xf5u;
        cp[0] = 0x07u;
        sp[1] = 0xfcu;
        cp[1] = 0x05u;
        for (col = 2u; col < 19u; ++col) {
            sp[col] = im_map_meta[m++];
            cp[col] = 0x05u;
        }
        sp[19] = 0xfcu;
        cp[19] = 0x05u;
        sp[20] = 0xf5u;
        cp[20] = 0x07u;
        sp += IM_SCREEN_STRIDE;
        cp += IM_SCREEN_STRIDE;
    }
    for (col = 0u; col <= 20u; ++col) {
        sp[col] = 0xf4u;
        cp[col] = 0x07u;
    }
    sp[0] = 0xf2u;
    sp[20] = 0xf3u;

    im_sprites.x_lo[6] = im_state.elev_x;
    im_sprites.x_msb &= 0xbfu;
    im_sprites.y[6] = im_state.elev_y;
    im_sprites.color[6] = 0x00u;
    im_sprites.image[6] = 0x36u;
    im_sprites.expand_x &= 0xbfu;
    im_state.pocket_mode = 0u;
}

/* $B74C..$B77B: Mark a visited corridor/room tile in im_map_meta ($FF30). */
void im_mark_minimap_room(uint8_t exit_side)
{
    uint8_t side = im_state.entry_side;
    uint8_t e4;
    uint8_t e5;
    uint8_t e6;
    uint8_t idx;
    if (side == exit_side) {
        side = (uint8_t)(side ^ 0x01u);
    }
    e6 = (uint8_t)(side << 1);
    e4 = (uint8_t)((uint8_t)(im_state.elev_x - 0x68u) >> 3);
    e5 = (uint8_t)((uint8_t)((uint8_t)(im_state.elev_y - 0xb8u) & 0xf8u) << 1);
    idx = (uint8_t)((uint8_t)(e5 >> 4) + e5 + e4 + e6);
    im_map_meta[idx] = (uint8_t)(idx + 0x8au);
}

/* $AF3F..$AFE4: Rebuild elevator screen, shaft colors, mini-map, and sprites
 * when exiting a room back into the elevator corridor. */
void im_return_to_elevator(uint8_t raster)
{
    uint8_t shaft = (uint8_t)((uint8_t)(im_state.elev_x - 0x6bu) >> 4);
    im_sprites.x_lo[0] = 0xcau;
    im_state.agent_y[0] = 0x6au;
    im_state.agent_y[1] = 0x5eu;
    im_state.agent_y[2] = 0x73u;
    im_sprites.y[1] = 0x6au;
    im_sprites.y[2] = 0x5eu;
    im_sprites.y[3] = 0x73u;
    im_state.room_spr_en = 0xcfu;
    im_state.bg_color = 0x0cu;
    im_state.bg1_color = im_elev_col1[shaft & 0x07u];
    im_state.bg2_color = im_elev_col2[shaft & 0x07u];
    im_state.charset_sel = 0u;
    im_state.corr_row[0] = 0xffu;
    im_state.corr_row[1] = 0xffu;
    im_state.elev_y = (uint8_t)(im_state.elev_y - 2u);
    im_state.shaft_step = 0u;
    im_draw_elevator_screen(raster);
    im_check_top_cap();
    im_clear_pocket_window();
    im_draw_minimap();
    im_copy_buf1000(im_room_screen, im_screen);
    im_fill_buf1000(im_screen, IM_BLANK_TILE);
    im_sprites.image[6] = 0x36u;
    im_setup_elevator_sprites();
    im_state.robot_plasma = 0u;
    im_state.robot_turn_sfx = 0u;
    im_state.footstep_sfx = 0u;
    im_state.lift_anim_dir = 0u;
    im_state.search_idx = 0xffu;
    im_state.search_popup = 0u;
    im_state.simon_req = 0u;
    im_state.simon_state = 0u;
    im_state.simon_freq = 0u;
}

/* $85B3..$85C7: Ramp logical elevator motor pitch parameters ($25, $26). */
static void im_elevator_ramp_motor(void)
{
    if (im_state.elev_pitch_a < 0x20u) {
        im_state.elev_pitch_a = (uint8_t)(im_state.elev_pitch_a + 4u);
    }
    if (im_state.elev_pitch_b < 0x18u) {
        im_state.elev_pitch_b = (uint8_t)(im_state.elev_pitch_b + 3u);
    }
    im_state.elev_motor_on = 1u;
}

/* $3A1B..$3A3B: Decay logical elevator motor pitch when stationary. */
void im_elevator_decay_motor(void)
{
    if (im_state.elev_pitch_a == 0u) {
        im_state.elev_motor_on = 0u;
        return;
    }
    im_state.elev_pitch_a = (uint8_t)(im_state.elev_pitch_a - 4u);
    if (im_state.elev_pitch_b != 0u) {
        im_state.elev_pitch_b = (uint8_t)(im_state.elev_pitch_b - 3u);
    }
}

/* $855A..$858F: Move elevator up by one shaft step (returns 1 if moved). */
uint8_t im_elevator_move_up(uint8_t raster)
{
    if (im_state.top_cap != 0u) {
        return 0u;
    }
    if (im_state.shaft_step == 0u) {
        im_state.shaft_step = 5u;
        im_state.elev_y = (uint8_t)(im_state.elev_y - 1u);
    } else {
        im_state.shaft_step = (uint8_t)(im_state.shaft_step - 1u);
    }
    if (im_state.shaft_phase == 0u) {
        im_state.shaft_phase = 2u;
    } else {
        im_state.shaft_phase = (uint8_t)(im_state.shaft_phase - 1u);
    }
    im_scroll_shaft_down_screen();
    im_scroll_shaft_down_color();
    im_draw_shaft_top_row(raster);
    im_elevator_ramp_motor();
    return 1u;
}

/* $8590..$85B2: Move elevator down by one shaft step (returns 1 if moved). */
uint8_t im_elevator_move_down(uint8_t raster)
{
    if (im_state.bot_cap != 0u) {
        return 0u;
    }
    im_scroll_shaft_up();
    im_draw_shaft_bottom_row(raster);
    im_elevator_ramp_motor();
    im_shaft_step();
    return 1u;
}

/* $3A15..$3AC5: Single-step elevator cab controller (active-high joy_mask).
 * Moves between corridor landings (corr_row == $0B) and shaft caps, or raises
 * pocket_req when Fire is pressed standing in the cab. */
void im_elevator_step(uint8_t joy_mask, uint8_t raster)
{
    im_state.pocket_req = 0u;
    if (im_state.elev_moving == 1u) {
        if ((joy_mask & IM_JOY_DOWN) != 0u) {
            im_state.elev_moving = 2u;
        } else {
            (void)im_elevator_move_up(raster);
            if (im_state.top_cap != 0u ||
                im_state.corr_row[0] == 0x0bu || im_state.corr_row[1] == 0x0bu) {
                im_state.elev_moving = 0u;
            }
            return;
        }
    }
    if (im_state.elev_moving == 2u) {
        if ((joy_mask & IM_JOY_UP) != 0u) {
            im_state.elev_moving = 1u;
            (void)im_elevator_move_up(raster);
            if (im_state.top_cap != 0u ||
                im_state.corr_row[0] == 0x0bu || im_state.corr_row[1] == 0x0bu) {
                im_state.elev_moving = 0u;
            }
        } else {
            (void)im_elevator_move_down(raster);
            if (im_state.bot_cap != 0u ||
                im_state.corr_row[0] == 0x0bu || im_state.corr_row[1] == 0x0bu) {
                im_state.elev_moving = 0u;
            }
        }
        return;
    }

    im_elevator_decay_motor();
    if ((joy_mask & IM_JOY_FIRE) != 0u) {
        if (im_state.fire_held == 0u) {
            im_state.fire_held = 1u;
            if (im_state.agent_pose == 0x0eu) {
                im_state.pocket_req = 1u;
                return;
            }
            if (im_state.agent_pose < 0x10u) {
                im_state.fire_action = (uint8_t)(im_state.fire_action + 1u);
            }
        }
    } else {
        im_state.fire_held = 0u;
    }

    /* Check if agent sprite 1 is standing centered inside the elevator cab. */
    if ((im_sprites.x_msb & 0x02u) == 0u &&
        im_sprites.x_lo[1] >= 0xa2u && im_sprites.x_lo[1] < 0xb7u &&
        im_state.agent_pose == 0x0eu) {
        if ((joy_mask & IM_JOY_UP) != 0u) {
            im_state.elev_moving = 1u;
            (void)im_elevator_move_up(raster);
            if (im_state.top_cap != 0u ||
                im_state.corr_row[0] == 0x0bu || im_state.corr_row[1] == 0x0bu) {
                im_state.elev_moving = 0u;
            }
        } else if ((joy_mask & IM_JOY_DOWN) != 0u) {
            im_state.elev_moving = 2u;
            (void)im_elevator_move_down(raster);
            if (im_state.bot_cap != 0u ||
                im_state.corr_row[0] == 0x0bu || im_state.corr_row[1] == 0x0bu) {
                im_state.elev_moving = 0u;
            }
        }
    }
}

/* $8C46..$8C54: Agent hitbox top Y = max(sprite1.y + pose_top[pose], $33). */
uint8_t im_agent_top(void)
{
    uint8_t pose = im_state.agent_pose;
    uint8_t y;
    if (pose >= 28u) return 0x33u;
    y = (uint8_t)(im_sprites.y[1] + im_pose_top[pose]);
    return y < 0x33u ? 0x33u : y;
}

/* $8C55..$8C5D: Agent hitbox bottom Y = sprite1.y + pose_bot[pose]. */
uint8_t im_agent_bottom(void)
{
    uint8_t pose = im_state.agent_pose;
    if (pose >= 28u) return im_sprites.y[1];
    return (uint8_t)(im_sprites.y[1] + im_pose_bot[pose]);
}

/* $8C5E..$8C94: Agent hitbox left 9-bit X coordinate. */
uint16_t im_agent_left(void)
{
    uint8_t lo = im_sprites.x_lo[1];
    uint8_t msb = (uint8_t)((im_sprites.x_msb >> 1) & 1u);
    uint8_t pose = im_state.agent_pose;
    if (pose >= 28u) return 0u;
    if ((im_state.elev_dir & 0x80u) != 0u) {
        uint8_t off = im_pose_left[pose];
        uint16_t sum = (uint16_t)lo + off;
        if ((off & 0x80u) != 0u) {
            if (sum < 0x0100u) {
                msb = 0u;
            }
            return (uint16_t)(((uint16_t)msb << 8) | (uint8_t)sum);
        }
        if (sum >= 0x0100u) {
            return (uint16_t)(0x0100u | (uint8_t)sum);
        }
        return (uint16_t)(((uint16_t)msb << 8) | (uint8_t)sum);
    } else {
        uint8_t off = (uint8_t)(0x17u - im_pose_right[pose]);
        uint16_t sum = (uint16_t)lo + off;
        if (sum >= 0x0100u) {
            msb = 1u;
        }
        return (uint16_t)(((uint16_t)msb << 8) | (uint8_t)sum);
    }
}

/* $8C95..$8CC2: Agent hitbox right 9-bit X coordinate. */
uint16_t im_agent_right(void)
{
    uint8_t lo = im_sprites.x_lo[1];
    uint8_t msb = (uint8_t)((im_sprites.x_msb >> 1) & 1u);
    uint8_t pose = im_state.agent_pose;
    uint8_t off;
    uint16_t sum;
    if (pose >= 28u) return 0u;
    off = (im_state.elev_dir & 0x80u) != 0u
              ? im_pose_right[pose]
              : (uint8_t)(0x17u - im_pose_left[pose]);
    sum = (uint16_t)lo + off;
    if (sum >= 0x0100u) {
        msb = 1u;
    }
    return (uint16_t)(((uint16_t)msb << 8) | (uint8_t)sum);
}

/* $94FA..$95D9: In-room sprite/orb/robot collision logic.
 * Each bit identifies a sprite that overlapped another sprite. Compare
 * Manhattan distances to distinguish agent hits from robot hits. */
void im_check_room_collision(uint8_t overlap_mask)
{
    uint8_t mask = overlap_mask;
    uint8_t cy;
    uint8_t cx2;
    uint8_t orb_cy;
    uint8_t orb_cx2;
    uint8_t dy;
    uint8_t dx2;
    uint16_t dist;

    if (im_state.agent_dying != 0u || im_state.in_room == 0u ||
        im_state.room_mode == 0x11u || im_state.room_mode == 0x1bu) {
        return;
    }
    if ((im_sprites.enabled & 0xf1u) == 0u) {
        return;
    }
    if (im_state.jump_state != 0xffu) {
        mask &= 0x01u;
    }
    if ((im_state.orb_active & 0x80u) != 0u) {
        if ((mask & 0xf1u) != 0u) {
            im_state.timeout = 0x01u;
            im_state.jump_state = 0x00u;
            im_state.orb_active = 0xffu;
        }
        return;
    }
    if ((mask & 0x01u) == 0u) {
        if ((mask & 0xf0u) != 0u) {
            im_state.timeout = 0x01u;
            im_state.jump_state = 0x00u;
            im_state.orb_active = 0xffu;
        }
        return;
    }

    /* $94DB: Compute agent hitbox center (cy, cx/2). */
    cy = (uint8_t)(((uint16_t)im_agent_top() + im_agent_bottom()) >> 1);
    cx2 = (uint8_t)(((uint16_t)(im_agent_left() >> 1) + (im_agent_right() >> 1)) >> 1);

    /* Manhattan distance from orb (sprite 0) center to agent center. */
    orb_cy = (uint8_t)(im_sprites.y[0] + 8u);
    dy = orb_cy >= cy ? (uint8_t)(orb_cy - cy) : (uint8_t)(cy - orb_cy);
    orb_cx2 = (uint8_t)(im_spr_x_half(0u) + 6u);
    dx2 = orb_cx2 >= cx2 ? (uint8_t)(orb_cx2 - cx2) : (uint8_t)(cx2 - orb_cx2);

    if (dx2 >= 0x80u) {
        im_state.orb_active = 0xffu;
        im_sprites.enabled &= 0xfeu;
        return;
    }
    dist = (uint16_t)((uint16_t)(dx2 << 1) + dy);
    if (dist >= 0x40u) {
        im_state.orb_active = 0xffu;
        im_sprites.enabled &= 0xfeu;
        return;
    }

    /* If any active robot (sprites 4..4+count-1) is strictly closer to the orb,
     * the overlap was orb-vs-robot rather than orb-vs-agent. */
    if ((im_state.robot_list_end & 0x80u) == 0u) {
        uint8_t r_cnt = 0u;
        uint8_t rem = im_state.robot_list_end;
        while (rem >= 6u) {
            rem = (uint8_t)(rem - 6u);
            ++r_cnt;
        }
        for (;;) {
            uint8_t r_idx = (uint8_t)(4u + r_cnt);
            uint8_t r_cy;
            uint8_t r_dy;
            uint8_t r_cx2;
            uint8_t r_dx2;
            if (r_idx >= 8u) break;
            r_cy = (uint8_t)(im_sprites.y[r_idx] + 9u);
            r_dy = r_cy >= orb_cy ? (uint8_t)(r_cy - orb_cy) : (uint8_t)(orb_cy - r_cy);
            r_cx2 = (uint8_t)(im_spr_x_half(r_idx) + 6u);
            r_dx2 = r_cx2 >= orb_cx2 ? (uint8_t)(r_cx2 - orb_cx2) : (uint8_t)(orb_cx2 - r_cx2);
            if (r_dx2 < 0x80u) {
                uint16_t r_dist = (uint16_t)((uint16_t)(r_dx2 << 1) + r_dy);
                if (r_dist < dist) {
                    im_state.orb_active = 0xffu;
                    im_sprites.enabled &= 0xfeu;
                    return;
                }
            }
            if (r_cnt == 0u) break;
            --r_cnt;
        }
    }

    if (im_state.invuln == 0u) {
        im_state.timeout = 0x01u;
        im_state.jump_state = 0x00u;
        im_state.orb_active = 0xffu;
    }
}

/* $8D05..$8D5C: Somersault jump sprite Y/X deltas (poses $10..$1B) and
 * 28-pose agent image IDs ($8D41). */
static const uint8_t im_jump_dy1[12] = {
    0x00u, 0x0cu, 0xfeu, 0x01u, 0x00u, 0x00u, 0x01u, 0x00u,
    0xffu, 0xf8u, 0xfdu, 0x00u
};
static const uint8_t im_jump_dy2[12] = {
    0x00u, 0x00u, 0xfeu, 0x01u, 0x01u, 0x00u, 0x00u, 0x00u,
    0x00u, 0x00u, 0x00u, 0x00u
};
static const uint8_t im_jump_dy3[12] = {
    0x00u, 0x00u, 0x10u, 0x01u, 0x03u, 0x00u, 0x01u, 0x00u,
    0xffu, 0xf8u, 0xf4u, 0x00u
};
static const uint8_t im_jump_dx12[12] = {
    0xfeu, 0x07u, 0x07u, 0x0cu, 0x03u, 0x06u, 0x07u, 0x08u,
    0x0cu, 0x02u, 0x06u, 0x08u
};
static const uint8_t im_jump_dx3[12] = {
    0xfeu, 0x07u, 0xffu, 0x0cu, 0x0bu, 0x06u, 0x07u, 0x08u,
    0x0cu, 0x02u, 0x06u, 0x08u
};
static const uint8_t im_pose_spr_img[28] = {
    0x80u, 0x84u, 0x88u, 0x8cu, 0x90u, 0x94u, 0x98u, 0x80u,
    0x84u, 0x88u, 0x8cu, 0x90u, 0x94u, 0x98u, 0x9cu, 0x9fu,
    0xbdu, 0xbau, 0xb7u, 0xb4u, 0xb2u, 0xb0u, 0xaeu, 0xacu,
    0xaau, 0xa8u, 0xa5u, 0xa2u
};

/* $8CC3..$8D04: Probe tile at 9-bit sprite X (x9) and 8-bit sprite Y (y).
 * Returns 1 if solid ($45..$51: platform, wall, or lift), 0 otherwise.
 * Also outputs the tile byte and 40x25 screen offset when in bounds.
 *
 * Boundary note for Y = 250..255 (row 25): falling agents can reach Y up to
 * $FF before death triggers at $86A7 (bottom >= $F8). In all 32 rooms the
 * original reads values outside the solid range ($45..$51) beyond the
 * last row. Treat it as open space without reading past im_screen. */
uint8_t im_tile_solid(uint16_t x9, uint8_t y, uint8_t *out_tile, uint16_t *out_off)
{
    uint8_t row;
    uint8_t hx;
    uint8_t col;
    uint16_t off;
    uint8_t tile;

    if (y < 0x32u) {
        return 0u;
    }
    row = (uint8_t)((uint8_t)(y - 0x32u) >> 3);
    if (row >= IM_SCREEN_ROWS) {
        return 0u;
    }
    hx = (uint8_t)(x9 >> 1);
    if (hx < 0x0cu) {
        return 0u;
    }
    col = (uint8_t)((uint8_t)(hx - 0x0cu) >> 2);
    if (col >= IM_SCREEN_COLS) {
        return 0u;
    }
    off = EB_HW_TILE_OFFSET(col, row, IM_SCREEN_STRIDE);
    tile = im_screen[off];
    if (out_tile) *out_tile = tile;
    if (out_off) *out_off = off;
    return (uint8_t)((tile >= 0x45u && tile < 0x52u) ? 1u : 0u);
}

/* $87D3..$87EA: Sync agent shadow coords ($2C..$32) into logical sprites 1..3. */
void im_agent_sync_pos(void)
{
    uint8_t i;
    for (i = 0u; i < 3u; ++i) {
        im_sprites.x_lo[1u + i] = im_state.agent_x_lo[i];
        im_sprites.y[1u + i] = im_state.agent_y[i];
    }
    im_sprites.x_msb = (uint8_t)((im_sprites.x_msb & 0xf1u) | im_state.agent_x_msb);
}

/* $8AEF..$8B1F: Subtract dx from all three agent sprites' 9-bit X. */
static void im_agent_sub_x(uint8_t dx)
{
    uint8_t i;
    for (i = 0u; i < 3u; ++i) {
        uint8_t bit = (uint8_t)(0x02u << i);
        if (im_state.agent_x_lo[i] < dx) {
            im_state.agent_x_msb &= (uint8_t)~bit;
        }
        im_state.agent_x_lo[i] = (uint8_t)(im_state.agent_x_lo[i] - dx);
    }
    im_agent_sync_pos();
}

/* $8B21..$8B50: Add dx to all three agent sprites' 9-bit X. */
static void im_agent_add_x(uint8_t dx)
{
    uint8_t i;
    for (i = 0u; i < 3u; ++i) {
        uint8_t bit = (uint8_t)(0x02u << i);
        uint16_t sum = (uint16_t)im_state.agent_x_lo[i] + (uint16_t)dx;
        if (sum > 0xffu) {
            im_state.agent_x_msb |= bit;
        }
        im_state.agent_x_lo[i] = (uint8_t)sum;
    }
    im_agent_sync_pos();
}

/* $8B51..$8B5E: Subtract dy from all three agent sprites' Y. */
static void im_agent_sub_y(uint8_t dy)
{
    uint8_t i;
    for (i = 0u; i < 3u; ++i) {
        im_state.agent_y[i] = (uint8_t)(im_state.agent_y[i] - dy);
    }
    im_agent_sync_pos();
}

/* $8B5F..$8B6B: Add dy to all three agent sprites' Y. */
static void im_agent_add_y(uint8_t dy)
{
    uint8_t i;
    for (i = 0u; i < 3u; ++i) {
        im_state.agent_y[i] = (uint8_t)(im_state.agent_y[i] + dy);
    }
    im_agent_sync_pos();
}

/* $8731..$8761: Update agent sprites 1..3 images, enable bit 2, and H-flip flag. */
void im_agent_sync_sprites(void)
{
    uint8_t pose = im_state.agent_pose;
    uint8_t img = im_pose_spr_img[pose];

    im_agent_sync_pos();
    if (pose >= 0x14u && pose < 0x1au) {
        im_sprites.enabled &= 0xfbu;
    } else {
        im_sprites.image[2] = img;
        im_sprites.enabled |= 0x04u;
        ++img;
    }
    im_sprites.image[3] = img;
    ++img;
    if (pose >= 0x07u && pose < 0x0eu) {
        ++img;
    }
    im_sprites.image[1] = img;
    /* ROM agent sprites ($6000..$6FFF, byte $3F = $80) face left unflipped;
     * mirror horizontally ($8762..$87D2) when facing right (elev_dir == $01). */
    if ((im_state.elev_dir & 0x80u) == 0u) {
        im_sprites.flip_x |= 0x0eu;
    } else {
        im_sprites.flip_x &= 0xf1u;
    }
}

/* $AEB0..$AEC4: Foot-support tile probe offset from agent left X. */
static uint8_t im_floor_probe(uint16_t lx, uint8_t fy, uint8_t off_left, uint8_t off_right)
{
    uint8_t off = ((im_state.elev_dir & 0x80u) != 0u) ? off_left : off_right;
    return im_tile_solid((uint16_t)(lx + off), fy, 0, 0);
}

/* $AE36..$AEAF: Check floor support beneath the agent's feet; increments
 * fall_timer ($41) if unsupported, clears fall_timer/fall_wall_hit if landed. */
void im_agent_check_floor(void)
{
    uint8_t fy = (uint8_t)(im_agent_bottom() - 1u);
    uint16_t lx = im_agent_left();
    uint8_t pose = im_state.agent_pose;
    uint8_t supported = 0u;

    if (pose == 0x00u || pose == 0x07u) {
        supported = im_floor_probe(lx, fy, 5u, 8u);
    } else if (pose == 0x06u || pose == 0x0du) {
        supported = im_floor_probe(lx, fy, 9u, 3u);
    } else if (pose == 0x0eu) {
        supported = im_floor_probe(lx, fy, 5u, 6u);
        if (supported == 0u) {
            supported = im_floor_probe(lx, fy, 9u, 2u);
        }
    } else if (pose == 0x10u) {
        supported = im_floor_probe(lx, fy, 7u, 8u);
        if (supported == 0u) {
            supported = im_floor_probe(lx, fy, 13u, 2u);
        }
    } else {
        return;
    }

    if (supported != 0u) {
        im_state.fall_timer = 0u;
        im_state.fall_wall_hit = 0u;
        return;
    }

    /* Doorway edge grace zones ($AE8D..$AEA5) */
    if ((im_state.elev_dir & 0x80u) == 0u) {
        if (im_agent_right() >= 0x0160u) {
            im_state.fall_timer = 0u;
            im_state.fall_wall_hit = 0u;
            return;
        }
    } else {
        if (lx < 0x0018u) {
            im_state.fall_timer = 0u;
            im_state.fall_wall_hit = 0u;
            return;
        }
    }
    im_state.fall_timer = (uint8_t)(im_state.fall_timer + 1u);
}

/* $8AA8..$8ACA / $8ACB..$8AED: Dual vertical probe for side wall collision. */
static uint8_t im_side_probe(uint8_t hx, uint8_t mid_y)
{
    uint16_t x9 = (uint16_t)((uint16_t)hx << 1);
    if (im_tile_solid(x9, mid_y, 0, 0) != 0u) {
        return 1u;
    }
    if (im_state.agent_pose >= 0x14u && im_state.agent_pose < 0x19u) {
        return 0u;
    }
    return im_tile_solid(x9, (uint8_t)(mid_y - 8u), 0, 0);
}

/* Shared horizontal/vertical swept tile probe helpers for im_agent_collide_tiles. */
static uint8_t im_sweep_probe(uint8_t *pos, uint8_t dist, uint8_t step,
                              uint8_t neg, uint8_t is_vert, uint8_t other)
{
    uint8_t steps = is_vert ? (uint8_t)(dist >> 3) : (uint8_t)(dist >> 2);
    uint8_t rem = is_vert ? (uint8_t)(dist & 7u) : (uint8_t)(dist & 3u);
    uint16_t mx9 = (uint16_t)(((uint16_t)other << 1) | 1u);
    uint8_t p = *pos;
    uint8_t hit;
    while (steps != 0u) {
        p = neg ? (uint8_t)(p - step) : (uint8_t)(p + step);
        hit = is_vert ? im_tile_solid(mx9, p, 0, 0) : im_side_probe(p, other);
        if (hit != 0u) {
            *pos = p;
            return 1u;
        }
        --steps;
    }
    p = neg ? (uint8_t)(p - rem) : (uint8_t)(p + rem);
    *pos = p;
    return is_vert ? im_tile_solid(mx9, p, 0, 0) : im_side_probe(p, other);
}

/* $88F7..$8AA7: Swept tile collision resolution for both corridor clamping
 * (in_room == 0) and 4-sided in-room solid tile resolution (in_room != 0). */
void im_agent_collide_tiles(uint8_t prev_lx, uint8_t prev_rx,
                            uint8_t prev_top, uint8_t prev_bot)
{
    uint8_t cur_top;
    uint8_t cur_bot;
    uint8_t mid_y;
    uint8_t cur_lx;
    uint8_t cur_rx;
    uint8_t mid_x;

    if (im_state.in_room == 0u) {
        if ((im_state.elev_dir & 0x80u) == 0u) {
            if (im_state.corr_row[0] != 0x0bu) {
                uint16_t rx = im_agent_right();
                if (rx >= 0x00c7u && rx < 0x0100u) {
                    im_agent_sub_x((uint8_t)(rx - 0xc7u));
                }
            }
        } else {
            if (im_state.corr_row[1] != 0x0bu) {
                uint16_t lx = im_agent_left();
                if (lx < 0x00a8u) {
                    im_agent_add_x((uint8_t)(0xa8u - lx));
                }
            }
        }
        return;
    }

    cur_top = im_agent_top();
    cur_bot = (uint8_t)(im_agent_bottom() - 2u);
    mid_y = (uint8_t)(cur_top + (uint8_t)((uint8_t)(cur_bot - cur_top) >> 1));
    cur_lx = (uint8_t)(im_agent_left() >> 1);
    cur_rx = (uint8_t)(im_agent_right() >> 1);
    mid_x = (uint8_t)(cur_lx + (uint8_t)((uint8_t)(cur_rx - cur_lx) >> 1));

    /* 1. Rightward sweep ($896A..$89B2) */
    if (cur_rx >= prev_rx &&
        im_sweep_probe(&prev_rx, (uint8_t)(cur_rx - prev_rx), 4u, 0u, 0u, mid_y) != 0u) {
        uint8_t back = (uint8_t)(cur_rx - (uint8_t)((prev_rx & 0xfcu) - 1u));
        im_agent_sub_x((uint8_t)(back << 1));
        mid_x = (uint8_t)(mid_x - back);
    }

    /* 2. Leftward sweep ($89B3..$89FC) */
    if (prev_lx >= cur_lx &&
        im_sweep_probe(&prev_lx, (uint8_t)(prev_lx - cur_lx), 4u, 1u, 0u, mid_y) != 0u) {
        uint8_t fwd = (uint8_t)((uint8_t)((prev_lx & 0xfcu) + 4u) - cur_lx);
        im_agent_add_x((uint8_t)((uint8_t)(fwd << 1) + 1u));
        mid_x = (uint8_t)(mid_x + fwd);
    }

    /* 3. Upward ceiling sweep ($89FD..$8A56) */
    if (prev_top >= cur_top &&
        im_sweep_probe(&prev_top, (uint8_t)(prev_top - cur_top), 8u, 1u, 1u, mid_x) != 0u) {
        uint8_t push = (uint8_t)((uint8_t)(((uint8_t)(prev_top + 6u) & 0xf8u) + 2u) - cur_top);
        cur_bot = (uint8_t)(cur_bot + push);
        im_agent_add_y(push);
    }

    /* 4. Downward floor sweep ($8A57..$8AA7) */
    if (cur_bot >= prev_bot &&
        im_sweep_probe(&prev_bot, (uint8_t)(cur_bot - prev_bot), 8u, 0u, 1u, mid_x) != 0u) {
        uint8_t floor_y = (uint8_t)(((uint8_t)(prev_bot - 10u) | 7u) + 2u);
        im_agent_sub_y((uint8_t)(cur_bot - floor_y));
    }
}

/* Signed 8-bit X delta applied to one agent sprite slot (0..2). */
static void im_agent_shift_slot_x(uint8_t slot, uint8_t bit, uint8_t dx)
{
    uint8_t cur;
    if (slot >= 3u) return;
    cur = im_state.agent_x_lo[slot];
    if ((dx & 0x80u) != 0u) {
        uint8_t mag = (uint8_t)(0u - dx);
        if (cur < mag) {
            im_state.agent_x_msb ^= bit;
        }
        im_state.agent_x_lo[slot] = (uint8_t)(cur - mag);
    } else {
        uint8_t nxt = (uint8_t)(cur + dx);
        if (nxt < cur) {
            im_state.agent_x_msb ^= bit;
        }
        im_state.agent_x_lo[slot] = nxt;
    }
}

/* $8857..$88F6: Apply running horizontal velocity or somersault jump arc. */
static void im_agent_apply_motion(void)
{
    if (im_state.agent_pose < 0x10u) {
        uint8_t vx = im_state.agent_vx;
        if (vx != 0u) {
            if ((vx & 0x80u) != 0u) {
                im_agent_sub_x((uint8_t)(0u - vx));
            } else {
                im_agent_add_x(vx);
            }
        }
        return;
    }

    {
        uint8_t idx = (uint8_t)(im_state.agent_pose - 0x10u);
        uint8_t dx3;
        uint8_t dx12;
        if (idx >= 12u) return;
        dx3 = im_jump_dx3[idx];
        dx12 = im_jump_dx12[idx];

        im_state.agent_y[0] = (uint8_t)(im_state.agent_y[0] + im_jump_dy1[idx]);
        im_state.agent_y[1] = (uint8_t)(im_state.agent_y[1] + im_jump_dy2[idx]);
        im_state.agent_y[2] = (uint8_t)(im_state.agent_y[2] + im_jump_dy3[idx]);

        if ((im_state.elev_dir & 0x80u) != 0u) {
            dx3 = (uint8_t)(0u - dx3);
            dx12 = (uint8_t)(0u - dx12);
        }

        im_agent_shift_slot_x(2u, 0x08u, dx3);
        im_agent_shift_slot_x(0u, 0x02u, dx12);
        im_agent_shift_slot_x(1u, 0x04u, dx12);
        im_agent_sync_pos();
        im_state.footstep_sfx = 0u;
    }
}

/* Existing adapters reserve request zero for silence. Cue events carry
 * the original zero-based ESS phrase number, including on retrigger. */
static inline void im_request_speech(uint8_t phrase)
{
    im_state.speech_req = (uint8_t)(phrase + 1u);
    EB_HW_AUDIO_PLAY(IM_SPEECH_LANE, phrase, EB_AUDIO_ONCE);
}

/* $8B6C..$8C45: Check doorway thresholds for entering/exiting rooms. */
static uint8_t im_check_doorways(uint8_t raster)
{
    if ((im_state.elev_dir & 0x80u) == 0u) {
        /* Facing right: check right edge >= 0x164 ($B2 * 2) */
        if ((uint8_t)(im_agent_right() >> 1) < 0xb2u) {
            return 0u;
        }
        if (im_state.in_room == 0u) {
            uint8_t gidx = (uint8_t)(im_room_grid_index() + 1u);
            uint8_t rid = im_room_grid[gidx];
            im_build_room(rid, 0u);
            im_room_curtain_finish();
            im_state.jump_state = 0xffu;
            if (rid != 0x11u && rid != 0x1bu && rid != 0x14u && rid != 0x07u &&
                im_state.hours_elapsed != 0u) {
                im_state.hours_elapsed = 0u;
                im_request_speech(1u); /* "Destroy him, my robots!" */
            }
            return 1u;
        }
        /* Exiting right door of a room back to elevator */
        im_state.elev_x = (uint8_t)(im_state.elev_x + 0x10u);
        im_state.exit_side = 1u;
        im_state.agent_x_msb = 0x00u;
        im_state.agent_x_lo[0] = 0x08u;
        im_state.agent_x_lo[1] = 0x08u;
        im_state.agent_x_lo[2] = 0x08u;
    } else {
        /* Facing left: check left edge < 0x10 ($08 * 2) */
        if ((uint8_t)(im_agent_left() >> 1) >= 0x08u) {
            return 0u;
        }
        if (im_state.in_room == 0u) {
            uint8_t gidx = im_room_grid_index();
            uint8_t rid = im_room_grid[gidx];
            im_state.elev_x = (uint8_t)(im_state.elev_x - 0x10u);
            im_build_room(rid, 1u);
            im_room_curtain_finish();
            im_state.jump_state = 0xffu;
            return 1u;
        }
        /* Exiting left door of a room back to elevator */
        im_state.exit_side = 0u;
        im_state.agent_x_msb = 0x0eu;
        im_state.agent_x_lo[0] = 0x51u;
        im_state.agent_x_lo[1] = 0x51u;
        im_state.agent_x_lo[2] = 0x51u;
    }

    /* Common room-to-elevator transition ($8C03..$8C42) */
    {
        uint8_t b2 = (uint8_t)(im_room_grid_index() + im_state.entry_side);
        im_mark_minimap_room(im_state.exit_side);
        if (im_state.exit_side != im_state.entry_side) {
            uint8_t r = im_room_grid[b2];
            if (r >= 0x08u && r < 0x10u) {
                if (((r & 1u) ^ im_state.entry_side) != 0u) {
                    im_state.elev_y = (uint8_t)(im_state.elev_y - 4u);
                } else {
                    im_state.elev_y = (uint8_t)(im_state.elev_y + 4u);
                }
            }
        }
        im_return_to_elevator(raster);
        im_room_curtain_finish();
        im_agent_sync_sprites();
        return 1u;
    }
}

/* $A0F5..$A193: Reset all lifting platforms in the current room back to their
 * starting stop positions and redraw them onto target_scr. */
static void im_reset_room_lifts(uint8_t *target_scr)
{
    const uint8_t *src = im_lift_reset_data;
    uint8_t i;

    im_heap_p = im_room_heap + im_state.lift_desc_off;
    im_draw_all_lifts(target_scr, 1u);

    for (i = 0u; i < 29u; ++i) {
        uint16_t dst_off = im_lift_reset_offsets[i];
        uint8_t prev = 0u;
        uint8_t *dst = im_room_heap + dst_off;
        uint8_t match = (uint8_t)(dst_off == im_state.lift_desc_off);
        for (;;) {
            uint8_t b = *src++;
            if (match) {
                *dst++ = b;
            }
            if (b == 0xffu && prev == 0xffu) break;
            prev = b;
        }
        if (match) break;
    }

    im_heap_p = im_room_heap + im_state.lift_desc_off;
    im_draw_all_lifts(target_scr, 0u);
}

/* $95DA..$9707: Handle agent death (10-min penalty + reset room entities & agent
 * back to the entry doorway). */
void im_agent_respawn(void)
{
    const uint8_t *ep;

    if (im_state.timeout == 0xffu) {
        return; /* Game over (6:00 reached) */
    }
    if (im_state.in_room == 0u) {
        im_state.timeout = 0u;
        return;
    }
    if (im_state.timeout == 0x02u && im_state.death_timer == 0u) {
        im_request_speech(7u); /* Falling scream */
    }
    if (im_state.lift_anim_dir != 0u) {
        uint16_t loff = im_rowcol_off(im_state.lift_anim_row, im_state.lift_anim_col);
        im_draw_lift_stack(im_screen, loff, im_state.lift_anim_cnt, 1u);
        if (im_state.lift_anim_phase != 0u) {
            uint16_t aoff = (im_state.lift_anim_dir == 1u)
                ? (uint16_t)(loff - IM_SCREEN_STRIDE)
                : (uint16_t)(loff + IM_SCREEN_STRIDE);
            im_draw_lift_stack(im_screen, aoff, im_state.lift_anim_cnt, 1u);
        }
        im_state.lift_anim_dir = 0u;
        im_state.invuln = 0u;
    }
    im_reset_room_lifts(im_screen);

    /* Re-locate entry coords, robots, and orb in the current room descriptor */
    im_heap_p = im_room_heap + im_room_ptrs[im_state.room_mode & 0x1fu] + 4u;
    while (im_heap_next() != 0xffu) {} /* skip platforms */
    while (im_heap_next() != 0xffu) {} /* skip doors */
    ep = im_heap_p;
    im_heap_p += 6u;

    /* Reset robots ($A68B) and orb ($A714), then agent ($ABDB) */
    im_load_room_robots_and_orb(1u);
    im_load_agent_entry(ep, im_state.entry_side, 0u);

    im_state.jump_state = 0xffu;
    im_state.agent_pose = 0x0eu;
    im_state.fall_timer = 0u;
    im_state.fall_wall_hit = 0u;
    im_state.search_idx = 0xffu;
    im_state.search_popup = 0u;
    im_state.simon_req = 0u;
    im_state.simon_state = 0u;
    im_state.simon_freq = 0u;
    im_sprite_defaults();
    im_agent_sync_sprites();
    im_state.timeout = 0u;
    im_state.fire_action = 0u;
    im_state.fire_held = 1u;
    im_clock_add_minutes(0x10u);
    im_sprites.enabled |= 0x0eu;
}

/* $8609..$8726: Main per-frame agent movement, falling, running, somersault,
 * tile collision, and doorway transitions. */
void im_agent_step(uint8_t joy_mask, uint8_t raster)
{
    if (im_state.timeout != 0u) {
        im_agent_respawn();
        return;
    }

    /* Falling path ($861B..$86ED) */
    if (im_state.fall_timer != 0u) {
        uint8_t dy = (uint8_t)((im_state.fall_timer >> 3) + 2u);
        im_state.footstep_sfx = 0u;
        if (dy >= 9u) dy = 8u;
        im_agent_add_y(dy);

        if (im_state.fall_wall_hit == 0u) {
            uint8_t fy;
            uint16_t lx;
            uint8_t tile = 0u;
            if ((im_state.elev_dir & 0x80u) == 0u) {
                im_agent_add_x(1u);
            } else {
                im_agent_sub_x(1u);
            }
            fy = (uint8_t)(im_agent_bottom() - 2u);
            lx = im_agent_left();
            if (lx < 0x0018u || (im_tile_solid(lx, fy, &tile, 0) != 0u &&
                                 (tile == 0x47u || tile == 0x48u))) {
                uint8_t push = (uint8_t)(((uint8_t)(lx & 0xf8u) + 8u) - (uint8_t)lx);
                im_agent_add_x(push);
                im_state.fall_wall_hit = 1u;
            } else {
                uint16_t rx = im_agent_right();
                if (im_tile_solid(rx, fy, &tile, 0) != 0u &&
                    (tile == 0x47u || tile == 0x48u)) {
                    uint8_t push = (uint8_t)((rx & 7u) + 1u);
                    im_agent_sub_x(push);
                    im_state.fall_wall_hit = 1u;
                }
            }
        }

        im_agent_check_floor();
        if (im_state.fall_timer != 0u) {
            im_agent_sync_pos();
            if (im_agent_top() >= 0xf6u || im_sprites.y[1] >= 0xf6u) {
                im_state.timeout = 0x02u;
                im_state.fall_timer = 0u;
            }
            return;
        }
        /* Landed on a platform: snap bottom to platform top ($86AC..$86C4) */
        {
            uint8_t bot = im_agent_bottom();
            uint8_t snap = (uint8_t)(((uint8_t)(bot - 2u) & 0xf8u) | 0x03u);
            im_agent_sub_y((uint8_t)(bot - snap));
        }
        return;
    }

    /* Ground / somersault path ($86EE..$8726) */
    if (im_state.in_room == 0u || im_state.robot_plasma == 0u) {
        uint8_t pose = im_state.agent_pose;
        if (pose == 0x00u || pose == 0x07u || pose == 0x10u) {
            im_state.footstep_sfx = 1u;
        } else if (pose == 0x0eu || pose == 0x0au || pose == 0x03u) {
            im_state.footstep_sfx = 0u;
        }
    }
    if (im_state.tick_aux < im_state.speed_val) {
        return;
    }
    im_state.tick_aux = 0u;

    {
        uint8_t prev_top = im_agent_top();
        uint8_t prev_bot = (uint8_t)(im_agent_bottom() - 2u);
        uint8_t prev_lx = (uint8_t)(im_agent_left() >> 1);
        uint8_t prev_rx = (uint8_t)(im_agent_right() >> 1);

        /* $87EB: Read left/right input when not somersaulting */
        if (im_state.agent_pose < 0x10u) {
            uint8_t lr = (uint8_t)(joy_mask & (IM_JOY_LEFT | IM_JOY_RIGHT));
            if (lr == 0u || lr == (IM_JOY_LEFT | IM_JOY_RIGHT)) {
                im_state.agent_pose = 0x0eu;
                im_state.agent_vx = 0u;
            } else if ((lr & IM_JOY_RIGHT) != 0u) {
                im_state.elev_dir = 0x01u;
                im_state.agent_vx = 0x05u;
            } else {
                im_state.elev_dir = 0x80u;
                im_state.agent_vx = 0xfbu;
            }
        }

        /* $8857: Apply horizontal velocity or somersault delta */
        im_agent_apply_motion();

        /* $8815: Advance pose / start or finish somersault */
        if (im_state.agent_pose < 0x10u) {
            if (im_state.fire_action != 0u) {
                im_state.fire_action = 0u;
                im_state.agent_pose = 0x1bu;
                im_state.footstep_sfx = 0u;
            } else if (im_state.agent_pose == 0x0eu) {
                if (im_state.agent_vx != 0u) {
                    im_state.agent_pose = 0x0du;
                }
            } else {
                if (im_state.agent_pose == 0u) {
                    im_state.agent_pose = 0x0du;
                } else {
                    im_state.agent_pose = (uint8_t)(im_state.agent_pose - 1u);
                }
            }
        } else {
            im_state.agent_pose = (uint8_t)(im_state.agent_pose - 1u);
            if (im_state.agent_pose < 0x10u) {
                uint8_t lr = (uint8_t)(joy_mask & (IM_JOY_LEFT | IM_JOY_RIGHT));
                im_state.agent_pose = (lr != 0u) ? 0x0du : 0x0eu;
            }
        }

        /* $88F7: Swept tile collision */
        im_agent_collide_tiles(prev_lx, prev_rx, prev_top, prev_bot);

        /* $8B6C: Doorway room entry / exit */
        if (im_check_doorways(raster) != 0u) {
            return;
        }

        /* $8E5F: Elevator cab sprite X tracking */
        if (im_state.in_room == 0u) {
            im_sprites.x_msb &= 0xfeu;
            if ((im_state.agent_x_msb & 0x02u) != 0u || im_state.agent_x_lo[0] >= 0xacu) {
                im_sprites.x_lo[0] = 0xcau;
            } else {
                im_sprites.x_lo[0] = 0xa0u;
            }
        }

        /* $8727: Sync logical sprites */
        im_agent_sync_sprites();
    }
}

/* $AC81..$AE1B: Move a lift shaft up/down to its next stop when the standing
 * agent presses Up or Down on a lift platform. */
uint8_t im_lift_step(uint8_t joy_mask)
{
    uint8_t arow;
    uint8_t acol;
    uint8_t *p;

    if (im_state.in_room == 0u || im_state.agent_pose != 0x0eu) {
        return 0u;
    }
    arow = (uint8_t)((uint8_t)(im_agent_bottom() - 0x32u) >> 3);
    acol = (uint8_t)((uint8_t)((uint8_t)(im_agent_left() >> 1) - 0x0bu) >> 2);

    p = im_room_heap + im_state.lift_desc_off;
    while ((*p & 0x80u) == 0u) {
        uint8_t lrow = p[0];
        uint8_t lcol = p[1];
        uint8_t lcnt = p[2];
        uint8_t k;
        uint8_t match = 0u;
        uint8_t r = lrow;
        for (k = 0u; k <= lcnt; ++k) {
            if (r == arow) {
                match = 1u;
                break;
            }
            r = (uint8_t)(r - 6u);
        }
        if (match != 0u && acol >= lcol && acol <= (uint8_t)(lcol + 1u)) {
            uint8_t stop_idx = p[3];
            uint8_t up = (uint8_t)((joy_mask & IM_JOY_UP) != 0u);
            uint8_t dn = (uint8_t)((joy_mask & IM_JOY_DOWN) != 0u);
            uint8_t delta;
            if (!up && !dn) {
                im_state.lift_debounce = 0u;
                im_state.invuln = 0u;
                return 0u;
            }
            if (im_state.lift_debounce != 0u) return 0u;
            im_state.lift_debounce = 1u;
            if (up) {
                delta = p[4u + stop_idx];
                if ((delta & 0x80u) != 0u) {
                    im_state.lift_debounce = 0u;
                    return 0u;
                }
                p[3] = (uint8_t)(stop_idx + 1u);
                p[0] = (uint8_t)(lrow - delta);
                im_state.lift_anim_dir = 1u;
            } else {
                if (stop_idx == 0u) return 0u;
                --stop_idx;
                delta = p[4u + stop_idx];
                p[3] = stop_idx;
                p[0] = (uint8_t)(lrow + delta);
                im_state.lift_anim_dir = 2u;
                im_state.invuln = 0xffu;
            }
            im_state.lift_anim_row = lrow;
            im_state.lift_anim_col = lcol;
            im_state.lift_anim_cnt = lcnt;
            im_state.lift_anim_rem = delta;
            im_state.lift_anim_phase = 0u;
            im_lift_anim_tick();
            return 1u;
        }
        p += 2u;
        while ((*p & 0x80u) == 0u) {
            ++p;
        }
        ++p;
    }
    return 0u;
}

void im_compose_puzzle_piece(uint8_t piece_id, uint8_t *out);

/* $9BBB..$9C39: Save (restore=0) or restore (restore=1) the 8x4 tiles & colors
 * behind the search popup using im_pair_used[0..63] ($C100..$C13F). */
static void im_search_box_io(uint8_t restore)
{
    uint16_t off;
    uint8_t *sp;
    uint8_t *cp;
    uint8_t *bs = im_pair_used;
    uint8_t *bc = im_pair_used + 32u;
    uint8_t r;

    if (restore == 0u) {
        uint8_t col = (uint8_t)(im_agent_left() >> 3);
        uint8_t by = im_agent_bottom();
        uint8_t row = (by >= 0x60u) ? (uint8_t)((uint8_t)(by - 0x60u) >> 3) : 0u;
        if (col >= 31u) col = (uint8_t)(col - 13u);
        col = (uint8_t)(col + 1u);
        if (row > 21u) row = 21u;
        im_state.search_box_off = im_rowcol_off(row, col);
    }
    off = im_state.search_box_off;
    sp = im_screen + off;
    cp = im_color + off;
    for (r = 0u; r < 4u; ++r) {
        uint8_t c = 8u;
        while (c > 0u) {
            if (restore != 0u) {
                *sp = *bs;
                *cp = *bc;
            } else {
                *bs = *sp;
                *bc = *cp;
            }
            ++sp;
            ++cp;
            ++bs;
            ++bc;
            --c;
        }
        sp += 32u;
        cp += 32u;
    }
}

/* $9B96..$9BBA: Stamp 8x4 search popup template (0=item, 32=NOTHING, 64=SEARCHING). */
static void im_search_draw_box(uint8_t tpl_off)
{
    uint16_t off = im_state.search_box_off;
    uint8_t *sp = im_screen + off;
    uint8_t *cp = im_color + off;
    const uint8_t *t = im_search_box_tpl + tpl_off;
    uint8_t r;
    for (r = 0u; r < 4u; ++r) {
        uint8_t c = 8u;
        while (c > 0u) {
            --c;
            sp[c] = *t++;
            cp[c] = 0x01u;
        }
        sp += IM_SCREEN_STRIDE;
        cp += IM_SCREEN_STRIDE;
    }
}

/* Copy 144 bytes into im_simon_buf with optional XOR inversion (0 or $FF). */
static void im_load_simon144(const uint8_t *src, uint8_t xmask)
{
    uint8_t i;
    for (i = 0u; i < 144u; ++i) {
        im_simon_buf[i] = (uint8_t)(src[i] ^ xmask);
    }
}

/* $9869..$98EE: Render shrinking black progress bar for remaining ticks rem (0..255). */
static void im_search_draw_bar(uint8_t rem)
{
    static const uint8_t bar_mask[4] = { 0xffu, 0x3fu, 0x0fu, 0x03u };
    uint8_t units = (uint8_t)(rem >> 3);
    uint8_t full = (uint8_t)(units >> 2);
    uint8_t part = (uint8_t)(units & 0x03u);
    uint8_t *p = im_simon_buf + 0x45u;
    uint8_t t;
    for (t = 0u; t < 8u; ++t) {
        uint8_t v = (t < full) ? 0x00u : (t == full) ? bar_mask[part] : 0xffu;
        p[0] = v;
        p[1] = v;
        p[2] = v;
        p += 8u;
    }
}

/* Close any open search popup, restore tiles/pose, and erase furniture if completed. */
static void im_search_close(void)
{
    if (im_state.search_popup != 0u) {
        im_search_box_io(1u);
        if (im_state.search_popup == 2u && im_state.search_idx != 0xffu) {
            uint8_t idx = im_state.search_idx;
            uint8_t *hp = im_room_heap + im_state.furn_desc_off;
            uint8_t seen = 0u;
            im_room_furn[idx + 5u] = 0xf0u;
            while ((*hp & 0x80u) == 0u) {
                uint8_t fid = hp[2];
                if (fid != 0x18u && fid != 0x19u) {
                    if (seen == idx) {
                        hp[3] = 0xf0u;
                        (void)im_stamp_furniture(im_screen, hp[0], hp[1], fid, 1u, 0u);
                        break;
                    }
                    seen = (uint8_t)(seen + 6u);
                }
                hp += 4u;
            }
        }
        im_state.search_popup = 0u;
    }
    if (im_state.agent_pose == 0x0fu) {
        im_state.agent_pose = 0x0eu;
        im_agent_sync_sprites();
    }
    im_state.search_idx = 0xffu;
}

/* $A73D..$A770: Blinking multicolor lights in Simon-Says keyboard rooms ($11/$1B). */
static void im_simon_ambient_tick(uint8_t raster)
{
    uint8_t f = (uint8_t)(im_state.frame & 0x0fu);
    if (f == 0u) {
        im_state.spr_shared_col = (uint8_t)(im_prng(raster) & 0x0fu);
        im_state.spr_mc2_color = (uint8_t)(im_prng(raster) & 0x0fu);
        im_color[0x0381u] = (uint8_t)((im_prng(raster) & 0x07u) | 0x08u);
        im_color[0x0385u] = (uint8_t)((im_prng(raster) & 0x07u) | 0x08u);
    } else if (f == 8u) {
        im_color[0x0382u] = (uint8_t)((im_prng(raster) & 0x07u) | 0x08u);
        im_color[0x0386u] = (uint8_t)((im_prng(raster) & 0x07u) | 0x08u);
    }
}

/* $AA10..$AA3F: Fill the 8x4 Simon-Says checkerboard with alternating 0/1 colors. */
static void im_simon_fill_board(uint8_t c0)
{
    uint8_t *cp = im_color + 0x00a4u;
    uint8_t br;
    for (br = 0u; br < 4u; ++br) {
        uint8_t sub;
        for (sub = 0u; sub < 3u; ++sub) {
            uint8_t col = c0;
            uint8_t i;
            for (i = 0u; i < 32u; ++i) {
                cp[i] = col;
                if ((i & 3u) == 3u) col ^= 0x01u;
            }
            cp += IM_SCREEN_STRIDE;
        }
        c0 ^= 0x01u;
    }
}

/* $A8DE..$A920: Highlight active Simon-Says cell (0..31) in light green ($0D). */
static void im_simon_light_cell(uint8_t cell)
{
    uint8_t row = (uint8_t)(cell >> 3);
    uint8_t *cp = im_color + 0x00a4u + (uint16_t)((cell & 0x07u) << 2);
    uint8_t r;
    while (row > 0u) {
        cp += 120u;
        --row;
    }
    for (r = 0u; r < 3u; ++r) {
        cp[0] = 0x0du;
        cp[1] = 0x0du;
        cp[2] = 0x0du;
        cp[3] = 0x0du;
        cp += IM_SCREEN_STRIDE;
    }
}

/* $A950..$A9F7: Flash sprite 0 over cell (0..31) and start 32-frame 3-voice chime. */
static void im_simon_start_note(uint8_t cell, uint8_t pitch)
{
    uint16_t sx = (uint16_t)(((uint16_t)(cell & 0x07u) << 5) + 0x003cu);
    uint8_t sy = (uint8_t)((uint8_t)((cell >> 3) * 24u) + 0x53u);
    uint16_t freq = im_simon_scale[pitch & 0x07u];
    if ((pitch & 0x08u) == 0u) {
        freq >>= 1;
    }
    im_spr_set_x(0u, sx);
    im_sprites.y[0] = sy;
    im_sprites.color[0] = im_simon_note_col[pitch & 0x07u];
    im_sprites.enabled |= 0x01u;
    im_state.simon_freq = freq;
    im_state.simon_timer = 32u;
}

/* $3E08..$3E59: Move hand cursor (sprite 4) inside [min_x..max_x, min_y..max_y]. */
static void im_move_cursor(uint8_t joy_mask, uint8_t min_x, uint8_t max_x, uint8_t min_y, uint8_t max_y)
{
    uint16_t hx = (uint16_t)(im_spr_get_x(4u) >> 1);
    uint8_t y = im_sprites.y[4];
    if ((joy_mask & IM_JOY_UP) != 0u && y > min_y) --y;
    if ((joy_mask & IM_JOY_DOWN) != 0u && y < max_y) ++y;
    if ((joy_mask & IM_JOY_LEFT) != 0u && hx > min_x) --hx;
    if ((joy_mask & IM_JOY_RIGHT) != 0u && hx < max_x) ++hx;
    im_spr_set_x(4u, (uint16_t)(hx << 1));
    im_sprites.y[4] = y;
}

/* $A771..$A7D1: Start interactive Simon-Says keyboard puzzle (reuses im_pair_used[64..111]). */
static void im_simon_open(uint8_t raster)
{
    uint8_t i;
    im_state.agent_pose = 0x0fu;
    im_agent_sync_sprites();
    im_state.simon_level = (im_state.room_mode == 0x11u) ? im_state.cursor_col_init : im_state.cursor_row_init;
    for (i = 0u; i < 8u; ++i) {
        im_pair_used[96u + i] = i;
        im_pair_used[104u + i] = (uint8_t)(i + 9u);
    }
    for (i = 0u; i < 32u; ++i) {
        uint8_t pick;
        uint8_t tmp;
        do {
            pick = (uint8_t)(im_prng(raster) & 0x0fu);
        } while (pick == 15u);
        tmp = im_pair_used[96u + pick];
        im_pair_used[96u + pick] = im_pair_used[96u];
        im_pair_used[96u] = tmp;
    }
    for (i = 0u; i < 32u; ++i) {
        im_pair_used[64u + i] = 0xffu;
    }
    im_simon_fill_board(1u);
    im_state.simon_state = 1u;
    im_state.simon_step_idx = im_state.simon_level;
    im_state.simon_timer = 0u;
    im_state.simon_match = 0xffu;
    im_state.simon_prev_note = 0u;
    im_state.simon_freq = 0u;
    im_state.fire_held = 1u;
}

static void im_simon_close(void)
{
    im_sprites.enabled &= 0xeeu; /* hide cursor (4) & flash square (0) */
    im_state.simon_state = 0u;
    im_state.simon_req = 0u;
    im_state.simon_freq = 0u;
    im_state.agent_pose = 0x0eu;
    im_agent_sync_sprites();
}

/* $A771..$AA3F: Per-frame (60 Hz) interactive Simon-Says keyboard step. */
static void im_simon_step(uint8_t joy_mask, uint8_t raster)
{
    if (im_state.simon_state == 0u) {
        im_simon_open(raster);
    }
    if (im_state.simon_state == 1u) {
        if (im_state.simon_timer == 0u) {
            uint8_t cell;
            uint8_t pitch = im_pair_used[96u + im_state.simon_step_idx];
            do {
                cell = (uint8_t)(im_prng(raster) & 0x1fu);
            } while (im_pair_used[64u + cell] != 0xffu);
            im_pair_used[64u + cell] = pitch;
            im_simon_light_cell(cell);
            im_simon_start_note(cell, pitch);
        } else {
            im_state.simon_timer = (uint8_t)(im_state.simon_timer - 1u);
            if (im_state.simon_timer == 1u) {
                im_state.simon_freq = 0u;
            } else if (im_state.simon_timer == 0u) {
                im_sprites.enabled &= 0xfeu;
                if (im_state.simon_step_idx > 0u) {
                    im_state.simon_step_idx = (uint8_t)(im_state.simon_step_idx - 1u);
                } else {
                    im_spr_set_x(4u, 0x009eu);
                    im_sprites.y[4] = 0x6du;
                    im_sprites.enabled = (uint8_t)((im_sprites.enabled & 0xfeu) | 0x10u);
                    im_state.simon_match = 0xffu;
                    im_state.simon_state = 2u;
                }
            }
        }
    } else if (im_state.simon_state == 2u) {
        im_move_cursor(joy_mask, 0x1du, 0x9au, 0x53u, 0xb6u);
        if ((joy_mask & IM_JOY_FIRE) == 0u) {
            im_state.fire_held = 0u;
        } else if (im_state.fire_held == 0u) {
            uint8_t cx = (uint8_t)(((uint8_t)((im_spr_get_x(4u) >> 1) + 1u - 0x1du)) >> 4);
            uint8_t cy = (uint8_t)((uint8_t)(im_sprites.y[4] + 1u) - 0x53u);
            uint8_t row;
            im_state.fire_held = 1u;
            if (cy >= 0x5eu) {
                /* Clicked bottom bar -> exit keyboard */
                im_simon_fill_board(1u);
                im_simon_close();
                return;
            }
            row = (cy < 0x16u) ? 0u : (cy < 0x2eu) ? 1u : (cy < 0x46u) ? 2u : 3u;
            if (cx < 8u) {
                uint8_t cell = (uint8_t)((uint8_t)(row << 3) + cx);
                uint8_t pitch = im_pair_used[64u + cell];
                if (pitch != 0xffu) {
                    im_simon_start_note(cell, pitch);
                    im_state.simon_match = (uint8_t)(im_state.simon_match + 1u);
                    if (im_state.simon_match == 0u || pitch > im_state.simon_prev_note) {
                        im_state.simon_prev_note = pitch;
                    } else {
                        im_state.simon_match = 0u;
                        im_state.simon_prev_note = pitch;
                    }
                    im_state.simon_state = 3u;
                }
            }
        }
    } else if (im_state.simon_state == 3u) {
        im_move_cursor(joy_mask, 0x1du, 0x9au, 0x53u, 0xb6u);
        if (im_state.simon_timer > 0u) {
            im_state.simon_timer = (uint8_t)(im_state.simon_timer - 1u);
            if (im_state.simon_timer == 1u) {
                im_state.simon_freq = 0u;
            }
        }
        if (im_state.simon_timer == 0u) {
            im_sprites.enabled &= 0xfeu;
            if (im_state.simon_match == im_state.simon_level) {
                /* Round solved! Award alternating Lift / Snooze code ($A86C..$A880). */
                uint16_t slot = ((im_state.simon_level & 1u) == 0u) ? 0x0133u : 0x0126u;
                im_state.codes_found = (uint8_t)(im_state.codes_found + 1u);
                if (im_pocket_screen[slot] < 0x89u) {
                    im_pocket_screen[slot] = (uint8_t)(im_pocket_screen[slot] + 1u);
                }
                im_state.simon_step_idx = 24u;
                im_state.simon_timer = 0u;
                im_state.simon_state = 4u;
            } else {
                im_state.simon_state = 2u;
            }
        }
    } else if (im_state.simon_state == 4u) {
        if (im_state.simon_timer > 0u) {
            im_state.simon_timer = (uint8_t)(im_state.simon_timer - 1u);
        } else if (im_state.simon_step_idx > 0u) {
            im_state.simon_step_idx = (uint8_t)(im_state.simon_step_idx - 1u);
            im_simon_fill_board((uint8_t)(im_state.simon_step_idx & 1u));
            im_state.simon_timer = 3u;
        } else {
            if (im_state.simon_level < 13u) {
                im_state.simon_level = (uint8_t)(im_state.simon_level + 1u);
            }
            if (im_state.room_mode == 0x11u) {
                im_state.cursor_col_init = im_state.simon_level;
            } else {
                im_state.cursor_row_init = im_state.simon_level;
            }
            im_simon_fill_board(1u);
            im_simon_close();
        }
    }
}

/* $9296 + $97F1..$9C39: Furniture search probe, live SEARCHING popup bar,
 * and found-item / NOTHING HERE reveal. Runs at 60 Hz once active. */
uint8_t im_search_step(uint8_t joy_mask)
{
    uint8_t idx;
    uint8_t *fp;
    uint8_t i;

    if ((joy_mask & IM_JOY_UP) == 0u) {
        im_search_close();
        return 0u;
    }

    if (im_state.search_popup == 2u) {
        return 1u; /* Keep showing found item / NOTHING HERE while Up is held */
    }

    if (im_state.search_idx == 0xffu) {
        uint8_t fy = (uint8_t)(im_agent_bottom() - 4u);
        uint16_t fx = (uint16_t)((uint16_t)((uint8_t)(im_agent_left() >> 1) + 3u) << 1);
        uint8_t tile = IM_BLANK_TILE;
        uint16_t off = 0u;
        uint8_t fi = 0u;
        uint8_t heap_i = 0u;

        im_tile_solid(fx, fy, &tile, &off);
        if (tile == IM_BLANK_TILE) {
            return 0u;
        }
        fp = im_room_furn;
        while (fi < im_state.room_furn_len) {
            uint16_t bl = (uint16_t)(fp[0] | ((uint16_t)fp[1] << 8));
            uint16_t br = (uint16_t)(fp[2] | ((uint16_t)fp[3] << 8));
            if (off >= bl && off <= br) {
                if (fp[4] == 0xffu) {
                    im_state.terminal_req = 1u;
                    return 1u;
                }
                if (fp[5] == 0xf0u) {
                    return 0u; /* already searched */
                }
                if (fp[5] == 0xfbu) {
                    im_state.simon_req = 1u;
                    return 1u;
                }
                if (fp[5] == 0xfeu) {
                    im_state.control_req = 1u;
                    return 1u;
                }
                im_state.search_idx = fi;
                im_state.search_heap_off = heap_i;
                /* Turn agent away from camera & open SEARCHING popup ($9832..$98A0) */
                im_state.agent_pose = 0x0fu;
                im_agent_sync_sprites();
                im_search_box_io(0u);
                for (i = 0u; i < 64u; ++i) {
                    im_simon_buf[i] = im_search_hdr_tiles[i];
                    im_simon_buf[64u + i] = 0xffu;
                }
                im_simon_buf[0x78u] = im_search_hdr_tiles[64u];
                im_simon_buf[0x79u] = im_search_hdr_tiles[65u];
                im_simon_buf[0x7au] = im_search_hdr_tiles[66u];
                im_search_draw_bar(fp[4]);
                im_search_draw_box(64u);
                im_state.search_popup = 1u;
                break;
            }
            fp += 6u;
            fi = (uint8_t)(fi + 6u);
            heap_i = (uint8_t)(heap_i + 4u);
        }
        if (im_state.search_idx == 0xffu) {
            return 0u;
        }
    }

    idx = im_state.search_idx;
    fp = im_room_furn + idx;
    if (fp[4] > 0u) {
        fp[4] = (uint8_t)(fp[4] - 1u);
        if (fp[4] > 0u) {
            if ((fp[4] & 0x07u) == 0u) {
                im_search_draw_bar(fp[4]);
            }
            return 1u;
        }
    }

    /* Search completed ($98F1..$99EE)! Display item / NOTHING HERE while Up is held. */
    {
        uint8_t item = fp[5];
        uint8_t tpl = 0u;
        im_state.search_popup = 2u;
        if (item == IM_ITEM_SNOOZE) {
            im_state.codes_found = (uint8_t)(im_state.codes_found + 1u);
            if (im_pocket_screen[0x0126u] < 0x89u) {
                im_pocket_screen[0x0126u] = (uint8_t)(im_pocket_screen[0x0126u] + 1u);
            }
            im_load_simon144(im_search_snooze_tiles, 0xffu);
        } else if (item == IM_ITEM_LIFT) {
            im_state.codes_found = (uint8_t)(im_state.codes_found + 1u);
            if (im_pocket_screen[0x0133u] < 0x89u) {
                im_pocket_screen[0x0133u] = (uint8_t)(im_pocket_screen[0x0133u] + 1u);
            }
            im_load_simon144(im_search_lift_tiles, 0xffu);
        } else if (item < IM_PIECE_COUNT) {
            uint8_t n = 0u;
            im_state.pieces_found = (uint8_t)(im_state.pieces_found + 1u);
            while (n < 46u && im_found_pieces[n] != 0xffu) {
                ++n;
            }
            im_found_pieces[n] = item;
            im_found_colors[n] = im_state.bg_color;
            im_found_pieces[n + 1u] = 0xffu;
            im_compose_puzzle_piece(item, im_simon_buf);
            im_load_simon144(im_simon_buf, 0xffu);
        } else {
            im_load_simon144(im_search_nothing_tiles, 0x00u);
            tpl = 32u;
        }
        im_search_draw_box(tpl);
    }
    return 1u;
}

/* $7249..$7291: Complete per-frame in-room loop step. */
void im_room_step(uint8_t joy_mask, uint8_t raster)
{
    if (im_state.lift_anim_dir != 0u) {
        im_lift_anim_tick();
        return;
    }
    if (im_state.fall_timer == 0u && im_state.agent_pose < 0x10u) {
        if ((joy_mask & IM_JOY_UP) != 0u && im_state.agent_pose == 0x0eu) {
            if (im_search_step(joy_mask) != 0u) {
                im_lift_step(joy_mask);
                if (im_state.in_room != 0u && im_state.fall_timer == 0u) {
                    im_agent_check_floor();
                }
                return;
            }
        } else {
            im_search_close();
        }

        if ((joy_mask & IM_JOY_FIRE) != 0u) {
            if (im_state.fire_held == 0u) {
                im_state.fire_held = 1u;
                im_state.fire_action = (uint8_t)(im_state.fire_action + 1u);
            }
        } else {
            im_state.fire_held = 0u;
        }
    }
    im_agent_step(joy_mask, raster);
    im_lift_step(joy_mask);
    if (im_state.in_room != 0u && im_state.fall_timer == 0u) {
        im_agent_check_floor();
    }
}

/* $8ECA..$9289: Execute one 60 Hz frame of the robot AI bytecode VM for all
 * active robots in the current room (sprites 4..7 + plasma beam sprite 0).
 * Caches active robot state in scalar registers during the VM step for compact
 * 6502 code generation. */
void im_robot_ai_tick(uint8_t raster)
{
    uint8_t r_idx;

    im_state.robot_tick = (uint8_t)(im_state.robot_tick + 1u);
    im_state.robot_turn_sfx = 0u;
    im_state.robot_plasma = 0u;
    im_state.robot_firing = 0u;

    if (im_state.jump_state != 0xffu) {
        if ((im_state.frame & 0x03u) == 0u) {
            im_state.jump_state = (uint8_t)(im_state.jump_state + 1u);
        }
        return;
    }
    if ((im_state.robot_list_end & 0x80u) != 0u) {
        return;
    }

    /* $9207: Pulse robot sprite color every 8 frames */
    if (im_state.agent_dying == 0u) {
        uint8_t col = ((im_state.frame & 0x08u) != 0u) ? im_state.robot_color_a : im_state.robot_color_b;
        uint8_t i;
        for (i = 4u; i < 8u; ++i) {
            im_sprites.color[i] = col;
        }
    }

    r_idx = 0u;
    {
        uint8_t tmp = im_state.robot_list_end;
        while (tmp >= 6u && r_idx < 3u) {
            tmp = (uint8_t)(tmp - 6u);
            ++r_idx;
        }
    }

    for (;;) {
        uint8_t ri = (uint8_t)(r_idx & 3u);
        uint8_t spr = (uint8_t)(4u + ri);
        uint8_t r_pc = im_robots.pc[ri];
        uint8_t r_flags = im_robots.flags[ri];
        uint8_t r_op = im_robots.opcode[ri];
        uint8_t r_tlo = im_robots.tile_lo[ri];
        uint8_t r_thi = im_robots.tile_hi[ri];
        uint8_t r_sub = im_robots.sub_x[ri];
        uint8_t r_img = im_sprites.image[spr];
        uint8_t r_xlo = im_sprites.x_lo[spr];
        uint8_t r_y = im_sprites.y[spr];
        uint8_t r_mask = im_bit_mask[spr];
        uint8_t done_robot = 0u;
        uint8_t guard = 0u;

        while (done_robot == 0u && guard < 32u) {
            ++guard;
            if (r_op == 0xffu) {
                r_op = im_robot_vm[r_pc++];
            }

            if ((r_op & 0x80u) != 0u) {
                if ((r_op & 0x40u) != 0u) {
                    /* $C0..$FF: 6-bit signed relative jump */
                    uint8_t rel = (uint8_t)(r_op & 0x3fu);
                    if ((r_op & 0x20u) != 0u) {
                        rel |= 0xc0u;
                    }
                    r_pc = (uint8_t)(r_pc + rel);
                    r_op = 0xffu;
                } else if ((r_op & 0x20u) != 0u) {
                    /* $A0..$BF: Wait/pause */
                    if ((im_state.robot_tick & 0x03u) == 0u) {
                        r_op = ((r_op & 0x1fu) == 0u) ? 0xffu : (uint8_t)(r_op - 1u);
                    }
                    done_robot = 1u;
                } else if ((r_op & 0x10u) == 0u) {
                    /* $80..$8F: Turn/move toward agent X ($905B..$909F) */
                    uint8_t ax_h = im_spr_x_half(1u);
                    uint8_t rx_h = (uint8_t)((r_xlo >> 1) | ((im_sprites.x_msb & r_mask) ? 0x80u : 0x00u));
                    uint8_t new_op = (uint8_t)(r_op & 0x0fu);
                    uint8_t want_img = 0xc0u;
                    uint8_t turn_op = 0x65u;
                    if (rx_h >= ax_h) {
                        new_op |= 0x20u;
                        want_img = 0xc6u;
                        turn_op = 0x45u;
                    }
                    r_op = (r_img == want_img) ? new_op : turn_op;
                } else if ((r_op & 0x08u) != 0u) {
                    /* $98..$9F: Conditional skip ($8FD7..$9046) */
                    uint8_t skip = 0u;
                    if ((r_op & 0x04u) != 0u) {
                        im_prng(raster);
                        skip = (uint8_t)((im_state.rng_lo & 0x40u) != 0u);
                    } else if ((r_op & 0x02u) == 0u) {
                        skip = (uint8_t)(((r_flags >> 7) & 1u) == (r_op & 1u));
                    } else {
                        uint8_t rx_h = (uint8_t)((r_xlo >> 1) | ((im_sprites.x_msb & r_mask) ? 0x80u : 0x00u));
                        uint8_t ax_h = im_spr_x_half(1u);
                        uint8_t right_of = (uint8_t)(ax_h >= rx_h ? 1u : 0u);
                        uint8_t facing_left = (uint8_t)(r_img >= 0xc3u ? 1u : 0u);
                        uint8_t dy = (r_y >= im_sprites.y[3])
                            ? (uint8_t)(r_y - im_sprites.y[3])
                            : (uint8_t)(im_sprites.y[3] - r_y);
                        uint8_t in_sight = (uint8_t)((right_of ^ facing_left) && (dy < 0x14u) ? 1u : 0u);
                        skip = (uint8_t)((in_sight ^ (r_op & 1u)) != 0u);
                    }
                    if (skip) {
                        ++r_pc;
                    }
                    r_op = 0xffu;
                } else if ((r_op & 0x04u) == 0u) {
                    /* $90..$93: Set speed in low 2 bits of flags */
                    r_flags = (uint8_t)((r_flags & 0xfcu) | (r_op & 0x03u));
                    r_op = 0xffu;
                    done_robot = 1u;
                } else {
                    /* $94..$97: Fire plasma beam ($8F3D..$8FD6) */
                    im_state.robot_firing = (uint8_t)(im_state.robot_firing + 1u);
                    if ((im_state.frame & 0x1fu) == 0u) {
                        --r_op;
                        if (r_op < 0x94u) {
                            r_op = 0xffu;
                            done_robot = 1u;
                        }
                    }
                    if (done_robot == 0u && (im_state.frame & 0x03u) == ri) {
                        if (r_img != 0xc0u && r_img != 0xc6u) {
                            r_op = 0xffu;
                        } else {
                            uint8_t d = (r_img == 0xc0u) ? 0x09u : 0xeau;
                            uint8_t rx_h = (uint8_t)((r_xlo >> 1) | ((im_sprites.x_msb & r_mask) ? 0x80u : 0x00u));
                            uint8_t bx_h = (uint8_t)(rx_h + d);
                            im_state.robot_plasma = (uint8_t)(im_state.robot_plasma + 1u);
                            im_sprites.x_lo[0] = (uint8_t)((bx_h << 1) | (r_xlo & 1u));
                            if ((bx_h & 0x80u) != 0u) {
                                im_sprites.x_msb |= 0x01u;
                            } else {
                                im_sprites.x_msb &= 0xfeu;
                            }
                            im_sprites.y[0] = r_y;
                            im_sprites.image[0] = (uint8_t)((im_prng(raster) & 0x03u) + 0x14u);
                            im_sprites.color[0] = ((im_state.frame & 0x04u) != 0u) ? 0x01u : 0x06u;
                            im_sprites.expand_x |= 0x01u;
                            im_sprites.enabled |= 0x01u;
                            im_sprites.multicolor &= 0xfeu;
                        }
                    }
                    done_robot = 1u;
                }
            } else if ((r_op & 0x40u) != 0u) {
                /* $40..$7F: Turn sprite animation ($90AC..$90F0) */
                im_state.robot_turn_sfx = (uint8_t)(im_state.robot_turn_sfx + 1u);
                if ((im_state.robot_tick & 0x03u) == 0u) {
                    uint8_t turn_right = (uint8_t)((r_op & 0x20u) != 0u);
                    r_op = ((r_op & 0x1fu) == 0u) ? 0xffu : (uint8_t)(r_op - 1u);
                    if (turn_right) {
                        if (r_img == 0xc0u) r_op = 0xffu;
                        else --r_img;
                    } else {
                        if (r_img == 0xc6u) r_op = 0xffu;
                        else ++r_img;
                    }
                }
                done_robot = 1u;
            } else {
                /* $00..$3F: Patrol move along platform ($90F1..$9205) */
                uint8_t spd = (uint8_t)(r_flags & 0x03u);
                uint8_t step_px = 0u;
                uint8_t skip_move = 0u;
                uint8_t go_left = (uint8_t)((r_op & 0x20u) != 0u);

                r_op = ((r_op & 0x1fu) == 0u) ? 0xffu : (uint8_t)(r_op - 1u);
                if (spd == 1u) {
                    if ((im_state.frame & 1u) != 0u) skip_move = 1u;
                    else step_px = 1u;
                } else if (spd >= 2u) {
                    step_px = (uint8_t)(spd - 1u);
                }

                if (skip_move == 0u) {
                    uint16_t tile_off = (uint16_t)(((uint16_t)r_thi << 8) | r_tlo);
                    uint16_t next_off = go_left ? (uint16_t)(tile_off - 1u) : (uint16_t)(tile_off + 1u);
                    uint8_t ahead = (next_off < IM_SCREEN_BYTES) ? im_screen[next_off] : 0u;
                    r_flags &= 0x7fu;
                    if (ahead != 0x45u && ahead != 0x46u) {
                        r_flags |= 0x80u;
                        r_op = 0xffu;
                    } else if (go_left) {
                        if (r_sub < step_px) {
                            --tile_off;
                            r_tlo = (uint8_t)tile_off;
                            r_thi = (uint8_t)(tile_off >> 8);
                            r_sub = (uint8_t)(r_sub - step_px + 8u);
                        } else {
                            r_sub = (uint8_t)(r_sub - step_px);
                        }
                        if (r_xlo < step_px) {
                            im_sprites.x_msb ^= r_mask;
                        }
                        r_xlo = (uint8_t)(r_xlo - step_px);
                    } else {
                        uint8_t nx;
                        r_sub = (uint8_t)(r_sub + step_px);
                        if (r_sub >= 8u) {
                            r_sub = (uint8_t)(r_sub - 8u);
                            ++tile_off;
                            r_tlo = (uint8_t)tile_off;
                            r_thi = (uint8_t)(tile_off >> 8);
                        }
                        nx = (uint8_t)(r_xlo + step_px);
                        if (nx < r_xlo) {
                            im_sprites.x_msb ^= r_mask;
                        }
                        r_xlo = nx;
                    }
                }
                done_robot = 1u;
            }
        }

        im_robots.pc[ri] = r_pc;
        im_robots.flags[ri] = r_flags;
        im_robots.opcode[ri] = r_op;
        im_robots.tile_lo[ri] = r_tlo;
        im_robots.tile_hi[ri] = r_thi;
        im_robots.sub_x[ri] = r_sub;
        im_sprites.image[spr] = r_img;
        im_sprites.x_lo[spr] = r_xlo;

        if (r_idx == 0u) break;
        --r_idx;
    }

    if (im_state.robot_plasma == 0u && (im_state.orb_active & 0x80u) != 0u) {
        im_sprites.enabled &= 0xfeu;
    }
}

/* $92C1..$9481: Execute one 60 Hz frame of the security orb VM (sprite 0)
 * including signed delta moves, agent chasing, vertical wrap, and tile bounce. */
void im_orb_ai_tick(void)
{
    uint8_t guard = 0u;
    if ((im_state.orb_active & 0x80u) != 0u || im_state.jump_state != 0xffu) {
        return;
    }

    if (im_state.orb_wait != 0u) {
        im_state.orb_wait = (uint8_t)(im_state.orb_wait - 1u);
    } else {
        while (guard < 32u) {
            uint8_t pc = im_state.orb_type;
            uint8_t cmd = im_orb_vm[pc];
            uint8_t arg = im_orb_vm[(uint8_t)(pc + 1u)];
            im_state.orb_type = (uint8_t)(pc + 2u);
            ++guard;

            if (cmd == 0u) {
                im_state.orb_wait = arg;
                break;
            } else if (cmd == 1u) {
                /* Signed 4-bit (dx_half, dy) movement ($9324..$935C) */
                uint8_t hx = im_spr_x_half(0u);
                uint8_t dx = (uint8_t)(arg >> 4);
                uint8_t dy = (uint8_t)(arg & 0x0fu);
                if (dx >= 8u) dx |= 0xf0u;
                if (dy >= 8u) dy |= 0xf0u;
                hx = (uint8_t)(hx + dx);
                im_sprites.x_lo[0] = (uint8_t)(hx << 1);
                im_sprites.x_msb = (uint8_t)((im_sprites.x_msb & 0xfeu) | (hx >> 7));
                im_sprites.y[0] = (uint8_t)(im_sprites.y[0] + dy);
                break;
            } else if (cmd == 2u) {
                /* Chase agent center ($935F..$93C8) */
                uint8_t ay_c = (uint8_t)((uint16_t)(im_agent_top() + im_agent_bottom()) >> 1);
                uint8_t ax_c = (uint8_t)((uint16_t)((im_agent_left() >> 1) + (im_agent_right() >> 1)) >> 1);
                uint8_t oy9 = (uint8_t)(im_sprites.y[0] + 9u);
                uint8_t dy = (oy9 >= ay_c) ? (uint8_t)(oy9 - ay_c) : (uint8_t)(ay_c - oy9);
                uint8_t ox_h;
                uint8_t ox6;
                uint8_t dx;
                if (dy >= 2u && dy >= arg) {
                    if (oy9 >= ay_c) {
                        im_sprites.y[0] = (uint8_t)(im_sprites.y[0] - arg);
                    } else {
                        im_sprites.y[0] = (uint8_t)(im_sprites.y[0] + arg);
                    }
                }
                ox_h = im_spr_x_half(0u);
                ox6 = (uint8_t)(ox_h + 6u);
                dx = (ox6 >= ax_c) ? (uint8_t)(ox6 - ax_c) : (uint8_t)(ax_c - ox6);
                if (dx >= arg) {
                    if (ox6 >= ax_c) {
                        ox_h = (uint8_t)(ox_h - arg);
                    } else {
                        ox_h = (uint8_t)(ox_h + arg);
                    }
                    im_sprites.x_lo[0] = (uint8_t)(ox_h << 1);
                    im_sprites.x_msb = (uint8_t)((im_sprites.x_msb & 0xfeu) | (ox_h >> 7));
                }
                break;
            } else if (cmd == 3u) {
                im_state.orb_type = arg;
            } else if (cmd == 4u) {
                if (im_state.orb_reg == 0u) {
                    im_state.orb_type = (uint8_t)(im_state.orb_type + arg);
                }
            } else if (cmd == 5u) {
                im_state.orb_reg = arg;
            } else if (cmd == 6u) {
                im_state.orb_reg = (uint8_t)(im_state.orb_reg + arg);
            } else {
                im_state.orb_reg = (uint8_t)(im_state.orb_reg - arg);
            }
        }
    }

    /* Vertical wrap and 4-sided solid tile bounce ($93C9..$9481) */
    if (im_sprites.y[0] >= 0xfbu) {
        im_sprites.y[0] = 0x19u;
    }
    if (im_sprites.y[0] < 0x33u) {
        return;
    }
    {
        uint8_t mid_y = (uint8_t)(im_sprites.y[0] + 8u);
        uint8_t tile = 0u;
        uint16_t x0 = im_spr_get_x(0u);
        if (im_tile_solid(x0, mid_y, &tile, 0) != 0u && tile < 0x4cu) {
            uint8_t nx = (uint8_t)((im_sprites.x_lo[0] & 0xf8u) + 8u);
            im_sprites.x_lo[0] = nx;
            if (nx == 0u) {
                im_sprites.x_msb |= 0x01u;
            }
        }
        {
            uint16_t xr = (uint16_t)(im_spr_get_x(0u) + 0x18u);
            if (im_tile_solid(xr, mid_y, &tile, 0) != 0u && tile < 0x4cu) {
                im_sprites.x_lo[0] &= 0xf8u;
            }
        }
        {
            uint16_t xc = (uint16_t)(im_spr_get_x(0u) + 0x0cu);
            if (im_tile_solid(xc, im_sprites.y[0], 0, 0) != 0u) {
                im_sprites.y[0] = (uint8_t)(((uint8_t)(im_sprites.y[0] + 6u) & 0xf8u) + 2u);
            }
            if (im_tile_solid(xc, (uint8_t)(im_sprites.y[0] + 0x10u), 0, 0) != 0u) {
                im_sprites.y[0] = (uint8_t)(((uint8_t)(im_sprites.y[0] - 2u) & 0xf8u) + 1u);
            }
        }
    }
}

static uint16_t im_mul144(uint8_t idx)
{
    return (uint16_t)(((uint16_t)idx << 7) + ((uint16_t)idx << 4));
}

static void im_apply_cutout_mask(uint8_t mask_idx, uint8_t inv, uint8_t *out)
{
    const uint8_t *rp = im_cutout_runs + im_cutout_off[mask_idx];
    const uint8_t *end = im_cutout_runs + im_cutout_off[mask_idx + 1u];
    uint8_t row_base = 1u;
    while (rp != end) {
        uint8_t cnt = *rp++;
        uint16_t rid = (uint16_t)*rp++;
        const uint8_t *row = im_cutout_rows + (uint16_t)((rid << 2) + (rid << 1));
        while (cnt > 0u) {
            uint8_t base = row_base;
            uint8_t tc;
            for (tc = 0u; tc < 6u; ++tc) {
                out[base] &= (uint8_t)(row[tc] ^ inv);
                base = (uint8_t)(base + 8u);
            }
            ++row_base;
            if ((row_base & 7u) == 0u) {
                row_base = (uint8_t)(row_base + 40u);
            }
            --cnt;
        }
    }
}

/* $9C3A..$9D08: Compose puzzle piece (0..35) from its punchcard + two cutout
 * masks, apply border ($B12D), and apply initial V/H orientation flips ($9C7D). */
void im_compose_puzzle_piece(uint8_t piece_id, uint8_t *out)
{
    uint8_t off = (uint8_t)(piece_id << 2);
    uint8_t card_idx = im_pieces[off];
    uint8_t mask_a_idx = im_pieces[off + 1u];
    uint8_t mask_b_idx = im_pieces[off + 2u];
    uint8_t flags = im_pieces[off + 3u];
    uint8_t inv_b = ((flags & 0x01u) != 0u) ? 0xffu : 0x00u;
    uint8_t inv_a = ((flags & 0x02u) != 0u) ? 0xffu : 0x00u;
    const uint8_t *card = im_cards + im_mul144(card_idx);
    uint8_t i;

    for (i = 0u; i < IM_CARD_BYTES; ++i) {
        out[i] = card[i];
    }
    im_apply_cutout_mask(mask_a_idx, inv_a, out);
    im_apply_cutout_mask(mask_b_idx, inv_b, out);
    im_apply_card_border(out);
    if ((flags & 0x08u) != 0u) {
        im_flip_buf_v(out);
    }
    if ((flags & 0x04u) != 0u) {
        im_flip_buf_h(out);
    }
}

/* $802A..$80B5: Return 1 if two 144-byte pieces have any overlapping interior
 * pixels (ignoring the shared outer punchcard border). */
uint8_t im_pieces_overlap(const uint8_t *a, const uint8_t *b)
{
    uint8_t border[IM_CARD_BYTES];
    uint8_t i;
    for (i = 0u; i < IM_CARD_BYTES; ++i) {
        border[i] = 0u;
    }
    im_apply_card_border(border);
    for (i = 0u; i < IM_CARD_BYTES; ++i) {
        if ((uint8_t)(a[i] & b[i]) != border[i]) {
            return 1u;
        }
    }
    return 0u;
}

/* $816E..$81B7: Remove one puzzle piece ID from im_found_pieces/im_found_colors. */
static void im_remove_found_piece(uint8_t piece_id)
{
    uint8_t i = 0u;
    while (i < 47u && (im_found_pieces[i] & 0x80u) == 0u) {
        if ((im_found_pieces[i] & 0x3fu) == piece_id) {
            while (i < 47u) {
                im_found_pieces[i] = im_found_pieces[i + 1u];
                im_found_colors[i] = im_found_colors[i + 1u];
                if ((im_found_pieces[i] & 0x80u) != 0u) {
                    break;
                }
                ++i;
            }
            return;
        }
        ++i;
    }
}

/* $80B6..$816D: Check if the assembled piece in pocket work slot (0..5) matches
 * any of the 9 target punchcards. Returns IM_COMBINE_SOLVED, ALREADY_SOLVED, or OK. */
uint8_t im_check_puzzle_solved(uint8_t slot)
{
    uint8_t *work = im_piece_work + im_mul144(slot);
    uint8_t card;
    for (card = 0u; card < IM_CARD_COUNT; ++card) {
        const uint8_t *target = im_cards + im_mul144(card);
        uint8_t match = 1u;
        uint8_t i;
        for (i = 0u; i < IM_CARD_BYTES; ++i) {
            if (work[i] != target[i]) {
                match = 0u;
                break;
            }
        }
        if (match != 0u) {
            uint8_t p;
            if (im_state.solved_cards[card] != 0u) {
                return IM_COMBINE_ALREADY_SOLVED;
            }
            im_state.solved_cards[card] = 1u;
            im_state.puzzles_solved = (uint8_t)(im_state.puzzles_solved + 1u);
            im_pocket_screen[0x014au + card] = im_password[card];
            if (im_state.in_room == 0u) {
                im_screen[0x03a2u + card] = im_password[card];
            }
            for (p = 0u; p < 4u; ++p) {
                im_remove_found_piece((uint8_t)((uint8_t)(card << 2) + p));
            }
            im_state.slot_occupied[slot] = 0u;
            for (i = 0u; i < IM_CARD_BYTES; ++i) {
                work[i] = 0u;
            }
            im_state.memory_slot = 0xffu;
            return IM_COMBINE_SOLVED;
        }
    }
    return IM_COMBINE_OK;
}

/* $3BAE..$3C1B: Combine src_slot onto dst_slot in the pocket computer:
 * validates matching color and non-overlapping interior bits, ORs pixels, and
 * checks for a solved punchcard ($80B6). */
uint8_t im_pocket_combine_slots(uint8_t dst_slot, uint8_t src_slot)
{
    uint8_t *dst;
    const uint8_t *src;
    uint8_t i;
    if (dst_slot >= IM_PIECE_SLOTS || src_slot >= IM_PIECE_SLOTS) {
        return IM_COMBINE_OVERLAP;
    }
    if (im_state.slot_occupied[dst_slot] != 0u) {
        if ((im_state.slot_color[dst_slot] & 0x0fu) != (im_state.slot_color[src_slot] & 0x0fu)) {
            return IM_COMBINE_COLOR_MISMATCH;
        }
    }
    dst = im_piece_work + im_mul144(dst_slot);
    src = im_piece_work + im_mul144(src_slot);
    if (im_state.slot_occupied[dst_slot] != 0u) {
        if (im_pieces_overlap(dst, src) != 0u) {
            return IM_COMBINE_OVERLAP;
        }
        for (i = 0u; i < IM_CARD_BYTES; ++i) {
            dst[i] |= src[i];
        }
    } else {
        for (i = 0u; i < IM_CARD_BYTES; ++i) {
            dst[i] = src[i];
        }
        im_state.slot_color[dst_slot] = im_state.slot_color[src_slot];
        im_state.slot_occupied[dst_slot] = 1u;
    }
    im_state.selected_slot = dst_slot;
    im_paint_piece_slot(dst_slot, im_state.slot_color[dst_slot]);
    return im_check_puzzle_solved(dst_slot);
}

/* $3633..$37A8: Security Terminal CRT monitor bezel screen RLE (25 rows). */
static const uint8_t im_term_screen_rle[374] = {
    0x02u, 0x28u, 0x21u, 0x60u, 0x02u, 0x28u, 0x01u, 0x28u, 0x01u, 0x60u, 0x1eu, 0x28u,
    0x00u, 0x61u, 0x01u, 0x60u, 0x01u, 0x28u, 0x01u, 0x28u, 0x01u, 0x60u, 0x00u, 0x28u,
    0x00u, 0x62u, 0x1bu, 0x63u, 0x00u, 0x64u, 0x00u, 0x65u, 0x01u, 0x60u, 0x01u, 0x28u,
    0x01u, 0x28u, 0x01u, 0x60u, 0x00u, 0x28u, 0x00u, 0x66u, 0x1bu, 0x53u, 0x00u, 0x67u,
    0x00u, 0x65u, 0x01u, 0x60u, 0x01u, 0x28u, 0x01u, 0x28u, 0x01u, 0x60u, 0x00u, 0x28u,
    0x00u, 0x66u, 0x1bu, 0x53u, 0x00u, 0x67u, 0x00u, 0x65u, 0x01u, 0x60u, 0x01u, 0x28u,
    0x01u, 0x28u, 0x01u, 0x60u, 0x00u, 0x28u, 0x00u, 0x66u, 0x1bu, 0x53u, 0x00u, 0x67u,
    0x00u, 0x65u, 0x01u, 0x60u, 0x01u, 0x28u, 0x01u, 0x28u, 0x01u, 0x60u, 0x00u, 0x28u,
    0x00u, 0x66u, 0x1bu, 0x53u, 0x00u, 0x67u, 0x00u, 0x65u, 0x01u, 0x60u, 0x01u, 0x28u,
    0x01u, 0x28u, 0x01u, 0x60u, 0x00u, 0x28u, 0x00u, 0x66u, 0x1bu, 0x53u, 0x00u, 0x67u,
    0x00u, 0x65u, 0x01u, 0x60u, 0x01u, 0x28u, 0x01u, 0x28u, 0x01u, 0x60u, 0x00u, 0x28u,
    0x00u, 0x66u, 0x1bu, 0x53u, 0x00u, 0x67u, 0x00u, 0x65u, 0x01u, 0x60u, 0x01u, 0x28u,
    0x01u, 0x28u, 0x01u, 0x60u, 0x00u, 0x28u, 0x00u, 0x66u, 0x1bu, 0x53u, 0x00u, 0x67u,
    0x00u, 0x65u, 0x01u, 0x60u, 0x01u, 0x28u, 0x01u, 0x28u, 0x01u, 0x60u, 0x00u, 0x28u,
    0x00u, 0x66u, 0x1bu, 0x53u, 0x00u, 0x67u, 0x00u, 0x65u, 0x01u, 0x60u, 0x01u, 0x28u,
    0x01u, 0x28u, 0x01u, 0x60u, 0x00u, 0x28u, 0x00u, 0x66u, 0x1bu, 0x53u, 0x00u, 0x67u,
    0x00u, 0x65u, 0x01u, 0x60u, 0x01u, 0x28u, 0x01u, 0x28u, 0x01u, 0x60u, 0x00u, 0x28u,
    0x00u, 0x66u, 0x1bu, 0x53u, 0x00u, 0x67u, 0x00u, 0x65u, 0x01u, 0x60u, 0x01u, 0x28u,
    0x01u, 0x28u, 0x01u, 0x60u, 0x00u, 0x28u, 0x00u, 0x66u, 0x1bu, 0x53u, 0x00u, 0x67u,
    0x00u, 0x65u, 0x01u, 0x60u, 0x01u, 0x28u, 0x01u, 0x28u, 0x01u, 0x60u, 0x00u, 0x28u,
    0x00u, 0x66u, 0x1bu, 0x53u, 0x00u, 0x67u, 0x00u, 0x65u, 0x01u, 0x60u, 0x01u, 0x28u,
    0x01u, 0x28u, 0x01u, 0x60u, 0x00u, 0x28u, 0x00u, 0x66u, 0x1bu, 0x53u, 0x00u, 0x67u,
    0x00u, 0x65u, 0x01u, 0x60u, 0x01u, 0x28u, 0x01u, 0x28u, 0x01u, 0x60u, 0x00u, 0x28u,
    0x00u, 0x66u, 0x1bu, 0x53u, 0x00u, 0x67u, 0x00u, 0x65u, 0x01u, 0x60u, 0x01u, 0x28u,
    0x01u, 0x28u, 0x01u, 0x60u, 0x00u, 0x28u, 0x00u, 0x66u, 0x1bu, 0x53u, 0x00u, 0x67u,
    0x00u, 0x65u, 0x01u, 0x60u, 0x01u, 0x28u, 0x01u, 0x28u, 0x01u, 0x60u, 0x00u, 0x28u,
    0x00u, 0x68u, 0x1bu, 0x69u, 0x00u, 0x6au, 0x00u, 0x65u, 0x01u, 0x60u, 0x01u, 0x28u,
    0x01u, 0x28u, 0x01u, 0x60u, 0x00u, 0x6bu, 0x1eu, 0x65u, 0x01u, 0x60u, 0x01u, 0x28u,
    0x02u, 0x28u, 0x21u, 0x60u, 0x02u, 0x28u, 0x27u, 0x28u, 0x00u, 0x28u, 0x00u, 0x6cu,
    0x00u, 0x6du, 0x04u, 0x65u, 0x17u, 0x28u, 0x04u, 0x65u, 0x00u, 0x6eu, 0x00u, 0x6fu,
    0x00u, 0x28u, 0x00u, 0x6du, 0x06u, 0x65u, 0x17u, 0x28u, 0x06u, 0x65u, 0x00u, 0x6eu,
    0x27u, 0x70u,
};

/* $37A9..$3850: Security Terminal CRT color RLE ($FF = room bg | $08). */
static const uint8_t im_term_color_rle[168] = {
    0x27u, 0xffu, 0x03u, 0xffu, 0x1fu, 0x08u, 0x03u, 0xffu, 0x03u, 0xffu, 0x1fu, 0x08u,
    0x03u, 0xffu, 0x03u, 0xffu, 0x01u, 0x08u, 0x1bu, 0x07u, 0x05u, 0xffu, 0x03u, 0xffu,
    0x01u, 0x08u, 0x1bu, 0x07u, 0x05u, 0xffu, 0x03u, 0xffu, 0x01u, 0x08u, 0x1bu, 0x07u,
    0x05u, 0xffu, 0x03u, 0xffu, 0x01u, 0x08u, 0x1bu, 0x07u, 0x05u, 0xffu, 0x03u, 0xffu,
    0x01u, 0x08u, 0x1bu, 0x07u, 0x05u, 0xffu, 0x03u, 0xffu, 0x01u, 0x08u, 0x1bu, 0x07u,
    0x05u, 0xffu, 0x03u, 0xffu, 0x01u, 0x08u, 0x1bu, 0x07u, 0x05u, 0xffu, 0x03u, 0xffu,
    0x01u, 0x08u, 0x1bu, 0x07u, 0x05u, 0xffu, 0x03u, 0xffu, 0x01u, 0x08u, 0x1bu, 0x07u,
    0x05u, 0xffu, 0x03u, 0xffu, 0x01u, 0x08u, 0x1bu, 0x07u, 0x05u, 0xffu, 0x03u, 0xffu,
    0x01u, 0x08u, 0x1bu, 0x07u, 0x05u, 0xffu, 0x03u, 0xffu, 0x01u, 0x08u, 0x1bu, 0x07u,
    0x05u, 0xffu, 0x03u, 0xffu, 0x01u, 0x08u, 0x1bu, 0x07u, 0x05u, 0xffu, 0x03u, 0xffu,
    0x01u, 0x08u, 0x1bu, 0x07u, 0x05u, 0xffu, 0x03u, 0xffu, 0x01u, 0x08u, 0x1bu, 0x07u,
    0x05u, 0xffu, 0x03u, 0xffu, 0x1fu, 0x08u, 0x03u, 0xffu, 0x03u, 0xffu, 0x1fu, 0x08u,
    0x03u, 0xffu, 0x27u, 0xffu, 0x07u, 0xffu, 0x17u, 0x08u, 0x07u, 0xffu, 0x07u, 0xffu,
    0x17u, 0x08u, 0x07u, 0xffu, 0x07u, 0xffu, 0x17u, 0x08u, 0x07u, 0xffu, 0x27u, 0x08u,
};

/* $9EE8..$9F00: Bezel corner sprite positions (x, y) * 8, x_msb ($AA), images. */
static const uint8_t im_term_spr_xy[16] = {
    0x28u, 0x32u, 0x40u, 0x32u, 0x28u, 0xd2u, 0x40u, 0xd2u,
    0x38u, 0x3au, 0x1fu, 0x3au, 0x2du, 0xc6u, 0x2cu, 0xc6u,
};
static const uint8_t im_term_spr_img[8] = {
    0x18u, 0x19u, 0x1au, 0x1bu, 0x1cu, 0x1du, 0x1du, 0x1cu,
};

/* $9FF0..$9FFE: 15 menu row text offsets (drawn bottom-up index 14..0 -> rows 3..17). */
static const uint8_t im_term_row_idx[15] = {
    0xa8u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x90u, 0x78u, 0x00u, 0x60u, 0x48u, 0x00u,
    0x30u, 0x00u, 0x18u,
};

/* $A011..$A0D0: 8x24-tile Security Terminal menu strings. */
static const uint8_t im_term_text[192] = {
    0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u,
    0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u,
    0x83u, 0x75u, 0x73u, 0x85u, 0x82u, 0x79u, 0x84u, 0x89u, 0x53u, 0x84u, 0x75u, 0x82u,
    0x7du, 0x79u, 0x7eu, 0x71u, 0x7cu, 0x53u, 0x8bu, 0x8bu, 0x53u, 0x95u, 0x95u, 0x95u,
    0x53u, 0x53u, 0x83u, 0x75u, 0x7cu, 0x75u, 0x73u, 0x84u, 0x53u, 0x76u, 0x85u, 0x7eu,
    0x73u, 0x84u, 0x79u, 0x7fu, 0x7eu, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u,
    0x82u, 0x75u, 0x83u, 0x75u, 0x84u, 0x53u, 0x7cu, 0x79u, 0x76u, 0x84u, 0x79u, 0x7eu,
    0x77u, 0x53u, 0x80u, 0x7cu, 0x71u, 0x84u, 0x76u, 0x7fu, 0x82u, 0x7du, 0x83u, 0x53u,
    0x53u, 0x53u, 0x79u, 0x7eu, 0x53u, 0x84u, 0x78u, 0x79u, 0x83u, 0x53u, 0x82u, 0x7fu,
    0x7fu, 0x7du, 0xfeu, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u,
    0x84u, 0x75u, 0x7du, 0x80u, 0x7fu, 0x82u, 0x71u, 0x82u, 0x79u, 0x7cu, 0x89u, 0x53u,
    0x74u, 0x79u, 0x83u, 0x71u, 0x72u, 0x7cu, 0x75u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u,
    0x53u, 0x53u, 0x82u, 0x7fu, 0x72u, 0x7fu, 0x84u, 0x83u, 0x53u, 0x79u, 0x7eu, 0x53u,
    0x84u, 0x78u, 0x79u, 0x83u, 0x53u, 0x82u, 0x7fu, 0x7fu, 0x7du, 0xfeu, 0x53u, 0x53u,
    0x7cu, 0x7fu, 0x77u, 0x53u, 0x7fu, 0x76u, 0x76u, 0xfeu, 0x53u, 0x53u, 0x53u, 0x53u,
    0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u, 0x53u,
};

/* $A21C..$A241: " PASSWORD REQUIRED " (0..18) and " PASSWORD ACCEPTED " (19..37). */
static const uint8_t im_term_msgs[38] = {
    0x53u, 0x80u, 0x71u, 0x83u, 0x83u, 0x87u, 0x7fu, 0x82u, 0x74u, 0x53u, 0x82u, 0x75u,
    0x81u, 0x85u, 0x79u, 0x82u, 0x75u, 0x74u, 0x53u, 0x53u, 0x80u, 0x71u, 0x83u, 0x83u,
    0x87u, 0x7fu, 0x82u, 0x74u, 0x53u, 0x71u, 0x73u, 0x73u, 0x75u, 0x80u, 0x84u, 0x75u,
    0x74u, 0x53u,
};

static const uint16_t im_term_cursor_off[3] = { 0x011eu, 0x0196u, 0x02aeu };

static void im_copy_small(uint8_t *dst, const uint8_t *src, uint8_t n)
{
    while (n != 0u) {
        *dst++ = *src++;
        --n;
    }
}

static void im_term_unpack_rle(uint8_t *dst, const uint8_t *src, uint8_t hi_repl)
{
    uint8_t row = IM_SCREEN_ROWS;
    while (row != 0u) {
        uint8_t col = IM_SCREEN_COLS;
        while (col != 0u) {
            uint8_t cnt = *src++;
            uint8_t val = *src++;
            if (hi_repl != 0u && (val & 0x80u) != 0u) {
                val = hi_repl;
            }
            do {
                *dst++ = val;
                if (--col == 0u) break;
            } while (cnt-- != 0u);
        }
        --row;
    }
}

static void im_term_draw_cursor(uint8_t idx, uint8_t show)
{
    uint8_t *p = im_screen + im_term_cursor_off[idx];
    uint8_t a = (show != 0u) ? 0x96u : IM_BLANK_TILE;
    uint8_t b = (show != 0u) ? 0x97u : IM_BLANK_TILE;
    p[0] = a;
    p[1] = a;
    p[2] = b;
}

static void im_term_draw_row24(uint8_t *dst, uint8_t text_off)
{
    im_copy_small(dst, im_term_text + text_off, 24u);
}

/* $9E62..$9ED9: Close Security Terminal UI and restore saved room screen/sprites. */
static void im_terminal_close(void)
{
    uint8_t *dst = im_color;
    const uint8_t *src = im_term_color_bak;
    uint16_t i;
    im_copy_buf1000(im_screen, im_room_screen);
    for (i = 0u; i < IM_SCREEN_BYTES / 2u; ++i) {
        uint8_t b = *src++;
        *dst++ = (uint8_t)(b & 0x0fu);
        *dst++ = (uint8_t)(b >> 4);
    }
    im_copy_small((uint8_t *)&im_sprites, (const uint8_t *)&im_term_spr_bak, (uint8_t)sizeof(im_sprites));
    im_state.bg_color = im_term_pal_bak[0];
    im_state.bg1_color = im_term_pal_bak[1];
    im_state.bg2_color = im_term_pal_bak[2];
    im_state.spr_shared_col = im_term_pal_bak[3];
    im_state.spr_mc2_color = im_term_pal_bak[4];
    im_state.charset_sel = im_term_pal_bak[5];
    im_state.terminal_req = 0u;
    im_state.term_ui_open = 0u;
    im_state.term_msg_timer = 0u;
    im_state.search_idx = 0xffu;
    im_state.fire_held = 1u;
    im_state.fire_action = 0u;
    /* Re-stamp active room lifts so Reset Lifts writes authentic lift_color ($A177). */
    im_heap_p = im_room_heap + im_state.lift_desc_off;
    im_draw_all_lifts(im_screen, 0u);
}

/* $9D09..$9F66: Open Security Terminal CRT screen, saving live room state. */
static void im_terminal_open(void)
{
    uint8_t *dst;
    const uint8_t *src;
    uint16_t k;
    uint8_t i;
    uint8_t bg_fill = (uint8_t)((im_state.bg_color & 0x0fu) | 0x08u);
    uint8_t wall_col = (uint8_t)(im_state.bg1_color & 0x0fu);

    im_copy_buf1000(im_room_screen, im_screen);
    src = im_color;
    dst = im_term_color_bak;
    for (k = 0u; k < IM_SCREEN_BYTES / 2u; ++k) {
        uint8_t lo = (uint8_t)(*src++ & 0x0fu);
        uint8_t hi = (uint8_t)(*src++ << 4);
        *dst++ = (uint8_t)(lo | hi);
    }
    im_copy_small((uint8_t *)&im_term_spr_bak, (const uint8_t *)&im_sprites, (uint8_t)sizeof(im_sprites));
    im_term_pal_bak[0] = im_state.bg_color;
    im_term_pal_bak[1] = im_state.bg1_color;
    im_term_pal_bak[2] = im_state.bg2_color;
    im_term_pal_bak[3] = im_state.spr_shared_col;
    im_term_pal_bak[4] = im_state.spr_mc2_color;
    im_term_pal_bak[5] = im_state.charset_sel;

    im_state.robot_plasma = 0u;
    im_state.robot_turn_sfx = 0u;
    im_state.footstep_sfx = 0u;

    /* Unpack 25-row CRT bezel screen + color RLE ($9DF8..$9E40). */
    im_term_unpack_rle(im_screen, im_term_screen_rle, 0u);
    im_term_unpack_rle(im_color, im_term_color_rle, bg_fill);

    /* Configure CRT palette, charset ($4800), and 8 bezel corner sprites ($9D83..$9DD5). */
    im_state.bg_color = 0x09u;
    im_state.bg1_color = wall_col;
    im_state.bg2_color = (wall_col == 0x0cu) ? 0x0bu : 0x0cu;
    im_state.spr_shared_col = 0x00u;
    im_state.spr_mc2_color = 0x00u;
    im_state.charset_sel = 0u;

    im_sprites.expand_x = 0x00u;
    im_sprites.expand_y = 0x00u;
    im_sprites.multicolor = 0x00u;
    im_sprites.flip_x = 0x00u;
    im_sprites.enabled = 0xffu;
    im_sprites.x_msb = 0xaau;
    for (i = 0u; i < IM_SPRITE_COUNT; ++i) {
        im_sprites.x_lo[i] = im_term_spr_xy[i * 2u];
        im_sprites.y[i] = im_term_spr_xy[i * 2u + 1u];
        im_sprites.image[i] = im_term_spr_img[i];
        im_sprites.color[i] = (i < 4u) ? wall_col : 0x0fu;
    }

    /* Draw 15 rows of Security Terminal menu text + 2-digit room ID ($9F01..$9F5A). */
    im_screen[0x007eu] = 0x95u;
    im_screen[0x007fu] = 0x95u;
    im_screen[0x0080u] = 0x95u;
    dst = im_screen + 0x0082u;
    for (i = 14u; ; --i) {
        im_term_draw_row24(dst, im_term_row_idx[i]);
        dst += IM_SCREEN_COLS;
        if (i == 0u) break;
    }
    {
        uint8_t tens = 0u;
        uint8_t ones = im_state.room_mode;
        while (ones >= 10u) {
            ones = (uint8_t)(ones - 10u);
            ++tens;
        }
        im_screen[0x0094u] = (uint8_t)(0x8bu + tens);
        im_screen[0x0095u] = (uint8_t)(0x8bu + ones);
    }

    im_state.term_ui_open = 1u;
    im_state.term_cursor = 2u;
    im_state.term_msg_timer = 0u;
    im_state.term_joy_lock = 1u;
    im_state.fire_held = 1u;
    im_term_draw_cursor(2u, 1u);
}

/* $A0D1..$A1D0: Execute a Room Computer Terminal action:
 * 0 = Reset Lifts in current room, 1 = Snooze Robots, 2 = Log Off.
 * Returns 1 if the action succeeded, 0 if no code available. */
uint8_t im_terminal_exec(uint8_t option)
{
    if (option == IM_TERM_LOG_OFF) {
        if (im_state.term_ui_open != 0u) {
            im_terminal_close();
        } else {
            im_state.terminal_req = 0u;
        }
        return 1u;
    }
    if (option == IM_TERM_SNOOZE_ROBOTS) {
        if (im_pocket_screen[0x0126u] < 0x81u) {
            return 0u;
        }
        im_pocket_screen[0x0126u] = (uint8_t)(im_pocket_screen[0x0126u] - 1u);
        im_state.jump_state = 0x40u;
        if ((im_state.orb_active & 0x80u) != 0u) {
            if (im_state.term_ui_open != 0u) {
                im_term_spr_bak.enabled &= 0xfeu;
            } else {
                im_sprites.enabled &= 0xfeu;
            }
        }
        return 1u;
    }
    if (option == IM_TERM_RESET_LIFTS) {
        uint8_t *target_scr = (im_state.term_ui_open != 0u) ? im_room_screen : im_screen;
        if (im_pocket_screen[0x0133u] < 0x81u) {
            return 0u;
        }
        im_pocket_screen[0x0133u] = (uint8_t)(im_pocket_screen[0x0133u] - 1u);
        im_reset_room_lifts(target_scr);
        return 1u;
    }
    return 0u;
}

/* $9F68..$A247: Per-frame interactive Security Terminal menu step. */
static void im_terminal_step(uint8_t joy_mask)
{
    if (im_state.term_ui_open == 0u) {
        im_terminal_open();
        return;
    }

    if (im_state.term_msg_timer > 0u) {
        im_state.term_msg_timer = (uint8_t)(im_state.term_msg_timer - 1u);
        if (im_state.term_msg_timer == 0u) {
            uint8_t *p = im_screen + ((im_state.term_cursor == 0u) ? 0x0122u : 0x019au);
            uint8_t t0 = (im_state.term_cursor == 0u) ? 0x48u : 0x78u;
            im_term_draw_row24(p, t0);
            im_term_draw_row24(p + IM_SCREEN_COLS, (uint8_t)(t0 + 0x18u));
            im_term_draw_row24(p + 2u * IM_SCREEN_COLS, 0x00u);
        }
        return;
    }

    /* Fire / Space activates the highlighted terminal function ($9F68..$9F84). */
    if ((joy_mask & IM_JOY_FIRE) != 0u) {
        if (im_state.fire_held == 0u) {
            uint8_t opt = im_state.term_cursor;
            im_state.fire_held = 1u;
            if (opt == IM_TERM_LOG_OFF) {
                im_terminal_close();
                return;
            }
            {
                uint8_t ok = im_terminal_exec(opt);
                uint8_t *p = im_screen + ((opt == 0u) ? 0x0122u : 0x019au);
                uint8_t *mid = p + IM_SCREEN_COLS + 1u;
                uint8_t r;
                uint8_t c;
                for (r = 0u; r < 3u; ++r) {
                    for (c = 0u; c < 21u; ++c) {
                        p[c] = 0xfdu;
                    }
                    p[21] = IM_BLANK_TILE;
                    p[22] = IM_BLANK_TILE;
                    p += IM_SCREEN_COLS;
                }
                im_copy_small(mid, (ok != 0u) ? (im_term_msgs + 19u) : im_term_msgs, 19u);
                im_state.term_msg_timer = 45u;
            }
            return;
        }
    } else {
        im_state.fire_held = 0u;
    }

    /* Up / Down moves the --> cursor between options 0, 1, 2 ($9F89..$9FDD). */
    {
        uint8_t ud = (uint8_t)(joy_mask & (IM_JOY_UP | IM_JOY_DOWN));
        if (ud == 0u || ud == (IM_JOY_UP | IM_JOY_DOWN)) {
            im_state.term_joy_lock = 0u;
        } else if (im_state.term_joy_lock == 0u) {
            im_state.term_joy_lock = 1u;
            if ((ud & IM_JOY_UP) != 0u && im_state.term_cursor > 0u) {
                im_term_draw_cursor(im_state.term_cursor, 0u);
                im_state.term_cursor = (uint8_t)(im_state.term_cursor - 1u);
                im_term_draw_cursor(im_state.term_cursor, 1u);
            } else if ((ud & IM_JOY_DOWN) != 0u && im_state.term_cursor < 2u) {
                im_term_draw_cursor(im_state.term_cursor, 0u);
                im_state.term_cursor = (uint8_t)(im_state.term_cursor + 1u);
                im_term_draw_cursor(im_state.term_cursor, 1u);
            }
        }
    }
}

/* $AA40..$AA4E: Check if all 9 password letters have been revealed to unlock
 * Elvin Atombender's Control Room and win the mission. */
uint8_t im_check_control_room(void)
{
    uint8_t i;
    for (i = 0u; i < 9u; ++i) {
        if (im_pocket_screen[0x014au + i] == IM_BLANK_TILE) {
            return 0u;
        }
    }
    im_state.mission_won = 1u;
    im_state.agent_dying = 1u;
    im_request_speech(4u);
    return 1u;
}

/* Valid 2-digit BCD subtraction (a >= b). */
static uint8_t im_bcd_sub8(uint8_t a, uint8_t b)
{
    uint8_t lo_a = (uint8_t)(a & 0x0fu);
    uint8_t lo_b = (uint8_t)(b & 0x0fu);
    uint8_t hi_a = (uint8_t)(a >> 4);
    uint8_t hi_b = (uint8_t)(b >> 4);
    uint8_t lo;
    if (lo_a < lo_b) {
        lo = (uint8_t)(lo_a + 10u - lo_b);
        --hi_a;
    } else {
        lo = (uint8_t)(lo_a - lo_b);
    }
    return (uint8_t)(((uint8_t)(hi_a - hi_b) << 4) | lo);
}

/* $BB3F/$BB48 helper: add packed BCD delta to 6-digit score_bcd[0..2]. */
static void im_score_add_bcd(uint8_t lo, uint8_t mid)
{
    uint8_t carry = 0u;
    if (lo != 0u) {
        uint8_t s = eb_bcd_add8(im_state.score_bcd[0], lo);
        if (s < im_state.score_bcd[0]) carry = 1u;
        im_state.score_bcd[0] = s;
    }
    mid = eb_bcd_add8(mid, carry);
    if (mid != 0u) {
        uint8_t s = eb_bcd_add8(im_state.score_bcd[1], mid);
        if (s < im_state.score_bcd[1]) {
            im_state.score_bcd[2] = eb_bcd_add8(im_state.score_bcd[2], 0x01u);
        }
        im_state.score_bcd[1] = s;
    }
}

/* $B9FB..$BBCC: Compute exact 6-digit packed-BCD end-of-game score:
 * pieces_found * 100 + codes_found * 100 + puzzles_solved * 500
 * + (if hour != 6: seconds_remaining + 1000 completion bonus). */
void im_compute_score(void)
{
    uint8_t i;
    uint8_t hr;

    im_state.score_bcd[0] = 0u;
    im_state.score_bcd[1] = 0u;
    im_state.score_bcd[2] = 0u;

    for (i = 0u; i < im_state.pieces_found; ++i) {
        im_score_add_bcd(0x00u, 0x01u);
    }
    for (i = 0u; i < im_state.codes_found; ++i) {
        im_score_add_bcd(0x00u, 0x01u);
    }
    for (i = 0u; i < im_state.puzzles_solved; ++i) {
        im_score_add_bcd(0x00u, 0x05u);
    }

    hr = (im_state.clock_hour == 0x12u) ? 0x00u : im_state.clock_hour;
    if (hr != 0x06u) {
        uint8_t sec_rem = im_bcd_sub8(0x60u, im_state.clock_sec);
        uint8_t min_rem = im_bcd_sub8(0x59u, im_state.clock_min);
        uint8_t hr_rem = im_bcd_sub8(0x05u, hr);
        im_score_add_bcd(sec_rem, 0x00u);
        while (min_rem != 0u) {
            im_score_add_bcd(0x60u, 0x00u);
            min_rem = im_bcd_sub8(min_rem, 0x01u);
        }
        while (hr_rem != 0u) {
            im_score_add_bcd(0x00u, 0x36u);
            hr_rem = im_bcd_sub8(hr_rem, 0x01u);
        }
        im_score_add_bcd(0x00u, 0x10u);
    }
}

/* $82F6..$836A: Logical 60 Hz frame tick (platform adapters handle raster
 * splits, palette register updates, and audio output separately). */
void im_tick(void)
{
    if (im_state.in_room == 0u) {
        if (im_state.sfx_timer != 0u) {
            im_state.sfx_timer = (uint8_t)(im_state.sfx_timer - 1u);
            if (im_state.sfx_timer == 0u) {
                im_state.sfx_stop_count = (uint8_t)(im_state.sfx_stop_count + 1u);
            }
        }
    } else {
        im_state.room_ai_ticks = (uint8_t)(im_state.room_ai_ticks + 1u);
    }
    im_state.frame = (uint8_t)(im_state.frame + 1u);
    im_state.tick_aux = (uint8_t)(im_state.tick_aux + 1u);
    im_clock_tick();
    im_lfsr_tick();
}

void im_reset(uint8_t raster);

/* $3F87..$3FA6: Trigger short 8-frame triangle beep on Voice 2. */
static void im_pocket_beep(uint16_t freq)
{
    im_state.sfx_freq = freq;
    im_state.sfx_timer = 8u;
}

/* $720C..$7217: Pocket computer 6-slot sprite anchor coordinates (X, Y). */
static const uint8_t im_slot_x[6] = { 0x54u, 0x94u, 0xccu, 0x54u, 0x94u, 0xccu };
static const uint8_t im_slot_y[6] = { 0xb4u, 0xb4u, 0xb4u, 0xccu, 0xccu, 0xccu };

static void im_copy144(uint8_t *dst, const uint8_t *src)
{
    uint8_t i;
    for (i = 0u; i < IM_CARD_BYTES; ++i) {
        dst[i] = src[i];
    }
}

static void im_zero144(uint8_t *dst)
{
    uint8_t i;
    for (i = 0u; i < IM_CARD_BYTES; ++i) {
        dst[i] = 0u;
    }
}

/* Refresh collected-piece tray slots 0 and 3 from im_found_pieces[pocket_scroll..+1]. */
static void im_pocket_refresh_tray(void)
{
    uint8_t k;
    for (k = 0u; k < 2u; ++k) {
        uint8_t slot = (k == 0u) ? 0u : 3u;
        uint8_t idx = (uint8_t)(im_state.pocket_scroll + k);
        uint8_t *dst = im_piece_work + im_mul144(slot);
        if (idx < 46u && (im_found_pieces[idx] & 0x80u) == 0u) {
            im_compose_puzzle_piece((uint8_t)(im_found_pieces[idx] & 0x3fu), dst);
            im_state.slot_occupied[slot] = 1u;
            im_state.slot_color[slot] = (uint8_t)(im_found_colors[idx] & 0x0fu);
        } else {
            im_zero144(dst);
            im_state.slot_occupied[slot] = 0u;
            im_state.slot_color[slot] = 0x06u;
        }
        im_paint_piece_slot(slot, im_state.slot_color[slot]);
    }
}

/* $3EE3..$3F15: Position orange selection frame (sprite 6) over selected_slot. */
static void im_pocket_sync_frame(void)
{
    uint8_t s = im_state.selected_slot;
    if (s < IM_PIECE_SLOTS) {
        im_sprites.image[6] = 0x13u;
        im_spr_set_x(6u, im_slot_x[s]);
        im_sprites.y[6] = im_slot_y[s];
        im_sprites.color[6] = 0x08u;
        im_sprites.expand_x |= 0x40u;
        im_sprites.enabled |= 0x40u;
    } else {
        im_sprites.enabled &= 0xbfu;
    }
}

/* $3AC6..$3AF4: Enter interactive pocket computer mode ($9F = 1). */
static void im_pocket_open(void)
{
    uint8_t i;
    im_state.pocket_mode = 1u;
    im_state.pocket_ui = 1u;
    im_state.pocket_drag = 0xffu;
    im_state.fire_held = 1u;
    im_state.elev_motor_on = 0u;
    im_sprites.multicolor &= 0x8fu;
    for (i = 1u; i <= 0xdeu; ++i) {
        im_screen[0x0285u + i] = im_pocket_screen[0x002du + i];
    }
    for (i = 0u; i < IM_PIECE_SLOTS; ++i) {
        im_paint_piece_slot(i, im_state.slot_color[i]);
    }
    im_color[0x028du] = 0x07u;
    im_color[0x02b5u] = 0x07u;
    im_color[0x02ddu] = 0x07u;
    im_color[0x0305u] = 0x07u;
    im_color[0x032du] = 0x07u;
    im_color[0x0355u] = 0x07u;
    im_pocket_refresh_tray();
    im_sprites.image[4] = 0x10u;
    im_sprites.color[4] = 0x01u;
    im_sprites.expand_x &= 0xcfu;
    im_sprites.expand_y &= 0xcfu;
    if (im_state.selected_slot < IM_PIECE_SLOTS) {
        im_spr_set_x(4u, (uint16_t)(im_slot_x[im_state.selected_slot] + 0x16u));
        im_sprites.y[4] = (uint8_t)(im_slot_y[im_state.selected_slot] + 0x08u);
    } else {
        im_spr_set_x(4u, 0x0110u);
        im_sprites.y[4] = 0xd1u;
    }
    im_sprites.enabled = (uint8_t)((im_sprites.enabled & 0x8fu) | 0x10u);
    im_pocket_sync_frame();
    im_pocket_beep(0x6479u);
}

/* $3DDA..$3DF0: Exit pocket computer and restore elevator minimap. */
static void im_pocket_close(void)
{
    im_pocket_beep(0xc8f3u);
    im_state.pocket_mode = 0u;
    im_state.pocket_ui = 0u;
    im_state.pocket_req = 0u;
    im_state.pocket_drag = 0xffu;
    im_state.clock_paused = 0u;
    im_state.fire_held = 1u;
    im_sprites.enabled &= 0x8fu;
    im_sprites.expand_x &= 0xbfu;
    im_sprites.image[6] = 0x36u;
    im_sprites.color[6] = 0x07u;
    im_clear_pocket_window();
    im_draw_minimap();
    im_sprites.enabled |= 0x40u;
}

/* Save slot into im_pair_used[0..143] ($C100) for Recall/Undo ($7A89). */
static void im_pocket_save_undo(uint8_t slot)
{
    im_copy144(im_pair_used, im_piece_work + im_mul144(slot));
    im_state.memory_slot = slot;
}

/* $3AF5..$3E05: Per-frame (60 Hz) interactive pocket computer cursor & actions. */
static void im_pocket_step(uint8_t joy_mask)
{
    uint16_t hx;
    uint8_t y;
    uint16_t beep = 0u;
    uint8_t drag = (uint8_t)(im_state.pocket_ui == 2u);

    if (im_state.pocket_ui == 0u) {
        im_pocket_open();
        return;
    }
    if (drag != 0u) {
        im_move_cursor(joy_mask, 0x29u, 0x64u, 0xb3u, 0xcau);
    } else {
        im_move_cursor(joy_mask, 0x0eu, 0xa2u, 0xb0u, 0xe6u);
    }
    hx = (uint16_t)(im_spr_get_x(4u) >> 1);
    y = im_sprites.y[4];

    if ((joy_mask & IM_JOY_FIRE) == 0u) {
        im_state.fire_held = 0u;
        return;
    }
    if (im_state.fire_held != 0u) return;
    im_state.fire_held = 1u;

    if (drag != 0u) {
        uint8_t dst = (y < 0xb8u) ? 0u : (y >= 0xc5u) ? 3u : 0xffu;
        if (dst != 0xffu) {
            if (hx < 0x32u) {
            } else if (hx >= 0x44u && hx < 0x4eu) {
                ++dst;
            } else if (hx >= 0x5fu) {
                dst = (uint8_t)(dst + 2u);
            } else {
                dst = 0xffu;
            }
        }
        if (dst == 0xffu) return;
        if (dst == im_state.pocket_drag) {
            im_state.pocket_ui = 1u;
            im_state.pocket_drag = 0xffu;
            im_sprites.image[4] = 0x10u;
            im_sprites.color[4] = 0x01u;
            im_pocket_sync_frame();
            beep = 0x968bu;
        } else if (dst == 0u || dst == 3u) {
            beep = 0x2cc1u;
        } else {
            uint8_t res;
            if (im_state.slot_occupied[dst] != 0u) im_pocket_save_undo(dst);
            res = im_pocket_combine_slots(dst, im_state.pocket_drag);
            if (res == IM_COMBINE_COLOR_MISMATCH || res == IM_COMBINE_OVERLAP) {
                im_state.memory_slot = 0xffu;
                beep = 0x2cc1u;
            } else {
                im_state.pocket_ui = 1u;
                im_state.pocket_drag = 0xffu;
                im_sprites.image[4] = 0x10u;
                im_sprites.color[4] = 0x01u;
                if (res == IM_COMBINE_SOLVED) {
                    im_state.selected_slot = 0xffu;
                    im_state.pocket_scroll = 0u;
                    im_pocket_refresh_tray();
                    beep = 0xc8f3u;
                } else {
                    beep = 0x968bu;
                }
                im_pocket_sync_frame();
            }
        }
    } else if (hx >= 0x84u) {
        uint8_t col = (hx < 0x8cu) ? 0u : (hx >= 0x90u && hx < 0x98u) ? 1u : (hx >= 0x9cu) ? 2u : 0xffu;
        uint8_t s = im_state.selected_slot;
        if (col == 0xffu) return;
        if (y >= 0xb1u && y < 0xc1u) {
            if (s >= IM_PIECE_SLOTS) {
                beep = 0x2cc1u;
            } else {
                beep = 0xc8f3u;
                if (col == 0u) {
                    im_flip_piece_h(s);
                    (void)im_check_puzzle_solved(s);
                } else if (col == 1u) {
                    im_flip_piece_v(s);
                    (void)im_check_puzzle_solved(s);
                } else {
                    im_pocket_save_undo(s);
                    im_zero144(im_piece_work + im_mul144(s));
                    im_state.slot_occupied[s] = 0u;
                    im_state.selected_slot = 0xffu;
                    im_pocket_sync_frame();
                }
            }
        } else if (y >= 0xc9u && y < 0xd9u) {
            if (col == 0u) {
                im_pocket_close();
                return;
            } else if (col == 1u) {
                uint8_t ms = im_state.memory_slot;
                if (ms < IM_PIECE_SLOTS) {
                    im_copy144(im_piece_work + im_mul144(ms), im_pair_used);
                    im_state.slot_occupied[ms] = 1u;
                    im_state.selected_slot = ms;
                    im_state.memory_slot = 0xffu;
                    im_pocket_sync_frame();
                    beep = 0xc8f3u;
                } else {
                    beep = 0x2cc1u;
                }
            } else {
                im_state.clock_paused ^= 1u;
                beep = 0xc8f3u;
            }
        } else if (y >= 0xe1u) {
            if (s < IM_PIECE_SLOTS) {
                uint8_t c = (col == 0u) ? 0x05u : (col == 1u) ? 0x07u : 0x03u;
                im_state.slot_color[s] = c;
                im_paint_piece_slot(s, c);
                beep = 0xc8f3u;
            } else {
                beep = 0x2cc1u;
            }
        }
    } else if (hx >= 0x13u && hx < 0x1cu) {
        if (y < 0xbfu) {
            if (im_state.pocket_scroll < 44u &&
                (im_found_pieces[im_state.pocket_scroll + 2u] & 0x80u) == 0u) {
                ++im_state.pocket_scroll;
                im_pocket_refresh_tray();
                beep = 0x6479u;
            } else {
                beep = 0x2cc1u;
            }
        } else if (y >= 0xc8u && y < 0xd7u) {
            if (im_state.pocket_scroll > 0u) {
                --im_state.pocket_scroll;
                im_pocket_refresh_tray();
                beep = 0x6479u;
            } else {
                beep = 0x2cc1u;
            }
        }
    } else if (y < 0xdfu && hx >= 0x28u && hx < 0x7au) {
        uint8_t s = (y < 0xc7u) ? 0u : 3u;
        if (hx < 0x40u) {
        } else if (hx >= 0x48u && hx < 0x60u) {
            ++s;
        } else if (hx >= 0x64u) {
            s = (uint8_t)(s + 2u);
        } else {
            return;
        }
        if (im_state.slot_occupied[s] == 0u) {
            beep = 0x2cc1u;
        } else if (s != 0u && s != 3u && s != im_state.selected_slot) {
            im_state.selected_slot = s;
            im_state.memory_slot = 0xffu;
            im_pocket_sync_frame();
            beep = 0x6479u;
        } else {
            im_state.pocket_drag = s;
            im_state.pocket_ui = 2u;
            im_spr_set_x(4u, im_slot_x[s]);
            im_sprites.y[4] = im_slot_y[s];
            im_sprites.color[4] = im_state.slot_color[s];
            beep = 0x7e97u;
        }
    }
    if (beep != 0u) im_pocket_beep(beep);
}

/* Draw ASCII string (A-Z, 0-9, space) into room charset ($71='A', $8B='0'). */
static void im_end_puts(uint16_t off, const char *txt, uint8_t col)
{
    uint8_t *sp = im_screen + off;
    uint8_t *cp = im_color + off;
    while (*txt != '\0') {
        uint8_t ch = (uint8_t)*txt++;
        uint8_t tile = IM_BLANK_TILE;
        if (ch >= (uint8_t)'A') tile = (uint8_t)(ch + 0x30u);
        else if (ch >= (uint8_t)'0') tile = (uint8_t)(ch + 0x5bu);
        *sp++ = tile;
        *cp++ = col;
    }
}

/* $8468..$84A0 / $B86E..$B9FA: Render final Victory or Time-Up + 6-digit BCD score screen. */
static void im_ending_draw_score(uint8_t won)
{
    uint8_t i;
    uint8_t *sp = im_screen + 421u;
    uint8_t *cp = im_color + 421u;
    im_compute_score();
    im_state.in_room = 1u;
    im_state.charset_sel = 0u;
    im_state.bg_color = 0x00u;
    im_state.bg1_color = 0x0cu;
    im_state.bg2_color = 0x0fu;
    im_sprites.enabled = 0u;
    im_clear_screen();
    im_clear_color();
    im_end_puts(291u, won ? "MISSION ACCOMPLISHED" : "TIME EXPIRED  6 00", won ? 0x05u : 0x02u);
    im_end_puts(414u, "SCORE", 0x07u);
    for (i = 3u; i > 0u; ) {
        uint8_t b = im_state.score_bcd[--i];
        *sp++ = (uint8_t)(0x8bu + (b >> 4));
        *sp++ = (uint8_t)(0x8bu + (b & 0x0fu));
        *cp++ = 0x01u;
        *cp++ = 0x01u;
    }
    im_end_puts(570u, "PRESS FIRE TO PLAY AGAIN", 0x0eu);
}

/* $8401..$84A0 & $AA40..$B8A0: Per-frame ending / timeout / score screen handler. */
static void im_ending_step(uint8_t joy_mask, uint8_t raster)
{
    if (im_state.game_over == 1u) {
        if (im_state.end_timer > 0u) {
            im_state.end_timer = (uint8_t)(im_state.end_timer - 1u);
            if ((im_state.end_timer & 3u) == 0u) {
                im_state.bg_color = (uint8_t)(im_prng(raster) & 0x07u);
            }
            if (im_state.end_timer == 0u) {
                im_ending_draw_score(0u);
                im_state.game_over = 3u;
                im_state.fire_held = 1u;
            }
        }
    } else if (im_state.game_over == 2u) {
        if (im_state.end_timer > 0u) {
            im_state.end_timer = (uint8_t)(im_state.end_timer - 1u);
            if (im_state.end_timer == 0u) {
                im_request_speech(0u);
                im_ending_draw_score(1u);
                im_state.game_over = 3u;
                im_state.fire_held = 1u;
            }
        }
    } else if (im_state.game_over == 3u) {
        if ((joy_mask & IM_JOY_FIRE) == 0u) {
            im_state.fire_held = 0u;
        } else if (im_state.fire_held == 0u) {
            im_state.game_over = 4u;
        }
    }
}

/* Unified 60 Hz frame step for platform adapters (X16, C64, desktop SDL).
 * Advances frame/clock/LFSR, then dispatches elevator or in-room gameplay. */
void im_step_frame(uint8_t joy_mask, uint8_t overlap_mask, uint8_t raster)
{
    im_tick();
    if (im_state.game_over != 0u) {
        im_ending_step(joy_mask, raster);
        if (im_state.game_over == 4u) {
            im_reset(raster);
        }
        return;
    }
    if (im_state.timeout == IM_DEATH_TIMEOUT) {
        im_search_close();
        im_state.elev_motor_on = 0u;
        im_state.robot_plasma = 0u;
        im_state.robot_turn_sfx = 0u;
        im_state.footstep_sfx = 0u;
        im_state.clock_paused = 1u;
        im_state.game_over = 1u;
        im_state.end_timer = 130u;
        im_request_speech(5u);
        return;
    }
    if (im_state.control_req != 0u) {
        if (im_check_control_room() != 0u) {
            im_search_close();
            im_state.robot_plasma = 0u;
            im_state.robot_turn_sfx = 0u;
            im_state.footstep_sfx = 0u;
            im_state.clock_paused = 1u;
            im_state.game_over = 2u;
            im_state.end_timer = 195u;
            return;
        }
        im_state.control_req = 0u;
    }
    if (im_state.in_room == 0u) {
        if (im_state.pocket_req != 0u || im_state.pocket_ui != 0u) {
            im_pocket_step(joy_mask);
            return;
        }
        if ((im_state.frame & 1u) == 0u) {
            im_elevator_step(joy_mask, raster);
            if (im_state.elev_moving == 0u) {
                im_agent_step(joy_mask, raster);
            }
        }
    } else if (im_state.terminal_req == 0u) {
        if (im_state.room_mode == 0x11u || im_state.room_mode == 0x1bu) {
            im_simon_ambient_tick(raster);
        }
        if (im_state.simon_req != 0u || im_state.simon_state != 0u) {
            im_simon_step(joy_mask, raster);
            return;
        }
        if (im_state.timeout != 0u && im_state.timeout != 0xffu) {
            if (im_state.death_timer == 0u) {
                im_search_close();
                im_state.robot_plasma = 0u;
                im_state.robot_turn_sfx = 0u;
                im_state.footstep_sfx = 0u;
                if (im_state.timeout == IM_DEATH_FALL) {
                    im_sprites.enabled &= 0xf1u;
                    im_request_speech(7u);
                    im_state.death_timer = 220u;
                    im_state.death_vol = 0u;
                } else {
                    /* $9610..$966B: 34f ($0F/$0C) + 34f ($01/$0B) + 66f pixel
                     * disintegration ($01/$0B) + 6f blank before respawn (~2.33s). */
                    im_state.death_timer = 140u;
                    im_state.death_vol = (uint8_t)(im_prng(raster) & 0x07u);
                }
            } else if (im_state.death_timer == 1u) {
                im_agent_respawn();
                im_state.death_timer = 0u;
                im_state.death_vol = 5u;
            } else {
                im_state.death_timer = (uint8_t)(im_state.death_timer - 1u);
                if (im_state.timeout != IM_DEATH_FALL) {
                    if (im_state.death_timer > 6u) {
                        uint8_t c0 = (im_state.death_timer > 106u) ? 0x0fu : 0x01u;
                        uint8_t c1 = (im_state.death_timer > 106u) ? 0x0cu : 0x0bu;
                        if ((im_state.death_timer & 1u) != 0u) {
                            uint8_t t = c0;
                            c0 = c1;
                            c1 = t;
                        } else {
                            /* $975E/$97C4: re-roll $D418 volume (0..7) every 2 frames (~30 Hz). */
                            im_state.death_vol = (uint8_t)(im_prng(raster) & 0x07u);
                        }
                        im_sprites.color[1] = c0;
                        im_sprites.color[2] = c1;
                        im_sprites.color[3] = c1;
                    } else {
                        im_sprites.enabled &= 0xf1u;
                        im_state.death_vol = 0u;
                    }
                }
            }
            return;
        }
        im_robot_ai_tick(raster);
        im_orb_ai_tick();
        im_check_room_collision(overlap_mask);
        if (im_state.timeout == 0u) {
            if (im_state.search_popup != 0u) {
                /* Active furniture search runs at 60 Hz ($98A3: jsr sub_7f6b). */
                (void)im_search_step(joy_mask);
            } else if ((im_state.frame & 1u) == 0u) {
                im_room_step(joy_mask, raster);
            }
        }
    } else {
        im_terminal_step(joy_mask);
    }
}

/* Compile-time platform hardware adapter bindings (<cc8b_hw.h>).
 * Default no-op / input fallbacks are bound once here so every core and
 * staging function below stays completely #ifdef-free. Whole-program dead-code
 * elimination strips unused staging functions and shadow buffers automatically
 * when a target adapter links directly against im_boot/im_frame. */
static inline uint8_t im_hw_default_actions(uint8_t player)
{
    uint8_t j = im_input.joy_mask;
    uint8_t a = 0u;
    (void)player;
    if ((j & IM_JOY_UP) != 0u) a |= EB_ACTION_UP;
    if ((j & IM_JOY_DOWN) != 0u) a |= EB_ACTION_DOWN;
    if ((j & IM_JOY_LEFT) != 0u) a |= EB_ACTION_LEFT;
    if ((j & IM_JOY_RIGHT) != 0u) a |= EB_ACTION_RIGHT;
    if ((j & IM_JOY_FIRE) != 0u) a |= EB_ACTION_PRIMARY;
    return a;
}

#ifndef EB_HW_ACTIONS
#define EB_HW_ACTIONS im_hw_default_actions
#endif
#ifndef EB_HW_SPRITE_OVERLAP
#define EB_HW_SPRITE_OVERLAP(group) ((void)(group), im_input.overlap_mask)
#endif
#ifndef EB_HW_TILE_WRITE
#define EB_HW_TILE_WRITE(cell, code) ((void)(cell), (void)(code))
#endif
#ifndef EB_HW_COLOR_WRITE
#define EB_HW_COLOR_WRITE(cell, col) ((void)(cell), (void)(col))
#endif
#ifndef EB_HW_SPRITE_WRITE
#define EB_HW_SPRITE_WRITE(slot, x, y, img, pal) \
    ((void)(slot), (void)(x), (void)(y), (void)(img), (void)(pal))
#endif
#ifndef EB_HW_SPRITE_FLAGS
#define EB_HW_SPRITE_FLAGS(slot, flags) ((void)(slot), (void)(flags))
#endif
#ifndef EB_HW_SPRITES_CLEAR
#define EB_HW_SPRITES_CLEAR() ((void)0)
#endif
#ifndef EB_HW_VOICE_WRITE
#define EB_HW_VOICE_WRITE(ch, wave, step, vol) \
    ((void)(ch), (void)(wave), (void)(step), (void)(vol))
#endif
#ifndef EB_HW_VOICE_PULSE
#define EB_HW_VOICE_PULSE(ch, width) ((void)(ch), (void)(width))
#endif
#ifndef EB_HW_VOICE_ENVELOPE
#define EB_HW_VOICE_ENVELOPE(ch, a, d, s, r) \
    ((void)(ch), (void)(a), (void)(d), (void)(s), (void)(r))
#endif
#ifdef EB_HW_VOICE_GATE
static CC8B_BSS uint8_t im_hw_gate_state[3];

static void im_hw_emit_gate(uint8_t ch, uint8_t on)
{
    if (im_hw_gate_state[ch] != on) {
        im_hw_gate_state[ch] = on;
        EB_HW_VOICE_GATE(ch, on);
    }
}
#else
#define im_hw_emit_gate(ch, on) ((void)(ch), (void)(on))
#endif

static CC8B_BSS uint8_t im_hw_screen_synced;
static CC8B_BSS uint8_t im_hw_tile_shadow[IM_SCREEN_BYTES];
static CC8B_BSS uint8_t im_hw_color_shadow[IM_SCREEN_BYTES];

static inline uint8_t im_hw_read_actions(void)
{
    uint8_t a = EB_HW_ACTIONS(0u);
    uint8_t j = 0u;
    if ((a & EB_ACTION_UP) != 0u) j |= IM_JOY_UP;
    if ((a & EB_ACTION_DOWN) != 0u) j |= IM_JOY_DOWN;
    if ((a & EB_ACTION_LEFT) != 0u) j |= IM_JOY_LEFT;
    if ((a & EB_ACTION_RIGHT) != 0u) j |= IM_JOY_RIGHT;
    if ((a & EB_ACTION_PRIMARY) != 0u) j |= IM_JOY_FIRE;
    return j;
}

void im_hw_stage_screen(void)
{
    uint8_t row;
    uint16_t cell = 0u;
    uint16_t target = 0u;
    uint8_t full = (uint8_t)(im_hw_screen_synced == 0u);
    for (row = 0u; row < IM_SCREEN_ROWS; ++row) {
        uint8_t column;
        for (column = 0u; column < IM_SCREEN_COLS; ++column) {
            uint8_t tile = im_screen[cell];
            uint8_t color = im_color[cell];
            if (full != 0u || tile != im_hw_tile_shadow[cell]) {
                im_hw_tile_shadow[cell] = tile;
                EB_HW_TILE_WRITE(target, tile);
            }
            if (full != 0u || color != im_hw_color_shadow[cell]) {
                im_hw_color_shadow[cell] = color;
                EB_HW_COLOR_WRITE(target, color);
            }
            ++cell;
            ++target;
        }
        /* Skip hardware padding once per row. Both planes share target. */
        target += TILE_STRIDE - IM_SCREEN_COLS;
    }
    im_hw_screen_synced = 1u;
}

void im_hw_stage_sprites(void)
{
    uint8_t slot;
    if (im_sprites.enabled == 0u) {
        EB_HW_SPRITES_CLEAR();
        return;
    }
    for (slot = 0u; slot < IM_SPRITE_COUNT; ++slot) {
        uint8_t bit = im_bit_mask[slot];
        uint8_t visible = (uint8_t)((im_sprites.enabled & bit) != 0u);
        uint8_t flags = 0u;
        if (visible != 0u) {
            uint16_t sx = im_spr_get_x(slot);
            uint8_t pal = (uint8_t)(im_sprites.color[slot] & 0x0fu);
            EB_HW_SPRITE_WRITE(slot, sx, im_sprites.y[slot],
                               im_sprites.image[slot], pal);
            flags = EB_SPRITE_VISIBLE;
            if ((im_sprites.flip_x & bit) != 0u) flags |= EB_SPRITE_FLIP_X;
            if ((im_sprites.expand_x & bit) != 0u) flags |= EB_SPRITE_DOUBLE_X;
            if ((im_sprites.expand_y & bit) != 0u) flags |= EB_SPRITE_DOUBLE_Y;
            if ((im_sprites.multicolor & bit) != 0u) flags |= EB_SPRITE_MULTICOLOR;
        } else {
            EB_HW_SPRITE_WRITE(slot, 0u, 0u, 0u, 0u);
        }
        EB_HW_SPRITE_FLAGS(slot, flags);
    }
}

/* Publish the three shapes, pulse widths, envelopes, and pitches before
 * changing any gates. Matches C64 SID voices 0..2 ($85B3, $8E77, $9220..$9288). */
void im_hw_stage_audio(void)
{
    uint8_t g0 = 0u;
    uint8_t g1 = 0u;
    uint8_t g2 = 0u;
    if (im_state.death_timer != 0u) {
        EB_HW_VOICE_WRITE(0u, EB_WAVE_NONE, 0u, 0u);
        if (im_state.timeout != IM_DEATH_FALL && im_state.death_timer > 6u) {
            /* $979A..$97D6: Electrocution sizzle (Voice 1 narrow pulse + Voice 2
             * high-freq noise, modulated by 30 Hz random $D418 volume 0..7). */
            g1 = 1u;
            g2 = 1u;
            EB_HW_AUDIO_VOLUME(im_state.death_vol);
            EB_HW_VOICE_WRITE(1u, EB_WAVE_PULSE, 0x0400u, 15u);
            EB_HW_VOICE_PULSE(1u, 0x0f00u);
            EB_HW_VOICE_ENVELOPE(1u, 0u, 0u, 15u, 0u);
            EB_HW_VOICE_WRITE(2u, EB_WAVE_NOISE, 0xe000u, 10u);
            EB_HW_VOICE_ENVELOPE(2u, 0u, 0u, 7u, 0u);
        } else {
            EB_HW_AUDIO_VOLUME(0u);
            EB_HW_VOICE_WRITE(1u, EB_WAVE_NONE, 0u, 0u);
            EB_HW_VOICE_WRITE(2u, EB_WAVE_NONE, 0u, 0u);
        }
        im_hw_emit_gate(0u, g0);
        im_hw_emit_gate(1u, g1);
        im_hw_emit_gate(2u, g2);
        EB_HW_AUDIO_COMMIT();
        return;
    }
    EB_HW_AUDIO_VOLUME(5u);
    if (im_state.simon_freq != 0u) {
        /* $A929..$A9F7: Simon-Says 3-octave shimmering pulse chime. */
        uint16_t f = im_state.simon_freq;
        uint16_t pw = (uint16_t)((uint16_t)((im_state.frame & 0x0fu) | 0x08u) << 8);
        g0 = 1u;
        g1 = 1u;
        g2 = 1u;
        EB_HW_VOICE_WRITE(2u, EB_WAVE_PULSE, f, 15u);
        EB_HW_VOICE_PULSE(2u, pw);
        EB_HW_VOICE_ENVELOPE(2u, 5u, 8u, 0u, 0u);
        EB_HW_VOICE_WRITE(1u, EB_WAVE_PULSE, (uint16_t)(f >> 1), 15u);
        EB_HW_VOICE_PULSE(1u, pw);
        EB_HW_VOICE_ENVELOPE(1u, 5u, 10u, 0u, 0u);
        EB_HW_VOICE_WRITE(0u, EB_WAVE_PULSE, (uint16_t)(f >> 2), 15u);
        EB_HW_VOICE_PULSE(0u, pw);
        EB_HW_VOICE_ENVELOPE(0u, 5u, 10u, 0u, 0u);
        im_hw_emit_gate(0u, g0);
        im_hw_emit_gate(1u, g1);
        im_hw_emit_gate(2u, g2);
        EB_HW_AUDIO_COMMIT();
        return;
    }
    if (im_state.elev_motor_on != 0u) {
        uint8_t jitter = (uint8_t)(im_state.lfsr_a >> 2);
        uint16_t lo = (im_state.lfsr_a & 1u) ? 0x0080u : 0x0000u;
        uint16_t fa = (uint16_t)(((uint16_t)(im_state.elev_pitch_a ^ jitter) << 8) | lo);
        uint16_t fb = (uint16_t)(((uint16_t)(im_state.elev_pitch_b ^ jitter) << 8) | lo);
        g0 = 1u;
        g1 = 1u;
        EB_HW_VOICE_WRITE(0u, EB_WAVE_SAW, fa, 15u);
        EB_HW_VOICE_ENVELOPE(0u, 0u, 0u, 8u, 15u);
        EB_HW_VOICE_WRITE(1u, EB_WAVE_NOISE, fb, 15u);
        EB_HW_VOICE_ENVELOPE(1u, 0u, 0u, 8u, 15u);
    } else {
        if (im_state.in_room != 0u && im_state.jump_state == 0xffu &&
            (im_state.robot_list_end & 0x80u) == 0u && im_state.terminal_req == 0u) {
            uint16_t hum_step = (uint16_t)((uint16_t)(im_state.lfsr_b >> 1) << 8);
            g0 = 1u;
            EB_HW_VOICE_WRITE(0u, EB_WAVE_PULSE, hum_step, 8u);
            EB_HW_VOICE_PULSE(0u, 0x0800u);
            EB_HW_VOICE_ENVELOPE(0u, 0u, 0u, 4u, 0u);
        } else {
            EB_HW_VOICE_WRITE(0u, EB_WAVE_NONE, 0u, 0u);
        }
        if (im_state.robot_turn_sfx != 0u) {
            uint16_t turn_step = (uint16_t)((uint16_t)((uint8_t)((im_state.lfsr_a << 1) ^ 0x20u)) << 8);
            g1 = 1u;
            EB_HW_VOICE_WRITE(1u, EB_WAVE_TRIANGLE, turn_step, 8u);
            EB_HW_VOICE_ENVELOPE(1u, 0u, 0u, 4u, 0u);
        } else {
            EB_HW_VOICE_WRITE(1u, EB_WAVE_NONE, 0u, 0u);
        }
    }
    if (im_state.sfx_timer != 0u && im_state.sfx_freq != 0u) {
        /* $3F87: Pocket computer short triangle click/beep on Voice 2. */
        g2 = 1u;
        EB_HW_VOICE_WRITE(2u, EB_WAVE_TRIANGLE, im_state.sfx_freq, 15u);
        EB_HW_VOICE_ENVELOPE(2u, 0u, 0u, 15u, 0u);
    } else if (im_state.robot_plasma != 0u) {
        uint16_t pw = (uint16_t)((uint16_t)(im_state.frame >> 4) << 8);
        g2 = 1u;
        EB_HW_VOICE_WRITE(2u, EB_WAVE_PULSE, 0x0404u, 15u);
        EB_HW_VOICE_PULSE(2u, pw);
        EB_HW_VOICE_ENVELOPE(2u, 0u, 0u, 12u, 0u);
    } else if (im_state.footstep_sfx != 0u) {
        uint16_t foot_step = ((im_state.elev_dir & 0x80u) != 0u) ? 0x861eu : 0xc8f3u;
        g2 = 1u;
        EB_HW_VOICE_WRITE(2u, EB_WAVE_NOISE, foot_step, 10u);
        EB_HW_VOICE_ENVELOPE(2u, 0u, 5u, 3u, 9u);
    } else {
        EB_HW_VOICE_WRITE(2u, EB_WAVE_NONE, 0u, 0u);
    }
    im_hw_emit_gate(0u, g0);
    im_hw_emit_gate(1u, g1);
    im_hw_emit_gate(2u, g2);
    EB_HW_AUDIO_COMMIT();
}

void im_hw_frame(void)
{
    uint8_t joy = im_hw_read_actions();
    uint8_t overlap = EB_HW_SPRITE_OVERLAP(0u);
    if (im_state.terminal_req != 0u && im_input.term_opt < 3u) {
        (void)im_terminal_exec(im_input.term_opt);
        im_input.term_opt = 0xffu;
    }
    im_step_frame(joy, overlap, im_input.raster);
    im_hw_stage_screen();
    im_hw_stage_sprites();
    im_hw_stage_audio();
}

/* $38D2..$3A14: Cold boot initialization of game state, tables, and mission. */
void im_reset(uint8_t raster)
{
    uint8_t *p = (uint8_t *)&im_state;
    uint8_t *end = p + sizeof(im_state);
    uint8_t *sp = (uint8_t *)&im_sprites;
    uint8_t *send = sp + sizeof(im_sprites);
    uint16_t i;

    while (p != end) {
        *p++ = 0u;
    }
    while (sp != send) {
        *sp++ = 0u;
    }
    im_hw_screen_synced = 0u;
    /* Release each voice that was sounding before a warm restart. */
    im_hw_emit_gate(0u, 0u);
    im_hw_emit_gate(1u, 0u);
    im_hw_emit_gate(2u, 0u);
    EB_HW_AUDIO_STOP(IM_SPEECH_LANE);
    im_state.corr_row[0] = 0xffu;
    im_state.corr_row[1] = 0xffu;
    im_state.lfsr_a = 0x01u;
    im_state.lfsr_b = 0x01u;
    im_state.cursor_col_init = 0x02u;
    im_state.cursor_row_init = 0x02u;
    im_state.speed_val = 0x03u;
    im_state.agent_pose = 0x0eu;
    im_state.elev_dir = 0x80u;
    im_state.bg_color = 0x0cu;
    im_state.bg1_color = 0x02u;
    im_state.bg2_color = 0x0au;
    im_state.room_spr_en = 0xcfu;
    im_state.clock_hour = 0x12u;
    im_state.orb_active = 0xffu;
    im_state.robot_list_end = 0xffu;
    im_state.selected_slot = 0xffu;
    im_state.memory_slot = 0xffu;
    im_state.search_idx = 0xffu;
    im_found_pieces[0] = 0xffu;

    for (i = 0u; i < 400u; ++i) {
        im_pocket_screen[i] = im_pocket_screen_init[i];
    }
    im_init_bitrev();
    im_clear_screen();
    im_clear_color();
    im_sprite_defaults();
    for (i = 0u; i < IM_WORK_BYTES; ++i) {
        im_piece_work[i] = 0u;
    }

    im_generate_complex(raster);
    im_reset_pocket_digits();
    im_draw_elevator_screen(raster);
    im_draw_top_cap();
    im_setup_elevator_sprites();
    im_init_mission(raster);
    im_draw_intro_backdrop(raster);
    im_draw_pocket_chrome();
    im_clear_pocket_window();
    im_draw_minimap();

    /* Position agent standing inside the elevator cab (sprites 1..3) and enable
     * cab (0), agent (1..3), minimap cursor (6), and elevator cable (7). */
    im_state.agent_x_lo[0] = 0xacu;
    im_state.agent_x_lo[1] = 0xacu;
    im_state.agent_x_lo[2] = 0xacu;
    im_state.agent_y[0] = 0x6au;
    im_state.agent_y[1] = 0x5eu;
    im_state.agent_y[2] = 0x73u;
    im_state.agent_x_msb = 0x00u;
    im_agent_sync_sprites();
    im_sprites.enabled = 0xcfu;
}

/* Zero-argument entry points for 6502/65C02 platform adapters (X16, C64). */
void im_boot(void)
{
    im_input.term_opt = 0xffu;
    im_reset(im_input.raster);
    /* The adapter delivers one logical tick per source frame. */
    EB_HW_DISPLAY_VBLANK(1u);
}

void im_frame(void)
{
    if (im_state.terminal_req != 0u && im_input.term_opt < 3u) {
        (void)im_terminal_exec(im_input.term_opt);
        im_input.term_opt = 0xffu;
    }
    im_step_frame(im_input.joy_mask, im_input.overlap_mask, im_input.raster);
}
