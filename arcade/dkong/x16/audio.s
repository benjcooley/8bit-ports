; Native 60 Hz VERA sound adapter. The game owns the sound latches.
; The first two voices form a duet. Independent sweeps, prizes,
; jumps and impacts use one channel each. A/X/Y and $30..33 are scratch.
.setcpu "65C02"
.include "layout.inc"
.export dk_audio_init, dk_audio_tick, dk_audio_stop
.import dk_pcm_init, dk_pcm_stop, dk_walk_play, dk_call_play

stream = $30
addr_l = $9f20
addr_m = $9f21
addr_h = $9f22
data0  = $9f23
ctrl   = $9f25

music  = 0
sweep  = 1
prize  = 2
jump   = 3
impact = 4
voice_count = 5
channels = 6
psg_size = 4 * channels

.segment "BSS"
state:
track:      .res voice_count
cursor:     .res voice_count
remaining:  .res voice_count
last_song:  .res 1
last_coin:  .res 1
attack:     .res 1
psg:        .res psg_size
played:     .res channels
lower:      .res channels
upper:      .res channels
reverse:    .res channels
changed:    .res 1
step:       .res 1
state_size = * - state

.segment "RODATA"
voice_port: .byte 0, 8, 12, 16, 20
; Approximate a linear amplitude ramp on VERA's logarithmic volume scale.
; A silent end point also resets the oscillator after the release.
attenuation:
    .byte 63,59,47,40,35,31,28,26,23,21,19,18,16,15,14,12
    .byte 11,10,9,8,8,7,6,5,4,4,3,2,2,1,1,0
.include "music.inc"

.segment "CODE"
.proc select_psg
    stz ctrl
    lda #$c0
    sta addr_l
    lda #$f9
    sta addr_m
    lda #$11
    sta addr_h
    rts
.endproc

.proc dk_audio_stop
    ldx #psg_size-2
:   stz psg,x
    dex
    dex
    dex
    dex
    bpl :-
    jsr present
    jsr dk_pcm_stop
    jsr select_psg
    ldx #64
clear:
    stz data0
    dex
    bne clear
    rts
.endproc

.proc dk_audio_init
    ldx #state_size-1
clear:
    stz state,x
    dex
    bpl clear
    jsr dk_pcm_init
    jmp dk_audio_stop
.endproc

; A is the track ID, X the destination voice. A zero ID silences it.
.proc start
    sta track,x
    stz cursor,x
    stz remaining,x
    rts
.endproc

; Coin presses can occur before the credit prompt clears NO_CREDITS.
; The demo stays silent, including its own movement and collision cues.
.proc commands
    lda DK_MODE
    cmp #2
    bcs cabinet
    rts
cabinet:
    lda DK_COIN_SOUND
    cmp last_coin
    sta last_coin
    bcc music_latch
    beq music_latch
    ldx #sweep
    lda #16
    jsr start
music_latch:
    lda DK_TUNE
    cmp #13
    bne read_music
    lda DK_TUNE_TICKS
    bne rivet
read_music:
    lda DK_MUSIC
    cmp last_song
    beq cue
    sta last_song
    ldx #music
    jsr start
cue:
    lda DK_TUNE_TICKS
    cmp #3
    bne switches
    lda DK_TUNE
    ldx #music
    cmp #6
    bne trigger
    ldx #sweep
trigger:
    jsr start
    bra switches
rivet:
    ; Hold the backing tune for the three-frame rivet command.
    ldx #music
    lda #0
    sta last_song
    jsr start
    lda DK_TUNE_TICKS
    cmp #2
    bne switches
    ldx #prize
    lda #13
    jsr start
switches:
    lda DK_REWARD_SOUND
    beq footsteps
    cmp #64
    beq footsteps
    cmp #3
    beq footsteps
    lda track+prize
    bne footsteps
    ldx #prize
    lda #13
    jsr start
footsteps:
    ; A three-frame pulse starts one tick after each switch closes.
    lda DK_FOOTSTEP
    cmp #2
    bne jump_cue
    jsr dk_walk_play
jump_cue:
    lda DK_JUMP_SOUND
    cmp #3
    bne thump
    ldx #jump
    lda #19
    jsr start
thump:
    lda DK_IMPACT
    cmp #3
    bne slide
    ldx #impact
    lda #20
    jsr start
slide:
    lda DK_FALL_SOUND
    cmp #3
    bne death
    ldx #sweep
    lda #17
    jsr start
death:
    lda DK_DEATH_SOUND
    cmp #3
    bne done
    ldx #sweep
    lda #18
    jsr start
done:
    rts
.endproc

; Decode a three-byte event. A duet stores a second pitch where an
; effect stores a volume. A zero duration terminates the stream.
.proc advance
    lda track,x
    beq mute
    lda remaining,x
    beq load
    dec remaining,x
    rts
load:
    ldy track,x
    lda track_lo,y
    sta stream
    lda track_hi,y
    sta stream+1
    ldy cursor,x
    lda (stream),y
    bne event
    cpx #music
    bne stop
    lda DK_MUSIC
    beq stop
    ldy #0
    lda (stream),y
    bne event
stop:
    stz track,x
mute:
    ldy voice_port,x
    lda #0
    sta psg+2,y
    cpx #music
    bne done
    stz psg+6
done:
    rts
event:
    dec a
    sta remaining,x
    iny
    lda (stream),y
    cmp #play_call
    bne pitch
    ; The usual track timer spaces the three calls. Leave the duet
    ; silent while VERA drains the sample independently of this loop.
    iny
    iny
    tya
    sta cursor,x
    jsr dk_call_play
    ldx #music
    bra mute
pitch:
    phy
    tay
    lda pitch_lo,y
    pha
    lda pitch_hi,y
    ldy voice_port,x
    sta psg+1,y
    pla
    sta psg,y
    ply
    iny
    lda (stream),y
    iny
    pha
    tya
    sta cursor,x
    pla
    cpx #music
    beq duet
    ldy voice_port,x
    ora #$c0
    sta psg+2,y
    rts
duet:
    tay
    lda pitch_lo,y
    sta psg+4
    lda pitch_hi,y
    sta psg+5
    stz attack
    ldy #$fb
    lda psg
    ora psg+1
    bne sound
    ldy #0
sound:
    sty psg+2
    lda psg+4
    ora psg+5
    beq silent
    lda #$f8
silent:
    sta psg+6
    rts
.endproc

.proc envelope
    lda track+music
    beq done
    cmp #1                 ; sustained opening
    beq done
    inc attack
    lda attack
    cmp #6
    bcc done
    lda DK_MUSIC
    beq decay
    stz psg+2              ; short eight-timer-tick backing gate
    rts
decay:
    ldy #4
release:
    lda psg+2,y
    cmp #$c4
    bcc quiet
    sbc #3
    bra store
quiet:
    lda #0
store:
    sta psg+2,y
    tya
    sec
    sbc #4
    tay
    bpl release
done:
    rts
.endproc

; Changing the pan bits on a loud oscillator makes a step at an arbitrary
; point in the waveform. Start at zero gain and keep the old frequency
; during a release. Use port 0 with stride four to ramp all voices together
; over about 1.5 ms. Unchanged levels need no extra writes.
.proc present
    jsr select_psg
    stz changed
    ldx #0
    ldy #0
channel:
    lda psg+2,x
    and #63
    cmp played,y
    beq steady
    inc changed
    bcc falling
    sta upper,y
    lda played,y
    sta lower,y
    lda #0
    bra direction
falling:
    sta lower,y
    lda played,y
    sta upper,y
    lda #31
direction:
    sta reverse,y
    bra pitch
steady:
    sta lower,y
    sta upper,y
pitch:
    lda psg+2,x
    and #63
    beq off
    txa
    ora #$c0
    sta addr_l
    lda psg,x
    sta data0
    lda psg+1,x
    sta data0
    lda played,y
    ora #$c0
    sta data0
    lda #$bf                   ; triangle
    sta data0
    lda psg+2,x
    and #63
off:
    sta played,y
    inx
    inx
    inx
    inx
    iny
    cpy #channels
    bne channel
    lda changed
    beq done

    lda #$31
    sta addr_h
    stz step
ramp:
    lda #$c2
    sta addr_l
    ldy #0
volume:
    lda reverse,y
    eor step
    tax
    lda upper,y
    sec
    sbc attenuation,x
    bcc floor
    cmp lower,y
    bcc floor
    bra write
floor:
    lda lower,y
write:
    cmp #0
    beq silent
    ora #$c0
silent:
    sta data0
    iny
    cpy #channels
    bne volume
    inc step
    lda step
    cmp #32
    bne ramp
done:
    rts
.endproc

.proc dk_audio_tick
    jsr commands
    ldx #voice_count-1
next:
    jsr advance
    dex
    bpl next
    jsr envelope
    jmp present
.endproc
