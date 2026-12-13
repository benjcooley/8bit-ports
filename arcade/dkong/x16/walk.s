; The main loop calls dk_walk_play once on the delayed footstep switch.
; Each sample includes its own release and ends in silence. The hardware
; drains it in 84 ms, before the next ordinary step, without an IRQ.
.setcpu "65C02"
.export dk_walk_init, dk_walk_play, dk_walk_stop

pcm_ctrl = $9f3b
pcm_rate = $9f3c
pcm_data = $9f3d
source   = $32

.segment "BSS"
next_step: .res 1

.segment "RODATA"
samples:
    .incbin "walk.bin"
.assert * - samples = 4 * 1024, error, "Expected four 1 KiB footfalls"

.segment "CODE"
dk_walk_init:
    stz next_step
dk_walk_stop:
    stz pcm_rate
    lda #$80                  ; reset FIFO, zero gain
    sta pcm_ctrl
    rts

.proc dk_walk_play
    stz pcm_rate
    lda #$80                  ; reset FIFO and mute any interrupted sample
    sta pcm_ctrl

    ; Select the four pages for this step, wrapping after 16 pages.
    lda #<samples
    sta source
    lda next_step
    clc
    adc #>samples
    sta source+1
    lda next_step
    clc
    adc #4
    and #15
    sta next_step

    ldx #4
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
    lda #32                   ; (25 MHz / 512) * 32 / 128
    sta pcm_rate
    lda #7                    ; signed 8-bit mono, gain 8/64
    sta pcm_ctrl
    rts
.endproc
