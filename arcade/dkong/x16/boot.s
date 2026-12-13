; Self-contained BASIC SYS launcher. The compressed input and the expanded
; game overlap, so stage whole pages in RAM banks 1 onward before decoding.
.setcpu "65C02"
.include "payload.inc"
bank = $00
src = $22
dst = $24
back = $26
control = $28
base = $0a00
.export unpack, base
.exportzp src, dst
.assert PACKED_PAGES <= (PCM_BANK-1)*32, error, "Packed input overlaps PCM bank"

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

    ; All three blocks share the output area. Move art to VERA and sound
    ; to a dedicated RAM bank before expanding the resident game there.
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
    lda bank
    pha
    lda #PCM_BANK
    sta bank
    stz back
    lda #$a0
    sta back+1
    jsr reset_output
    ldx #PCM_PAGES
    ldy #0
sound:
    lda (dst),y
    sta (back),y
    iny
    bne sound
    inc dst+1
    inc back+1
    dex
    bne sound
    pla
    sta bank

    jsr unpack
    stz bank
    jmp base

.include "../../../shared/x16/unpack.inc"

.segment "PACKED"
    .incbin "payload.bin"
