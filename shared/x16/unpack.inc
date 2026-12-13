; Read one LZ block from RAM banks 1 onward. The caller supplies base
; (page aligned), bank, src, dst, back and control. Return with src and
; the RAM bank ready for the next block, and dst one past the output.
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

; See pack() in pack.py. Each stream begins on a fresh control byte.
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
