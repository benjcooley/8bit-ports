; Timer 0 owns the seven cursors in direct page $18..$33. The foreground
; publishes single-byte commands at $34..$3f. cc8b starts at $40.
.setcpu "65816"
.segment "CODE"
cursor = $18
stop = $26
command = $34
bias = $3c
publish = $3e
hold = $3f
pending = $d660
both = $d608
left = $d600
right = $d610
samples = $030000
levels = $03f000

; Keep the native IRQ vector at $4004 as startup grows.
jmp initialize
nop

; Preserve both halves of A and X even if the interrupted instruction
; was part of a native word operation. Y and the data bank stay intact.
irq:
    rep #$30
    .a16
    .i16
    pha
    phx
    sep #$20
    .a8
    lda #$10
    sta pending
    lda hold
    rep #$20
    .a16
    beq mix
    lda #0
    jmp output
mix:
    ; Slew the two attenuators into their AC-coupled midpoint when
    ; the first sound starts. An immediate transition produces a pop.
    lda bias
    beq :+
    sec
    sbc #4
    sta bias
:
    .repeat 7, voice
        ldx cursor + voice * 2
        beq :++
        clc
        adc f:samples,x
        inx
        inx
        cpx stop + voice * 2
        bne :+
        .if voice = 4
            ; The passing saucer is a seamless one-second loop.
            pha
            lda f:samples + 8 * 2
            tax
            pla
        .else
            ldx #0
        .endif
:       stx cursor + voice * 2
:
    .endrepeat
output:
    and #$07ff
    asl
    tax
    sep #$20
    .a8
    ; Reset periodic noise before a high bit can reach either output.
    ; The two volume latches now act as one mono DAC.
    lda #$e2
    sta both
    lda f:levels,x
    sta left
    lda f:levels+1,x
    sta right
    lda publish
    bne :+
    jmp restore
:
    stz publish
    ; New cues start on the next sample. The game never writes a cursor.
    .repeat 7, voice
        lda command + voice
        beq :++
        stz command + voice
        cmp #11
        bne :+
        ldx #0
        stx cursor + voice * 2
        bra :++
:       rep #$20
        .a16
        and #$ff
        asl
        tax
        lda f:samples,x
        sta cursor + voice * 2
        lda f:samples+2,x
        sta stop + voice * 2
        sep #$20
        .a8
:
    .endrepeat
restore:
    rep #$30
    .a16
    plx
    pla
    rti

; Enter in reset mode, with 8-bit registers. Mask the timer before
; touching any page or vector, then clear the seven cursor pairs, stops,
; command mailboxes and control bytes. Clear cc8b's direct page and
; the entire two-page BSS reservation as well.
.a8
.i8
initialize:
    sei
    stz $01
    lda #$ff
    sta $d66c
    sta $d66d
    sta $d66e
    stz $d650
    ldx #$18
:   stz $00,x
    inx
    cpx #$f0
    bne :-
    ldx #0
:   stz $0200,x
    stz $0300,x
    inx
    bne :-
    cli
    jmp BOOT
