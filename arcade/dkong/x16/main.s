; Single-player Commander X16 driver. The C core owns the rules, display
; shadows and cabinet state. All calls are synchronous with IRQs masked.
.setcpu "65C02"
.include "layout.inc"
.import dk_reset, dk_frame, dk_run_task, dk_idle
.importzp dk_frame__arg0, dk_frame__arg1, dk_frame__arg2, dk_frame__arg3
.importzp dk_run_task__result
.import dk_video_init, dk_video_present
.import dk_audio_init, dk_audio_tick, dk_audio_stop
.import dk_input_init, dk_input_tick, dk_input_stop
.import dk_input_buttons, dk_input_system, dk_input_exit, dk_input_restart
.import __BSS_RUN__, __BSS_SIZE__
.export dk_boot, dk_tick, dk_ready, dk_frames, dk_overruns, dk_update, dk_game_init
.export DK_MODE, DK_PHASE, DK_CREDITS, DK_FRAME, DK_SCREEN, DK_LIVES, DK_PALETTE
.export DK_LEVEL, DK_MUSIC, DK_TUNE, DK_INPUT, DK_IDLE_COUNTER, DK_RANDOM
isr = $9f27
ptr = $22

.segment "BSS"
dk_frames:    .res 2
dk_overruns:  .res 2
idle_clocks:  .res 2
pass_cost:    .res 2

.segment "STARTUP"
dk_boot:
    sei
    cld
    ; BSS follows the resident read-only tables. Do not touch bank zero
    ; or the KERNAL keyboard workspace below BASIC's load address.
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
    jsr dk_game_init
    jsr dk_video_init
    lda #1
    sta isr
dk_ready:
    lda #1
:   bit isr
    beq :-
    sta isr
    jsr dk_input_tick
    lda dk_input_exit
    bne shutdown
    lda dk_input_restart
    beq dk_tick
    jsr dk_audio_stop
    jsr dk_game_init
    bra present

dk_tick:
    cld
    jsr dk_update
    jsr dk_audio_tick
present:
    jsr dk_video_present
    inc dk_frames
    bne :+
    inc dk_frames+1
:   lda #1
    bit isr
    beq dk_ready
    inc dk_overruns
    bne dk_ready
    inc dk_overruns+1
    bra dk_ready

shutdown:
    jsr dk_audio_stop
    jsr dk_input_stop
    sei
    cld
    stz $9f26
    stz $9f3c
    lda #$80
    sta $9f3b
    sta $9f25
    stz $00
    stz $01
    jmp ($fffc)              ; KERNAL restores BASIC and the display

.segment "CODE"
dk_game_init:
    cld
    jsr dk_input_init
    jsr dk_audio_init
    stz idle_clocks
    stz idle_clocks+1
    jsr dk_reset
    ; First blank reads DIP switches. No automatic coin or start.
dk_update:
    lda dk_input_buttons
    sta dk_frame__arg0
    stz dk_frame__arg1
    lda dk_input_system
    sta dk_frame__arg2
    lda #$80                 ; upright, one coin, three lives
    sta dk_frame__arg3
    jsr dk_frame
:   jsr dk_run_task
    lda dk_run_task__result
    bne :-
    jsr dk_idle
    lda DK_MODE
    cmp #3
    bne done
    lda DK_PHASE
    cmp #12
    bne done

    ; As in preview/timing.h, $02BD repeats between interrupts. After
    ; the first dk_idle the clocks are gated and the label is unchanged.
    ; Only the counter advances. Batch that work to avoid 100+ C calls.
    ldx DK_SCREEN
    dex
    cpx #4
    bcs done
    clc
    lda idle_clocks
    adc budget_lo,x
    sta idle_clocks
    lda idle_clocks+1
    adc budget_hi,x
    sta idle_clocks+1
    ldx #0
    lda DK_EXTRA_LIFE
    beq :+
    inx
:   lda DK_FRAME
    and #15
    bne regular
    inx
    inx
    lda DK_FRAME
    and #16
    beq regular
    inx
    inx
regular:
    lda costs_lo,x
    sta pass_cost
    lda costs_hi,x
    sta pass_cost+1
    ldx DK_IDLE_COUNTER
again:
    lda idle_clocks
    sec
    sbc pass_cost
    tay
    lda idle_clocks+1
    sbc pass_cost+1
    bcc finish
    sta idle_clocks+1
    sty idle_clocks
    inx
    bra again
finish:
    stx DK_IDLE_COUNTER
done:
    rts

.segment "RODATA"
budget_lo: .lobytes 50688-13200, 50688-14800, 50688-13100, 50688-11300
budget_hi: .hibytes 50688-13200, 50688-14800, 50688-13100, 50688-11300
costs_lo:  .lobytes 321, 202, 502, 383, 512, 393
costs_hi:  .hibytes 321, 202, 502, 383, 512, 393
