; Footsteps and Kong's calls occur in different scenes. Each fits in the
; VERA FIFO, so there is no refill interrupt or per-frame streaming work.
.setcpu "65C02"
.export dk_pcm_init, dk_pcm_stop, dk_walk_play, dk_call_play

pcm_ctrl = $9f3b
pcm_rate = $9f3c
pcm_data = $9f3d
source   = $32

.segment "BSS"
next_step: .res 1

.segment "PCM"
steps:
    .incbin "walk.bin"
.assert * - steps = 4 * 1024, error, "Expected four 1 KiB footfalls"
call_sample:
    .incbin "call.bin"
.assert * - call_sample = 13 * 256, error, "Expected one 13-page call"

.segment "CODE"
dk_pcm_init:
    stz next_step
dk_pcm_stop:
    stz pcm_rate
    lda #$80                  ; reset FIFO, zero gain
    sta pcm_ctrl
    rts

.proc dk_walk_play
    ; Select the four pages for this step, wrapping after 16 pages.
    lda #<steps
    sta source
    lda next_step
    clc
    adc #>steps
    sta source+1
    lda next_step
    clc
    adc #4
    and #15
    sta next_step

    ldx #4
    jsr upload
    lda #32                   ; (25 MHz / 512) * 32 / 128
    sta pcm_rate
    lda #7                    ; signed 8-bit mono, gain 8/64
    sta pcm_ctrl
    rts
.endproc

.proc dk_call_play
    lda #<call_sample
    sta source
    lda #>call_sample
    sta source+1
    ldx #13
    jsr upload
    lda #16                   ; 6103.515625 Hz, matches the converter
    sta pcm_rate
    lda #5                    ; gain 5/64, balanced against the PSG duet
    sta pcm_ctrl
    rts
.endproc

.proc upload
    jsr dk_pcm_stop
    ; Input and game code can use any bank outside this IRQ-masked copy.
    lda $00
    pha
    lda #PCM_BANK
    sta $00
    ldy #0
copy:
    ; Batch eight bytes so a simultaneous PSG ramp fits the tick budget.
    .repeat 8
        lda (source),y
        sta pcm_data
        iny
    .endrepeat
    bne copy
    inc source+1
    dex
    bne copy
    pla
    sta $00
    rts
.endproc
