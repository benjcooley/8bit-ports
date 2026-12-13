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

; Inline each read so only a page boundary needs a subroutine call.
.macro next_byte
    .local ready
    lda (src)
    inc src
    bne ready
    pha
    jsr next_page
    pla
ready:
.endmacro

reset_output:
    stz dst
    lda #>base
    sta dst+1
    rts

; Shift a control bit into carry, preserving A. The low sentinel bit
; reaches carry just when the next control byte must be fetched.
.macro next_bit
    .local ready
    asl control
    bne ready
    jsr refill
ready:
.endmacro
refill:
    pha
    next_byte
    sec
    rol
    sta control
    pla
    rts

; See pack() in run.py. Each stream begins on a fresh control byte.
unpack:
    jsr reset_output
    lda #$80
    sta control
token:
    next_bit
    bcs match
    next_byte
    sta (dst)
    inc dst
    bne token
    inc dst+1
    bra token

; 00/01/10/11 select 5/8/11/16 bits of distance minus one. Consume
; any whole bytes directly. A high byte of $ff terminates the block.
match:
    stz back+1
    next_bit
    bcs wide
    next_bit
    bcs low
    lda #$08                  ; marker shifts out after five bits
    jsr field
    bra offset
wide:
    next_bit
    bcs far
    lda #$20                  ; or three high bits before a raw byte
    jsr field
    bra high
far:
    next_byte
    cmp #$ff
    beq done
high:
    sta back+1
low:
    next_byte
offset:
    sta back
    clc                       ; subtract the encoded offset plus one
    lda dst
    sbc back
    sta back
    lda dst+1
    sbc back+1
    sta back+1

    ; The leading one of length minus one is implicit. Each zero
    ; introduces another data bit. The final one ends the count.
    lda #1
length:
    next_bit
    bcs ready
    next_bit
    rol
    bra length
ready:
    tax
    inx                       ; 0 means copy a full 256 bytes
    ldy #0
repeat:
    lda (back),y
    sta (dst),y
    iny
    dex
    bne repeat
    tya
    beq page
    clc
    adc dst
    sta dst
    bcc again
page:
    inc dst+1
again:
    jmp token
done:
    rts
field:
    next_bit
    rol
    bcc field
    rts

.segment "PACKED"
    .incbin "payload.bin"
