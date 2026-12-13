; Asteroids cabinet controls. Call once per VSYNC, including while paused.
; The foreground loop owns the keyboard with IRQs masked and bank zero
; available to the KERNAL. No interrupt or keyboard hooks are installed.
.setcpu "65C02"

.export input_init, input_tick
.export buttons, exit_request, restart_request, pause_request

I2C_READ_BYTE = $FEC6
JOYSTICK_SCAN = $FF53
JOYSTICK_GET  = $FF56
SMC_DEVICE    = $42
SMC_KEYCODE   = $07

event       = $38
events_left = $39
pad         = $3A

; These are the logical input bits accepted by asteroid_update().
LEFT       = $01
RIGHT      = $02
THRUST     = $04
FIRE       = $08
HYPERSPACE = $10
COIN       = $20
START      = $40
START_TWO  = $80

.segment "RODATA"
; One held slot per key, including aliases. Releasing A should not
; cancel a simultaneous Left Arrow press.
keys:
    .byte 79, 89, 83, 61, 36,  6,  2, 43    ; Left, Right, Up, Space, H, 5, 1, Enter
    .byte 3                                 ; 2 starts alternating play
    .byte 31, 33, 18, 44, 57               ; A, D, W, Left Shift, Right Shift
action_count = * - keys
    .byte 110, 20, 26                      ; Esc, R, P match the request order below
key_count = * - keys
actions:
    .byte LEFT, RIGHT, THRUST, FIRE, HYPERSPACE, COIN, START, START
    .byte START_TWO
    .byte LEFT, RIGHT, THRUST, HYPERSPACE, HYPERSPACE
.assert * - actions = action_count, error, "Missing action for SMC key"
; KERNAL D-pad bits 0..3 are Right, Left, Down, Up. Ignore Down.
dpad:
    .byte 0,2,1,3, 0,2,1,3, 4,6,5,7, 4,6,5,7

.segment "BSS"
buttons:         .res 1
exit_request:    .res 1
restart_request: .res 1
pause_request:   .res 1
held:            .res key_count
previous_x:      .res 1
exit_hold:       .res 1
state_size = * - buttons

.segment "CODE"
.proc input_init
    ldx #state_size - 1
:   stz buttons,x
    dex
    bpl :-
    rts
.endproc

.proc input_tick
    stz buttons
    stz exit_request
    stz restart_request
    stz pause_request
    ; Bound I2C work in a busy frame. Keep presses in the current frame
    ; even if the matching key release arrives during the same poll.
    ldx #4
    stx events_left
next_key:
    ldx #SMC_DEVICE
    ldy #SMC_KEYCODE
    jsr I2C_READ_BYTE
    bcs sample_pad
    cmp #0
    beq sample_pad
    sta event
    and #$7f
    ldx #key_count - 1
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
    bne consumed                    ; Ignore typematic repeats.
    cpx #action_count
    bcs request
    lda actions,x
    sta held,x
    tsb buttons
    bra consumed
request:
    lda #1
    sta held,x
    sta exit_request - action_count,x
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
    eor #$ff                         ; Active-low SNES buttons.
    sta pad
    and #$0f
    tay
    lda dpad,y
    ora buttons
    ldy #action_count - 1
:   ora held,y
    dey
    bpl :-
    sta buttons

    ; Port 1, first byte B = fire and Y = hyperspace.
    bit pad
    bpl :+
    lda #FIRE
    tsb buttons
:   bvc :+
    lda #HYPERSPACE
    tsb buttons
:   txa                              ; Second byte A = thrust, X = pause.
    bmi :+
    lda #THRUST
    tsb buttons
:   txa
    eor #$ff
    and #$40
    tay
    beq :+
    lda previous_x
    bne :+
    lda #1
    sta pause_request
:   sty previous_x

    ; Hold Select + Start for one second to exit. After either a partial
    ; or completed chord, wait for both buttons to come up. A staggered
    ; release must not add a credit or start a game.
    lda pad
    and #$30
    beq released
    cmp #$30
    beq chord
    ldx exit_hold
    bne lock
    cmp #$20
    beq coin
    lda #START
    tsb buttons
    rts
coin:
    lda #COIN
    tsb buttons
    rts
released:
    stz exit_hold
    rts
chord:
    lda exit_hold
    bmi done
    inc exit_hold
    lda exit_hold
    cmp #60
    bcc done
    lda #1
    sta exit_request
lock:
    lda #$80
    sta exit_hold
done:
    rts
.endproc
