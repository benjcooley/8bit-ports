; The resident game runs out of low RAM with KERNAL banks visible.
; Only the foreground uses VERA. One VSYNC advances one simulation tick.
.setcpu "65C02"
.import __BSS_RUN__, __BSS_SIZE__
.importzp __cc8b_zp_bss_start, __cc8b_zp_bss_end, asteroid_update__arg0
.import asteroid_reset_state, asteroid_update
.import input_init, input_tick, buttons, exit_request, restart_request, pause_request
.import audio_init, audio_tick, audio_pause, audio_stop, audio_sweep
.import video_init, prepare_sprites, publish_sprites
.export ast_boot, ast_ready, ast_tick, ast_frames, ast_overruns, ast_paused, ast_shutdown

ptr = $22
isr = $9f27

.segment "BSS"
ast_frames:   .res 2
ast_overruns: .res 2
ast_paused:   .res 1

.segment "LOADADDR"
    .word $0801
.segment "STARTUP"
    .word basic_end, 10
    .byte $9e, "2061", 0
basic_end:
    .word 0
ast_boot:
    sei
    cld
    ldx #$ff
    txs
    stz $00
    stz $01
    stz $9f26
    lda #4
    sta $9f25
    stz $9f29                ; disable FX addressing and cache writes
    stz $9f25
    lda #1
    sta $9f29                ; blank the VGA output while uploading art

    ldx #<__cc8b_zp_bss_start
:   stz $00,x
    inx
    cpx #<__cc8b_zp_bss_end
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
:   sta (ptr),y
    iny
    bne :-
    inc ptr+1
    dex
    bne :-
tail:
    ldy #<__BSS_SIZE__
    beq start
:   dey
    sta (ptr),y
    bne :-
start:
    jsr input_init
    jsr audio_init
    jsr video_init
    jsr asteroid_reset_state
    jsr prepare_sprites
    lda #1
    sta isr
ast_ready:
    lda #1
    bit isr
    bne :+
    jsr audio_sweep          ; smooth pitch while waiting for the next frame
    bra ast_ready
:   sta isr
    ; Publish the previous complete snapshot inside vertical blank.
    jsr publish_sprites
    jsr input_tick
    cld
    lda exit_request
    bne ast_shutdown
    lda restart_request
    beq check_pause
    stz ast_paused
    jsr audio_stop
    jsr asteroid_reset_state
    bra prepare
check_pause:
    lda pause_request
    beq :+
    lda ast_paused
    eor #1
    sta ast_paused
    beq ast_tick
    jsr audio_pause
    bra ast_ready
:   lda ast_paused
    bne ast_ready
ast_tick:
    lda buttons
    sta asteroid_update__arg0
    jsr asteroid_update
    jsr audio_tick
prepare:
    jsr prepare_sprites
    inc ast_frames
    bne :+
    inc ast_frames+1
:   lda #1
    bit isr
    beq ast_ready
    inc ast_overruns
    bne ast_ready
    inc ast_overruns+1
    bra ast_ready

ast_shutdown:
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
    jmp ($fffc)             ; KERNAL cold start restores the text display
