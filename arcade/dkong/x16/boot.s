; Self-contained BASIC SYS launcher. The compressed input and the expanded
; game overlap, so stage whole pages in RAM banks 1 onward before decoding.
.setcpu "65C02"
.include "payload.inc"
bank = $00
src = $22
dst = $24
back = $26
base = $0a00

.segment "LOADADDR"
    .word $0801
.segment "STARTUP"
    .word basic_end, 10
    .byte $9e, "2061", 0
basic_end:
    .word 0
    sei
    cld
    ldx #$ff
    txs
    stz $01
    stz $9f26
    stz $9f25
    lda #1
    sta $9f29                  ; VGA, both layers and sprites hidden
    jsr rewind
    jsr reset_output
    ldx #PACKED_PAGES
    ldy #0
copy:
    lda (dst),y
    sta (src),y
    iny
    bne copy
    inc dst+1
    jsr next_page
    dex
    bne copy

    ; The tile and sprite set occupies the same temporary buffer as the
    ; resident image. Install it in VERA before expanding the second block.
    jsr rewind
    jsr unpack
    stz $9f20
    stz $9f21
    lda #$10
    sta $9f22
    jsr reset_output
    ldx #VIDEO_PAGES
    ldy #0
upload:
    lda (dst),y
    sta $9f23
    iny
    bne upload
    inc dst+1
    dex
    bne upload
    jsr unpack
    stz bank
    jmp base

rewind:
    lda #1
    sta bank
    stz src
window:
    lda #$a0
    sta src+1
    rts
next_page:
    inc src+1
    lda src+1
    cmp #$c0
    bne :+
    inc bank
    bra window
:   rts

; X and Y are the token length and output index during a copy.
read:
    lda (src)
    inc src
    bne :+
    pha
    jsr next_page
    pla
:   rts
reset_output:
    stz dst
    lda #>base
    sta dst+1
    rts

; Zero ends a block. Positive tokens are literal lengths. Negative
; tokens copy 3..130 bytes from an earlier offset in this same block.
unpack:
    jsr reset_output
token:
    jsr read
    tax
    beq done
    ldy #0
    txa
    bmi match
literal:
    jsr read
    sta (dst),y
    iny
    dex
    bne literal
    bra advance
match:
    and #$7f
    clc
    adc #3
    tax
    jsr read
    sta back
    jsr read
    clc
    adc #>base
    sta back+1
repeat:
    lda (back),y
    sta (dst),y
    iny
    dex
    bne repeat
advance:
    tya
    clc
    adc dst
    sta dst
    bcc token
    inc dst+1
    bra token
done:
    rts

.segment "PACKED"
    .incbin "payload.bin"
