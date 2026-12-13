; Commander X16 keyboard and pad adapter for the upright cabinet ports.
; The main loop owns VSYNC with IRQs masked. Poll the SMC for raw press
; and release events so walking, climbing and jumping remain independent.
; ROM bank 0, KERNAL work RAM and RAM bank 0 must be available. The
; joystick calls restore the caller's RAM bank before returning.

.setcpu "65C02"

.export dk_input_init, dk_input_tick, dk_input_stop
.export dk_input_buttons, dk_input_system, dk_input_exit, dk_input_restart

I2C_READ_BYTE = $FEC6
JOYSTICK_SCAN = $FF53
JOYSTICK_GET  = $FF56
SMC_DEVICE    = $42
SMC_KEYCODE   = $07
event         = $38
events_left   = $39
pad           = $3A

; Internal mask. Bits 0..4 already match the game's IN0.
RIGHT = $01
LEFT  = $02
UP    = $04
DOWN  = $08
JUMP  = $10
COIN  = $20
START_ONE = $40
START_TWO = $80

.segment "RODATA"
; SMC key numbers, with bit 7 stripped. Each physical key has its own
; held slot, so releasing Enter while 1 is held leaves Start pressed.
keys:    .byte 89, 79, 83, 84, 61, 6, 48, 2, 43, 3
key_count = * - keys
         .byte 20                  ; R has its own edge-triggered slot
actions: .byte RIGHT, LEFT, UP, DOWN, JUMP, COIN, COIN, START_ONE, START_ONE, START_TWO
; SNES D-pad bits 3 and 2 are reversed relative to IN0.
dpad:    .byte 0,1,2,3, 8,9,10,11, 4,5,6,7, 12,13,14,15

.segment "BSS"
dk_input_buttons: .res 1
dk_input_system:  .res 1
dk_input_exit:    .res 1
dk_input_restart: .res 1
exit_hold:        .res 1
start_ticks:      .res 1
start_mask:       .res 1
held:             .res key_count + 1
state_size = * - dk_input_buttons

.segment "CODE"
; No interrupt hooks to undo. Discard held keys on boot and shutdown.
dk_input_init:
dk_input_stop:
    ldx #state_size-1
:   stz dk_input_buttons,x
    dex
    bpl :-
    rts

.proc dk_input_tick
    stz dk_input_restart
    stz dk_input_system
    stz dk_input_buttons
    ; Bound I2C work even when the keyboard FIFO is full. Preserve a
    ; press and release within one frame as a single short tap.
    ldx #4
    stx events_left
next_key:
    ldx #SMC_DEVICE
    ldy #SMC_KEYCODE
    jsr I2C_READ_BYTE
    bcs sample_pad
    cmp #0
    beq sample_pad
    cmp #110                       ; Escape
    bne :+
    inc dk_input_exit
    bra consumed
:   sta event
    and #$7F
    ldx #key_count
find:
    cmp keys,x
    beq found
    dex
    bpl find
    bra consumed
found:
    bit event
    bmi release
    lda held,x
    bne consumed
    cpx #key_count
    bne tap
    inc held,x
    inc dk_input_restart           ; R, one tick on the rising edge
    bra consumed
tap:
    lda actions,x
    sta held,x
    tsb dk_input_buttons
    bra consumed
release:
    stz held,x
consumed:
    dec events_left
    bne next_key

sample_pad:
    jsr JOYSTICK_SCAN
    lda #1
    jsr JOYSTICK_GET
    eor #$FF
    sta pad
    and #$0F
    tay
    lda dpad,y
    ora dk_input_buttons
    ldy #key_count-1
:   ora held,y
    dey
    bpl :-
    sta dk_input_buttons
    ; Active-low A in X bit 7, B and Y in the first pad byte.
    cpx #$80
    bcc jump
    lda pad
    and #$C0
    beq switches
jump:
    lda #JUMP
    tsb dk_input_buttons

switches:
    ; Holding Select + Start for one second exits. Swallow both
    ; switches until release, including staggered releases.
    lda pad
    and #$30
    beq released
    cmp #$30
    beq chord
    ldx exit_hold
    bne cancel
    cmp #$20
    beq pad_coin
    lda #START_ONE
pad_coin:
    tsb dk_input_buttons
    bra cabinet
chord:
    lda exit_hold
    bmi cabinet
    inc exit_hold
    lda exit_hold
    cmp #60
    bcc cabinet
    inc dk_input_exit
cancel:
    lda #$80
    sta exit_hold
    bra cabinet
released:
    stz exit_hold
    ; SNES X (active-low bit 6 in the second byte) starts two players.
    ; Select and Start take priority, including their exit chord.
    txa
    and #$40
    bne cabinet
    lda #START_TWO
    tsb dk_input_buttons
cabinet:
    lda dk_input_buttons
    and #COIN
    asl
    asl
    sta dk_input_system            ; IN2 bit 7
    ; The prompt ignores Start on entry and each eighth redraw frame.
    lda dk_input_buttons
    and #(START_ONE | START_TWO)
    beq :+
    lsr
    lsr
    lsr
    lsr
    sta start_mask
    lda #4
    sta start_ticks
:   lda start_ticks
    beq directions
    dec start_ticks
    lda start_mask
    tsb dk_input_system            ; IN2 bits 2 and 3
directions:
    lda #$E0
    trb dk_input_buttons
    rts
.endproc
