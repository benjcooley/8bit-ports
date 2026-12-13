; Native 65816 timer 0 interrupt. Mix the board music, digital effect and
; analog movement lanes at 8.4 kHz while the C game runs independently.
.setcpu "65816"
.segment "CODE"

; The cc8b linker starts at $40. Each lane here keeps its 24-bit sample
; address, loop flag, end offset and restart offset in eight bytes.
song = $20
effect = $28
movement = $30
mixed = $38
requests = $ba00
table = $e400
levels = $e500
io_page = $01
pending = $d660
both = $d608
left = $d600
right = $d610

.a8
.i16
.macro mix lane, index
.local advance, done, load, finished, restart
    lda requests+index
    beq advance
    stz requests+index
    cmp #$ff
    bne load
    stz lane+2
    bra done
load:
    rep #$20
    .a16
    and #$00ff
    tax
    lda table,x
    sta lane
    sta lane+6
    lda table+2,x
    sta lane+2
    lda table+4,x
    sta lane+4
    sep #$20
    .a8
advance:
    lda lane+2
    beq done
    lda [lane]
    clc
    adc mixed
    sta mixed
    ldx lane
    inx
    stx lane
    cpx lane+4
    bne done
    lda lane+3
    bne restart
    stz lane+2
    bra done
restart:
    ldx lane+6
    stx lane
done:
.endmacro

; Hardware restores the interrupted accumulator and index widths on RTI.
; The CLUT uploader can temporarily switch I/O pages at any time.
irq:
    rep #$30
    .a16
    pha
    phx
    sep #$20
    .a8
    lda io_page
    pha
    stz io_page
    lda #$10
    sta pending
    ; Emit the previous sum before decoding any new commands. The
    ; attenuators see a steady sample interval on a three-voice attack.
    rep #$20
    .a16
    lda mixed
    and #$00ff
    asl
    tax
    sep #$20
    .a8
    lda #$e2
    sta both
    lda levels,x
    sta left
    lda levels+1,x
    sta right
    ; Each signed lane is bounded by 42, so the total fits in a byte.
    stz mixed
    mix song, 0
    mix effect, 1
    mix movement, 2
    pla
    sta io_page
    rep #$30
    .a16
    plx
    pla
    rti
