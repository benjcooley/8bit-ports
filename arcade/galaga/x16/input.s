; Poll once before galaga_frame with IRQs masked, both banks at zero.
; The core reads a packed credit counter and active-high action bits.
; Debit one cabinet event per frame so the core observes each coin
; before the corresponding Start, even on very short keyboard taps.
.setcpu "65C02"

.import galaga_front
.export input_init, input_tick, input_exit, input_restart, input_credits, input_actions

I2C_READ_BYTE = $fec6
JOYSTICK_SCAN = $ff53
JOYSTICK_GET  = $ff56
SMC_DEVICE    = $42
SMC_KEYCODE   = $07
WAIT_START    = 2

event         = $38
events_left   = $39
pad           = $3a

; EB_ACTION_LEFT, EB_ACTION_RIGHT and EB_ACTION_PRIMARY in cc8b_hw.h.
LEFT  = $02
RIGHT = $08
FIRE  = $10
queue_size = 16

.segment "RODATA"
keys:
    .byte 79, 89, 61, 31, 33       ; Left, Right, Space, A, D
action_count = * - keys
    .byte 6, 48, 2, 43, 3          ; 5, C, 1, Enter, 2
restart_key = * - keys
    .byte 20, 110                  ; R, Escape
key_count = * - keys
actions:
    .byte LEFT, RIGHT, FIRE, LEFT, RIGHT
costs:
    .byte 0, 0, 1, 1, 2            ; zero adds a coin
dpad:
    .byte 0, RIGHT, LEFT, LEFT | RIGHT

.segment "BSS"
input_actions: .res 1
input_credits: .res 1
input_exit:    .res 1
input_restart: .res 1
held:          .res key_count
last_pad:      .res 1
exit_hold:     .res 1
head:          .res 1
queued:        .res 1
switches:      .res queue_size
state_size = * - input_actions

.segment "CODE"
.proc input_init
    ldx #state_size-1
:   stz input_actions,x
    dex
    bpl :-
    rts
.endproc

.proc enqueue
    ldx queued
    cpx #queue_size
    bcs full
    tay
    txa
    clc
    adc head
    and #queue_size-1
    tax
    tya
    sta switches,x
    inc queued
full:
    rts
.endproc

.proc input_tick
    stz input_actions
    stz input_restart
    ; Bound I2C polling. Latch each make before consuming its break.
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
    ldx #key_count-1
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
    bne consumed                    ; typematic repeat
    cpx #action_count
    bcs cabinet
    lda actions,x
    sta held,x
    tsb input_actions
    bra consumed
cabinet:
    inc held,x
    cpx #restart_key
    beq restart
    bcs exit
    lda costs-action_count,x
    jsr enqueue
    bra consumed
restart:
    inc input_restart
    bra consumed
exit:
    inc input_exit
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
    eor #$ff                        ; active-low first SNES byte
    sta pad
    and #3
    tay
    lda dpad,y
    ora input_actions
    ldy #action_count-1
:   ora held,y                     ; aliases stay independent
    dey
    bpl :-
    sta input_actions
    cpx #$80                        ; A in second byte, B and Y in first
    bcc fire
    lda pad
    and #$c0
    beq pad_switches
fire:
    lda #FIRE
    tsb input_actions

pad_switches:
    txa
    eor #$ff
    and #$40                        ; X starts two players
    sta event
    lda pad
    and #$30                        ; Select and Start take priority
    ora event
    tay
    lda last_pad
    eor #$ff
    sty last_pad
    and last_pad                    ; only newly pressed switches
    sta event
    and #$30
    tax
    lda pad
    and #$30
    beq released
    cmp #$30
    beq chord
    lda exit_hold
    bne lock                        ; ignore staggered chord release
    txa
    beq dispatch
    cmp #$20
    beq coin
    lda #1
    bra send
coin:
    lda #0
    bra send
chord:
    lda exit_hold
    bmi dispatch
    inc exit_hold
    lda exit_hold
    cmp #60
    bcc dispatch
    inc input_exit
lock:
    lda #$80
    sta exit_hold
    bra dispatch
released:
    stz exit_hold
    lda event
    beq dispatch
    lda #2
send:
    jsr enqueue

dispatch:
    lda queued
    beq done
    dec queued
    ldx head
    txa
    inc a
    and #queue_size-1
    sta head
    lda switches,x
    beq credit
    ldy galaga_front                ; first field is galaga_front.mode
    cpy #WAIT_START
    bne done
    lda input_credits
    cmp switches,x
    bcc done
    sed                             ; CMP left carry set for SBC
    sbc switches,x
    bra save
credit:
    lda input_credits
    cmp #$99
    bcs done
    sed                             ; CMP left carry clear for ADC
    adc #1
save:
    cld
    sta input_credits
done:
    rts
.endproc
