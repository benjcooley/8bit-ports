; One game tick per vertical blank. KERNAL input needs both banks at zero.
.setcpu "65C02"
.import invaders_reset, invaders_frame, invader_assets
.importzp invaders_frame__arg0
.import video_init, video_tick, audio_stop, audio_tick
.import input_tick, buttons, restart, quit, paused
.import __BSS_RUN__, __BSS_SIZE__, __ZEROPAGE_RUN__, __ZEROPAGE_SIZE__
.export boot, ready, frame, frames, overruns, shutdown

ptr = $22
isr = $9f27

.segment "RODATA"
patterns: .incbin "shapes.bin"
.assert * - patterns = 512, error, "Invalid shape and pattern data"

.segment "BSS"
frames:   .res 2
overruns: .res 2

.segment "STARTUP"
boot:
    sei
    cld
    stz $00
    stz $01
    stz $9f26
    jsr audio_stop
    ldx #0
:   stz __ZEROPAGE_RUN__,x
    inx
    cpx #<__ZEROPAGE_SIZE__
    bne :-
    ; Clear exactly the writable range. No RAM image is stored in the PRG.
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
    beq assets
:   dey
    sta (ptr),y
    bne :-
assets:
    ldx #0
:   lda patterns,x
    sta invader_assets,x
    lda patterns+256,x
    sta invader_assets+256,x
    inx
    bne :-
    jsr invaders_reset
    jsr video_init
    lda #1
    sta isr
ready:
    lda #1
:   bit isr
    beq :-
frame:
    lda #1
    sta isr
    jsr input_tick
    cld
    lda quit
    bne shutdown
    lda restart
    bne reset
    lda paused
    beq playing
    jsr audio_stop
    bra ready
playing:
    lda buttons
    sta invaders_frame__arg0
    jsr invaders_frame
    jsr audio_tick
    jsr video_tick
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
reset:
    jmp boot
shutdown:
    jsr audio_stop
    stz $9f26
    stz $9f3c
    lda #$80
    sta $9f3b
    sta $9f25
    jmp ($fffc)
