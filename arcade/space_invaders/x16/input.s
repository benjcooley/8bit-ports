; Poll at most four SMC transitions. Latch short taps even if a make and
; its matching break are read during the same frame.
.setcpu "65C02"
.export input_tick, buttons, restart, quit, paused
I2C_READ_BYTE = $fec6
JOYSTICK_SCAN = $ff53
JOYSTICK_GET  = $ff56
event = $38
left_to_read = $39

.segment "RODATA"
keys:
    .byte 79,89,61,31,33        ; Left Right Space A D
    .byte 6,48,2,43             ; 5 C 1 Return
pause_key = * - keys
    .byte 26,20,110             ; P R Escape
key_count = * - keys
mask: .byte 1,2,4,1,2,8,8,16,16
directions: .byte 0,2,1,3

.segment "BSS"
buttons: .res 1
restart: .res 1
quit:    .res 1
paused:  .res 1
held:    .res key_count
chord:   .res 1

.segment "CODE"
.proc input_tick
    stz buttons
    lda #4
    sta left_to_read
poll:
    ldx #$42
    ldy #7
    jsr I2C_READ_BYTE
    bcs sample
    cmp #0
    beq sample
    sta event
    and #$7f
    ldx #key_count-1
:   cmp keys,x
    beq found
    dex
    bpl :-
    bra next
found:
    bit event
    bmi release
    lda held,x
    bne next
    cpx #pause_key
    bcs command
    lda mask,x
    sta held,x
    tsb buttons
    bra next
command:
    inc held,x
    cpx #pause_key
    bne :+
    lda paused
    eor #1
    sta paused
    bra next
:   cpx #pause_key+1
    bne :+
    inc restart
    bra next
:   inc quit
    bra next
release:
    stz held,x
next:
    dec left_to_read
    bne poll
sample:
    jsr JOYSTICK_SCAN
    lda #1
    jsr JOYSTICK_GET
    eor #$ff
    sta event
    and #3
    tay
    lda directions,y
    ora buttons
    ldy #pause_key-1
:   ora held,y
    dey
    bpl :-
    sta buttons
    cpx #$80                    ; A, B or Y
    bcc fire
    lda event
    and #$c0
    beq cabinet
fire:
    lda #4
    tsb buttons
cabinet:
    lda event
    and #$30
    beq neutral
    cmp #$30
    beq exit_hold
    ldx chord
    bne done
    cmp #$20                    ; Select = credit, Start = start
    lda #16
    bcc :+
    lsr
:   tsb buttons
done:
    rts
neutral:
    stz chord
    rts
exit_hold:
    inc chord
    lda chord
    cmp #60
    bcc done
    inc quit
    rts
.endproc
