; W65C816, native mode. Timer 0 runs at 10.5 kHz.
; The adapter scales all three 24-bit phase steps to preserve the pitch
; of all three parts, including notes below the PSG tone range.
.setcpu "65816"
.segment "CODE"
phase = $04             ; Three 24-bit phases plus waveform/volume page
step = $10              ; Three 24-bit increments, stride four
staged = $20            ; The C adapter writes the next set of voices here
publish = $2c
pending = $d660
left = $d600
both = $d608
right = $d610

.a16
.i16
audio_irq:
    rep #$30
    pha
    phx
    sep #$20
    .a8
    lda #$10
    sta pending
    .repeat 3, i
        rep #$20
        .a16
        clc
        lda phase+4*i
        adc step+4*i
        sta phase+4*i
        sep #$20
        .a8
        lda phase+4*i+2
        adc step+4*i+2
        sta phase+4*i+2
    .endrepeat
    ; The top phase byte and selected page form an index into bank 3.
    ; The three signed contributions fit in a byte even at full volume.
    ldx phase+2
    lda f:$030000,x
    ldx phase+6
    clc
    adc f:$030000,x
    ldx phase+10
    clc
    adc f:$030000,x
    rep #$20
    .a16
    and #$00ff
    asl
    tax
    sep #$20
    .a8
    ; Reset periodic noise to a known polarity before the shift register
    ; advances. The two mono attenuators make one higher-resolution DAC.
    lda #$e2
    sta both
    lda f:$038000,x
    sta left
    lda f:$038001,x
    sta right

    ; Exchange complete oscillator settings only after the output edge.
    lda publish
    beq resume
    stz publish
    .repeat 3, i
        lda staged+4*i+2
        sta step+4*i+2
        lda staged+4*i+3
        sta phase+4*i+3
    .endrepeat
    rep #$20
    .a16
    .repeat 3, i
        lda staged+4*i
        sta step+4*i
    .endrepeat
resume:
    rep #$30
    plx
    pla
    rti
