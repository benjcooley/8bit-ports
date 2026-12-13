; Run from the ports checkout with cc65. sim65 executes the real 65C02
; envelope code with VERA registers backed by ordinary memory.
;   mkdir -p build
;   ca65 -t sim65c02 c64/shared/test_x16_sid_psg.s -o build/gates.o
;   cl65 -t sim65c02 build/gates.o -o build/gates
;   sim65 -x 200000 build/gates

.export _main
.import __MAIN_LAST__
.include "x16_sid_psg.s"
.assert __MAIN_LAST__ <= sid_env_val, lderror, "Test image overlaps envelope RAM"

.segment "DATA"
C64_SID_REGS:
    .repeat 3
        ; Attack +28, decay -63, sustain 32, release -9 per tick.
        .byte 0, 0, 0, 0, $20, $40, $84
    .endrepeat
    .byte 0, 0, 0, 15

.segment "RODATA"
voice_offset: .byte 0, 7, 14
; Hold both levels, retrigger during release, then let the voice go idle.
gate:  .byte 0,  1,  1,  1,  1,  1,  0,  0,  1,  0,  0,  0, 0, 0, 0
stage: .byte 0,  1,  1,  2,  3,  3,  4,  4,  1,  4,  4,  4, 4, 0, 0
level: .byte 0, 28, 56, 63, 32, 32, 23, 14, 42, 33, 24, 15, 6, 0, 0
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
    lda gate,y
    ora #$20
    ldy voice_offset,x
    sta C64_SID_REGS+4,y
    jsr c64_sid_x16_update
    ply
    plx
    lda sid_prev_gate,x
    cmp gate,y
    bne @fail
    lda sid_env_stage,x
    cmp stage,y
    bne @fail
    lda sid_env_val,x
    cmp level,y
    bne @fail
    iny
    cpy #ticks
    bne @tick
    dex
    bpl @voice
    lda #0
    tax
    rts
@fail:
    ; Return the one-based tick of the first mismatch.
    tya
    inc a
    ldx #0
    rts
