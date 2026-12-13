; Run from the ports checkout with cc65. sim65 executes the real 65C02
; envelope code with VERA registers backed by ordinary memory.
;   mkdir -p build
;   for bank in 0 1; do for pulse in 0 1; do
;     ca65 -t sim65c02 -D TEST_VOICE_BANK=$bank -D TEST_GATE_RELEASED=$pulse \
;       c64/shared/test_x16_sid_psg.s -o build/gates.o &&
;     cl65 -t sim65c02 build/gates.o -o build/gates &&
;     sim65 -x 200000 build/gates || exit 1
;   done; done

.export _main
.import __MAIN_LAST__
.ifndef TEST_VOICE_BANK
TEST_VOICE_BANK = 0
.endif
.ifndef TEST_GATE_RELEASED
TEST_GATE_RELEASED = 0
.endif
.if TEST_GATE_RELEASED
C64_GATE_RELEASED = pending
.endif
.if TEST_VOICE_BANK
C64_VOICE_BANK = fixture
.else
C64_SID_REGS = fixture
.endif
.include "x16_sid_psg.s"
.assert __MAIN_LAST__ <= sid_env_val, lderror, "Test image overlaps envelope RAM"

.segment "DATA"
fixture:
    .repeat 3
        ; Attack +28, decay -63, sustain 32, release -9 per tick.
        .byte $00, $20, $C0, $05
.if TEST_VOICE_BANK
        .byte 2, 0, $40, $84
.else
        .byte $20, $40, $84
.endif
    .endrepeat
.if !TEST_VOICE_BANK
    .byte 0, 0, 0
.endif
    .byte $AF                ; master volume masks off the high nibble
.if TEST_GATE_RELEASED
pending: .byte 0, 0, 0
.endif

.segment "RODATA"
; Use the caller's offsets independently of the shim's layout constants.
.if TEST_VOICE_BANK
gate_offset: .byte 5, 13, 21
last_wave = fixture + 20
wave: .byte 0, 1, 2, 4, 8
.else
gate_offset: .byte 4, 11, 18
last_wave = fixture + 18
wave: .byte 0, $10, $20, $40, $80
.endif
; No wave, triangle, saw, pulse ($5C0 >> 6), noise.
psg_wave: .byte 0, $80, $40, $17, $C0
; Hold both levels, retrigger during release, then let the voice go idle.
.if TEST_GATE_RELEASED
; The sixth tick has an off/on pulse from sustain. Then a real falling
; edge, a repeated off, and a normal retrigger during release.
pulse: .byte 0,  0,  0,  0,  0,  1,  1,  1,  0,  0,  0,  0,  0,  0, 0, 0, 0
gate:  .byte 0,  1,  1,  1,  1,  1,  0,  0,  1,  0,  0,  0,  0,  0, 0, 0, 0
stage: .byte 0,  1,  1,  2,  3,  1,  4,  4,  2,  4,  4,  4,  4,  4, 4, 4, 0
level: .byte 0, 28, 56, 63, 32, 60, 51, 42, 63, 54, 45, 36, 27, 18, 9, 0, 0
.else
gate:  .byte 0,  1,  1,  1,  1,  1,  0,  0,  1,  0,  0,  0, 0, 0, 0
stage: .byte 0,  1,  1,  2,  3,  3,  4,  4,  1,  4,  4,  4, 4, 0, 0
level: .byte 0, 28, 56, 63, 32, 32, 23, 14, 42, 33, 24, 15, 6, 0, 0
.endif
ticks = stage - gate

.segment "CODE"
_main:
    jsr c64_sid_x16_init
    ldx #2
@voice:
    ldy #0
@tick:
    phx
    phy
.if TEST_GATE_RELEASED
    lda pulse,y
    sta pending,x
.endif
    lda gate,y
.if !TEST_VOICE_BANK
    ora #$20
.endif
    ldy gate_offset,x
    sta fixture,y
    jsr c64_sid_x16_update
    ply
    plx
.if TEST_GATE_RELEASED
    lda pending,x
    bne @fail
.endif
    lda sid_prev_gate,x
    cmp gate,y
    bne @fail
    lda sid_env_stage,x
    cmp stage,y
    bne @fail
    lda sid_env_val,x
    cmp level,y
    bne @fail
    lda sid_master
    cmp #15
    bne @fail
    iny
    cpy #ticks
    bne @tick
    dex
    bpl @voice
    ; In sim65, DATA0 retains the final write (voice 2 waveform/duty).
    ldy #4
@wave:
    lda wave,y
    sta last_wave
    phy
    jsr c64_sid_x16_update
    ply
    lda VERA_DATA0
    cmp psg_wave,y
    bne @fail
    dey
    bpl @wave
    lda #0
    tax
    rts
@fail:
    ; Return the one-based tick of the first mismatch.
    tya
    inc a
    ldx #0
    rts
