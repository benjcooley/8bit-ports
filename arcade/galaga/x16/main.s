; Native Commander X16 driver. The video, sound and control adapters share
; VERA and the KERNAL synchronously. No interrupt handler re-enters cc8b.
.setcpu "65C02"
.import cabinet_reset, cabinet_tick, stars_tick, sound_tick
.importzp cabinet_tick__arg0, cabinet_tick__arg1
.import input_init, input_tick, input_exit, input_restart, input_credits, input_actions
.import audio_init, audio_stop, audio_publish
.import video_init, video_sprites, video_tiles
.import __BSS_RUN__, __BSS_SIZE__, __ZEROPAGE_RUN__, __ZEROPAGE_SIZE__
.export boot, ready, frame, sampled, finished, frames, overruns, shutdown
ptr = $22
isr = $9f27

.segment "BSS"
frames:   .res 2
overruns: .res 2

.segment "STARTUP"
boot:
    sei
    cld
    lda #DATA_BANK
    sta $00
    ; Packed game memory and the decoder buffer overlap the BSS. Zero
    ; exactly the linked ranges, even on a restart from a busy playfield.
    ldx #0
:   stz __ZEROPAGE_RUN__,x
    inx
    cpx #<__ZEROPAGE_SIZE__
    bne :-
    lda #<__BSS_RUN__
    sta ptr
    lda #>__BSS_RUN__
    sta ptr+1
    ldx #>__BSS_SIZE__
    ldy #0
    lda #0
    cpx #0
    beq tail
page:
    sta (ptr),y
    iny
    bne page
    inc ptr+1
    dex
    bne page
tail:
    ldy #<__BSS_SIZE__
    beq start
:   dey
    sta (ptr),y
    bne :-
start:
    jsr input_init
    jsr audio_init
    jsr cabinet_reset
    jsr stars_tick
    jsr video_init
    lda #3
    sta isr
ready:
    lda #1
:   bit isr
    beq :-
frame:
    ; On a 525-line display these two compares are half a refresh apart.
    ; The CPU can poll the latches with interrupts masked. Allow about
    ; 50k clocks for motion before the first note, then stream the tiles.
    stz $9f26
    lda #150
    sta $9f28
    lda #3
    sta isr
    jsr stars_tick
    jsr video_sprites
    stz $00
    jsr input_tick
    cld
    lda #DATA_BANK
    sta $00
    lda input_exit
    bne shutdown
    lda input_restart
    bne boot_again
sampled:
    lda input_credits
    sta cabinet_tick__arg0
    lda input_actions
    sta cabinet_tick__arg1
    jsr cabinet_tick
    lda #3
:   bit isr
    beq :-
    lda #$80
    sta $9f26
    lda #<412
    sta $9f28
    lda #2
    sta isr
    jsr sound_tick
    jsr audio_publish
    jsr video_tiles
    ; A slow tick may already have crossed the line. Don't skip either
    ; sequence update or wait another full refresh in that case.
    lda #3
:   bit isr
    beq :-
    jsr sound_tick
    jsr audio_publish
finished:
    inc frames
    bne :+
    inc frames+1
:   lda #1
    bit isr
    beq ready
    inc overruns
    bne ready
    inc overruns+1
    bra ready
boot_again:
    jmp boot
shutdown:
    jsr audio_stop
    sei
    cld
    stz $9f26
    stz $9f3c
    lda #$80
    sta $9f3b
    sta $9f25
    stz $00
    stz $01
    jmp ($fffc)
