; Self-contained BASIC SYS launcher. The compressed input and the expanded
; game overlap, so stage whole pages in RAM banks 1 onward before decoding.
.setcpu "65C02"
.include "payload.inc"
bank = $00
src = $22
dst = $24
back = $26
control = $28
block = $29
base = $0a00
.export unpack, base
.exportzp src, dst
.assert PACKED_PAGES <= (DATA_BANK-1)*32, error, "Packed input overlaps read-only data bank"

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

    ; Decompress each independent graphics block to fixed RAM. Upload
    ; the verified page range before reusing the buffer for the next one.
    jsr rewind
    stz block
next_block:
    jsr unpack
    ldx block
    stz $9f20
    lda vram_mid,x
    sta $9f21
    lda vram_high,x
    sta $9f22
    lda vram_pages,x
    tax
    jsr reset_output
    ldy #0
upload:
    lda (dst),y
    sta $9f23
    iny
    bne upload
    inc dst+1
    dex
    bne upload
    inc block
    lda block
    cmp #VIDEO_BLOCKS
    bcc next_block

.if DATA_PAGES > 0
    ; Optional read-only tables for the game. Restore the stream bank
    ; before unpacking the final block, the resident executable.
    jsr unpack
    lda bank
    pha
    lda #DATA_BANK
    sta bank
    stz back
    lda #$a0
    sta back+1
    jsr reset_output
    ldx #DATA_PAGES
    ldy #0
install:
    lda (dst),y
    sta (back),y
    iny
    bne install
    inc dst+1
    inc back+1
    dex
    bne install
    pla
    sta bank
.endif
    jsr unpack
    lda #DATA_BANK
    sta bank
    jmp base

.include "uploads.inc"
.include "unpack.inc"

.segment "PACKED"
    .incbin "payload.bin"
