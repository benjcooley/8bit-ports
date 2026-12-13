; Recreate the desktop effect gates with eight VERA oscillators.
; A counter at zero writes silence every tick, including after restart.
.setcpu "65C02"
.import shot_ticks, hit_ticks, loss_ticks, step_ticks
.import fleet_note, flyby, fall_ticks, bonus_ticks
.export audio_stop, audio_tick

data = $9f23
triangle = $bf
noise = $c0

.segment "RODATA"
.include "audio.inc"
.segment "BSS"
phase: .res 1

.segment "CODE"
.proc select_psg
    stz $9f25
    lda #$c0
    sta $9f20
    lda #$f9
    sta $9f21
    lda #$11
    sta $9f22
    rts
.endproc

.proc audio_stop
    jsr select_psg
    ldx #64
:   stz data
    dex
    bne :-
    rts
.endproc

.macro tone low, high, gain
    lda low,x
    sta data
    lda high,x
    sta data
    lda gain,x
    sta data
    lda #triangle
    sta data
.endmacro

.macro hiss freq, gain
    lda #<freq
    sta data
    lda #>freq
    sta data
    lda gain,x
    sta data
    lda #noise
    sta data
.endmacro

.macro advance timer
    lda timer
    beq :+
    dec timer
:
.endmacro

.proc audio_tick
    jsr select_psg
    ldx shot_ticks
    tone shot_lo, shot_hi, shot_gain
    hiss 18790, spray_gain
    advance shot_ticks
    ldx hit_ticks
    tone hit_lo, hit_hi, hit_gain
    advance hit_ticks
    ldx loss_ticks
    hiss 4602, loss_gain
    advance loss_ticks

    ldx fleet_note
    lda fleet_lo,x
    sta data
    lda fleet_hi,x
    sta data
    ldx step_ticks
    lda march_gain,x
    sta data
    lda #triangle
    sta data
    advance step_ticks

    ; A falling whistle replaces a flyby. The separate noise channel
    ; fades with the same counter as the whistle.
    ldx fall_ticks
    bne whistle
    lda flyby
    beq whistle
    ldy phase
    lda saucer_lo,y
    sta data
    lda saucer_hi,y
    sta data
    lda #steady_gain
    sta data
    lda #triangle
    sta data
    iny
    cpy #10
    bcc :+
    ldy #0
:   sty phase
    bra spray
whistle:
    tone fall_lo, fall_hi, fall_gain
spray:
    hiss 18790, debris_gain
    advance fall_ticks
    ldx bonus_ticks
    lda bonus_lo,x
    sta data
    lda bonus_hi,x
    sta data
    txa
    beq :+
    lda #steady_gain
    dec bonus_ticks
:   sta data
    lda #triangle
    sta data
    rts
.endproc
