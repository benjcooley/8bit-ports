; Single-file 65C02 loader. One control bit chooses a literal or a match.
; Control bytes are fetched MSB first at the point their first bit is needed.
; Whole bytes of literal and distance data bypass the control byte.
;
; Input: $30 destination, $32 exact remaining count, binary mode, IRQ off.
; Source reader checks exhaustion, preserves X/Y, restores the output bank.
; Clobbers A/X and $34..$3C. Every match is validated before writing.
.setcpu "65C02"
.segment "BOOTSTRAP"
.export x16_unpack_lz
.import x16_unpack_getbyte, x16_unpack_error

out = $30
left = $32
bits = $34
count = $35
source = $37
start = $39
distance = $3b

; The marker below the last live bit triggers a refill on the next request.
; Return the requested bit in carry. A may change.
.macro read_bit
    .local ready
    asl bits
    bne ready
    jsr refill
ready:
.endmacro

refill:
    jsr x16_unpack_getbyte
    sec
    rol
    sta bits
    rts

x16_unpack_lz:
    lda #$80
    sta bits
    lda out
    sta start
    lda out+1
    sta start+1
next:
    lda left
    ora left+1
    bne :+
    rts
:   read_bit
    bcs match

    jsr x16_unpack_getbyte
    sta (out)
    inc out
    bne :+
    inc out+1
:   lda left
    bne :+
    dec left+1
:   dec left
    bra next

; Distance minus one: 00 = 5 bits, 01 = byte, 10 = 3 bits then
; a byte, 11 = two bytes high first. 0xffff would wrap to zero.
match:
    stz distance+1
    read_bit
    bcs far
    read_bit
    bcs low_byte
    ldx #5
    jsr small
    bra have_low
far:
    read_bit
    bcs high_byte
    ldx #3
    jsr small
    bra have_high
high_byte:
    jsr x16_unpack_getbyte
have_high:
    sta distance+1
low_byte:
    jsr x16_unpack_getbyte
have_low:
    sta distance
    inc distance
    bne :+
    inc distance+1
    beq invalid
:   lda out
    sec
    sbc start
    tax
    lda out+1
    sbc start+1
    cmp distance+1
    bcc invalid
    bne valid
    cpx distance
    bcc invalid
valid:
    lda out
    sec
    sbc distance
    sta source
    lda out+1
    sbc distance+1
    sta source+1

; Length minus one, starting with an implicit one. A zero control bit
; appends one data bit. A one ends the number. Shortest match is 2.
    lda #1
    sta count
    stz count+1
length_loop:
    read_bit
    bcs length_ready
    read_bit
    rol count
    rol count+1
    bcc length_loop
invalid:
    jmp x16_unpack_error
length_ready:
    inc count
    bne :+
    inc count+1
    beq invalid
:   lda left
    sec
    sbc count
    tax
    lda left+1
    sbc count+1
    bcc invalid
    stx left
    sta left+1

; Copy forward so a short pattern can repeat within its own run.
copy:
    lda (source)
    sta (out)
    inc source
    bne :+
    inc source+1
:   inc out
    bne :+
    inc out+1
:   lda count
    bne :+
    dec count+1
:   dec count
    lda count
    ora count+1
    bne copy
    jmp next

small:
    stz distance
:   read_bit
    rol distance
    dex
    bne :-
    lda distance
    rts
