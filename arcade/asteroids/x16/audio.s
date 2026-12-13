; Asteroids effects at one update per display tick. The game sends six
; byte latches. Separate noise voices keep a rock hit from cancelling a
; ship explosion on the same tick. Gate lengths follow the desktop port.
; Pitch, amplitude and VERA noise rates approximate the analogue circuits.
;
; IRQs masked, FX disabled. Clobbers A, X, Y and VERA address generator 0.
; The six stereo voices occupy $1f9c0..$1f9d7. No zero page is reserved.
.setcpu "65C02"
.import ast_audio_events
.export audio_init, audio_tick, audio_pause, audio_stop

addr_l = $9f20
addr_m = $9f21
addr_h = $9f22
data0  = $9f23
ctrl   = $9f25
psg    = $c0

thrust = 0
shot   = 1
rock   = 2
ship   = 3
bonus  = 4
beat   = 5
voices = 6

.segment "BSS"
state:
remaining: .res voices
target:    .res voices
playing:   .res voices
changing:  .res 1
state_size = * - state

.segment "RODATA"
; PSG step = round(hertz * 2^17 / 48828.125).
triangle = $bf
noise    = $c0
initial:
    .word 1262                 ; dark thrust noise, 470 Hz
    .byte 0, noise
    .word 0                    ; shot sweeps down with each tick
    .byte 0, triangle
    .word 0                    ; rock noise depends on size
    .byte 0, noise
    .word 2684                 ; ship breakup, 1000 Hz
    .byte 0, noise
    .word 8053                 ; extra ship, 3000 Hz
    .byte 0, triangle
    .word 0                    ; alternating heartbeat
    .byte 0, triangle
.assert * - initial = 4 * voices, error, "Incomplete PSG voice table"

; The 1050 to 150 Hz sweep sampled at each frame's midpoint, in reverse.
shot_pitch:
    .repeat 16, tick
        .word 478 + 151 * tick
    .endrepeat
rock_pitch: .word 16106,8053,4027    ; 6000, 3000 and 1500 Hz noise clocks
beat_pitch: .byte 188,236            ; 70 and 88 Hz
beat_level: .byte 6,18,30,42

; Nearest PSG gain for each linear amplitude from 0/63 through 63/63.
; Include both stereo gates only for audible samples.
gain:
    .byte $00,$c2,$c4,$cb,$d0,$d3,$d7,$d9,$db,$dd,$df,$e1,$e2,$e4,$e5,$e6
    .byte $e7,$e8,$e9,$ea,$eb,$ec,$ed,$ee,$ee,$ef,$f0,$f0,$f1,$f2,$f2,$f3
    .byte $f3,$f4,$f4,$f5,$f5,$f6,$f6,$f7,$f7,$f8,$f8,$f8,$f9,$f9,$fa,$fa
    .byte $fa,$fb,$fb,$fb,$fc,$fc,$fc,$fd,$fd,$fd,$fe,$fe,$fe,$fe,$ff,$ff

.segment "CODE"

; Silence before clearing a running timeline. A cold start calls
; audio_init directly, since the previous BSS contents may be garbage.
audio_stop:
    jsr audio_pause
audio_init:
    ldx #state_size-1
:   stz state,x
    dex
    bpl :-
    jsr consume
    jsr select_psg
    lda #psg
    sta addr_l
    ldx #0
:   lda initial,x
    sta data0
    inx
    cpx #4*voices
    bne :-
    ; Silence any channels left running by a previous application.
:   stz data0
    inx
    cpx #64
    bne :-
    rts

select_psg:
    stz ctrl
    lda #$f9
    sta addr_m
    lda #$11                   ; bank 1, advance one byte
    sta addr_h
    rts

consume:
    ldx #voices-1
:   stz ast_audio_events,x
    dex
    bpl :-
    rts

audio_tick:
    jsr select_psg
    ldx #0
    lda ast_audio_events+thrust
    beq :+
    ldx #14
:   stx target+thrust

    lda ast_audio_events+shot
    beq :+
    lda #16
    sta remaining+shot
:   stz target+shot
    lda remaining+shot
    beq blast
    dec remaining+shot
    dec a
    asl
    tax
    clc
    adc remaining+shot
    adc #2                     ; 3 * (ticks left) + 2
    sta target+shot
    lda #psg+4*shot
    sta addr_l
    lda shot_pitch,x
    sta data0
    lda shot_pitch+1,x
    sta data0

blast:
    lda ast_audio_events+rock
    beq breakup
    ; A small rock has the brightest sound. Map sizes 1, 2, 4 to
    ; byte offsets 0, 2, 4 in the table of little-endian pitch words.
    cmp #4
    bcc :+
    lda #4
:   and #6
    tax
    lda #psg+4*rock
    sta addr_l
    lda rock_pitch,x
    sta data0
    lda rock_pitch+1,x
    sta data0
    lda #63
    sta remaining+rock
breakup:
    lda ast_audio_events+ship
    beq :+
    lda #63
    sta remaining+ship
:   ldx #ship
:   lda remaining,x
    sta target,x
    beq :+
    dec remaining,x
:   dex
    cpx #rock
    beq :--

    lda ast_audio_events+bonus
    beq :+
    lda #88
    sta remaining+bonus
:   stz target+bonus
    lda remaining+bonus
    beq heartbeat
    dec remaining+bonus
    lda remaining+bonus
    and #4                     ; 87..84 on, 83..80 off, eleven pulses
    beq heartbeat
    lda #24
    sta target+bonus

heartbeat:
    lda ast_audio_events+beat
    beq :+
    dec a
    and #1
    tax
    lda #psg+4*beat
    sta addr_l
    lda beat_pitch,x           ; high byte stays zero
    sta data0
    lda #4
    sta remaining+beat
:   stz target+beat
    lda remaining+beat
    beq :+
    dec remaining+beat
    ldx remaining+beat
    lda beat_level,x
    sta target+beat
:   jsr consume
    bra present

; Pause alone preserves the timers. The next tick resumes unfinished
; sounds, without reissuing any shot or award.
audio_pause:
    jsr select_psg
    ldx #voices-1
:   stz target,x
    dex
    bpl :-

; Step up to two linear units toward each target per pass. Keep the
; oscillator running across retriggers and release before closing its
; stereo gates. A steady frame needs no volume writes.
present:
    ldx #voices-1
:   lda playing,x
    cmp target,x
    bne begin
    dex
    bpl :-
    rts
begin:
    lda #$31                   ; bank 1, stride four to the next volume
    sta addr_h
ramp:
    stz changing
    lda #psg+2
    sta addr_l
    ldx #0
channel:
    lda playing,x
    cmp target,x
    beq write
    bcc rise
    dec a
    cmp target,x
    beq store
    dec a
    bra update
rise:
    inc a
    cmp target,x
    beq store
    inc a
update:
    inc changing
store:
    sta playing,x
write:
    tay
    lda gain,y
    sta data0
    inx
    cpx #voices
    bne channel
    lda changing
    bne ramp
    rts
