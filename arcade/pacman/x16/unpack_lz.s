; Raw LZ4 block decoder for the single-file Commander X16 bootstrap.
;
; Entry: SEI, D=0, destination RAM bank selected; $30/$31 output pointer,
;        $32/$33 exact output size (0..65535). Output remains in this bank.
; Reader: x16_unpack_getbyte returns A, preserves X/Y and the selected RAM
;         bank, and traps on compressed-input exhaustion. It owns $22..$2F.
; Exit: remaining size zero, output pointer advanced; A/X/Y and $34..$3C
;       clobbered. No work RAM, self modification, KERNAL or C calls.
;
; A token is LLLLMMMM. Nibble15 adds extension bytes until one is below255.
; Literals precede the little-endian match offset. Match length is M+4.
; A block may end on its final literal or match. Root checks compressed size.
; Invalid offsets, oversized runs and 16-bit length overflow trap before the
; offending run writes. Forward byte copies deliberately allow overlap.

.setcpu "65C02"
.segment "BOOTSTRAP"
.export x16_unpack_lz
.import x16_unpack_getbyte, x16_unpack_error

lz_out = $30
lz_left = $32
lz_token = $34
lz_count = $35
lz_source = $37
lz_start = $39
lz_offset = $3B

x16_unpack_lz:
    lda lz_out
    sta lz_start
    lda lz_out+1
    sta lz_start+1
next_token:
    lda lz_left
    ora lz_left+1
    beq finished
    jsr x16_unpack_getbyte
    sta lz_token
    lsr
    lsr
    lsr
    lsr
    jsr read_length
    jsr reserve_output
    lda lz_count
    ora lz_count+1
    beq literals_done
literal:
    jsr x16_unpack_getbyte
    jsr put_byte
    bne literal
literals_done:
    lda lz_left
    ora lz_left+1
    beq finished
    jsr x16_unpack_getbyte
    sta lz_offset
    jsr x16_unpack_getbyte
    sta lz_offset+1
    ora lz_offset
    beq invalid

    ; Compare offset with bytes produced, not raw pointer ordering: the
    ; subtraction also works when a caller's output pointer wraps at $FFFF.
    lda lz_out
    sec
    sbc lz_start
    tax
    lda lz_out+1
    sbc lz_start+1
    cmp lz_offset+1
    bcc invalid
    bne offset_valid
    cpx lz_offset
    bcc invalid
offset_valid:
    lda lz_out
    sec
    sbc lz_offset
    sta lz_source
    lda lz_out+1
    sbc lz_offset+1
    sta lz_source+1
    lda lz_token
    and #15
    jsr read_length
    lda lz_count
    clc
    adc #4
    sta lz_count
    bcc match_length_ready
    inc lz_count+1
    beq invalid
match_length_ready:
    jsr reserve_output
match:
    lda (lz_source)
    inc lz_source
    bne :+
    inc lz_source+1
:   jsr put_byte
    bne match
    bra next_token
finished:
    rts
invalid:
    jmp x16_unpack_error

; Input A=token nibble, output count16. The extension byte is retained in X
; so testing for another255 does not depend on the accumulated length's low byte.
read_length:
    sta lz_count
    stz lz_count+1
    cmp #15
    bne length_done
extension:
    jsr x16_unpack_getbyte
    tax
    clc
    adc lz_count
    sta lz_count
    bcc :+
    inc lz_count+1
    beq invalid
:   txa
    cmp #255
    beq extension
length_done:
    rts

; Reserve the entire run first. Unsigned word subtraction rejects count>left.
reserve_output:
    lda lz_left
    sec
    sbc lz_count
    tax
    lda lz_left+1
    sbc lz_count+1
    bcc invalid
    stx lz_left
    sta lz_left+1
    rts

; Store A, advance output and decrement count. Z tells both copy loops when
; their run is complete. Calls never enter with count0.
put_byte:
    sta (lz_out)
    inc lz_out
    bne :+
    inc lz_out+1
:   lda lz_count
    bne :+
    dec lz_count+1
:   dec lz_count
    lda lz_count
    ora lz_count+1
    rts
