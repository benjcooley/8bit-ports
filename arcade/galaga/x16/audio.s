; One oscillator per arcade voice plus one noise channel for fighter loss.
; The caller keeps RAM bank 8 selected for the two sound ticks each frame.
.setcpu "65C02"
.export audio_init, audio_stop, audio_publish
.import audio_instrument, audio_pitch, audio_volume, audio_playing, audio_blast

addr_l = $9f20
addr_m = $9f21
addr_h = $9f22
data0  = $9f23
ctrl   = $9f25

; audio.py puts the PSG tables where the other adapters keep wave data.
gains      = $a100              ; 8 instruments x 16 levels
shapes     = $a300
blast_gain = $a320
pitch_lo   = $a400
pitch_hi   = $a500
level      = $3b

.segment "CODE"
.proc select_psg
    stz ctrl
    lda #$c0
    sta addr_l
    lda #$f9
    sta addr_m
    lda #$11
    sta addr_h
    rts
.endproc

audio_init:
audio_stop:
    jsr select_psg
    ldx #64
:   stz data0
    dex
    bne :-
    rts

.proc audio_publish
    jsr select_psg
    ldx #0
voice:
    lda audio_volume,x
    beq rest
    ldy audio_pitch,x
    beq rest                    ; zero WSG pitch holds a DC level
    sta level
    lda pitch_lo,y
    sta data0
    lda pitch_hi,y
    sta data0
    lda audio_playing,x
    bne normal
    lsr level                   ; quieter formation pulse behind the music
normal:
    lda audio_instrument,x
    and #7
    tay
    asl
    asl
    asl
    asl
    ora level
    phx
    tax
    lda gains,x
    plx
    sta data0
    lda shapes,y
    sta data0
    bra advance
rest:
    ; Like the desktop mixer, freeze phase on a rest. Disabling both
    ; stereo outputs resets a VERA oscillator, so use zero gain instead.
    stz data0
    stz data0
    lda #$c0
    sta data0
    stz data0
advance:
    inx
    cpx #3
    bne voice

blast:
    ; Match the three noise update rates of the desktop sound circuit.
    ldy audio_blast
    ldx #0
    cpy #49
    bcc :+
    inx
    cpy #69
    bcc :+
    inx
:   lda noise_lo,x
    sta data0
    lda noise_hi,x
    sta data0
    lda blast_gain,y
    sta data0
    lda #$c0
    sta data0
    rts
.endproc

.segment "RODATA"
; round(48,000 / period * 131,072 * 512 / 25,000,000), periods 28,14,7
noise_lo: .lobytes 4602, 9204, 18407
noise_hi: .hibytes 4602, 9204, 18407
