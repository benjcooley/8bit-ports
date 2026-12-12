; Native Pac-Man wavetable synthesis for Commander X16 VERA PCM.
;
; The C game chooses songs/effects and presents the original three voices.
; This adapter only clocks their 20-bit phases and mixes the original PROM.
; No arcade instructions, ROM execution, PSG approximation or C calls here.
;
; Contract:
;   x16_audio_init: caller SEI, D=0, bank2 amplitude asset already loaded.
;       Resets phases/FIFO, primes silence, starts PCM and enables AFLOW.
;   x16_audio_stage: caller D=0, RAM bank1; call after arcade_frame.
;       Builds pending increments, then atomically publishes all voices.
;   x16_audio_irq: caller saves A/X/Y, invokes for VERA ISR bit3, then RTI.
;       Returns RTS; CLD here, interrupted P restored by caller's RTI.
; All entries clobber A/X/Y. IRQ saves/restores RAM bank and never accesses
; VERA CTRL, address or data ports, so it can interrupt VRAM transfers.
;
; Reserved: ZP $70..$79, fixed RAM $0600..$063D, bank2 $A000..$AFFF.
; Table layout: [wave][volume][sample], 8*16*32 bytes, each value
;     128 + (original_nibble - 8) * volume.
; Unsigned mixing avoids per-voice sign extension. The final signed sample
; is (sum - 384) * 64, preserving all source amplitude bits and host gain.
;
; RATE32 = 25MHz/2048 = 12207.03125 samples/s. Original phase clock 96kHz
; divided by this rate is exactly 24576/3125 = 7 + 2701/3125. A common
; remainder selects seven/eight original ticks; there is no pitch rounding.
; This is nearest-earlier source sampling, without a low-pass filter. It
; preserves oscillator timing/amplitude, not desktop48kHz audio bandwidth.

.setcpu "65C02"
.include "x16_layout.inc"
.export x16_audio_init, x16_audio_stage, x16_audio_irq
.export x16_audio_refills, x16_audio_underruns
.export x16_audio_batch_samples

PCM_CTRL = $9F3B
PCM_RATE = $9F3C
PCM_DATA = $9F3D
VERA_IEN = $9F26
RAM_BANK = $00
x16_audio_batch_samples = 64      ; Keeps audio service below the 5.5ms VIA tick.

audio_table0 = $70                 ; Three independent page-local row pointers.
audio_table1 = $72
audio_table2 = $74
audio_remainder = $76             ; 0..3124; exact shared source-clock remainder.
audio_mix = $78                   ; Unsigned sum, 0..765.

audio_step = $0600                ; Nine bytes step7, then nine bytes step8.
audio_pending_step = $0612        ; Written by mainline, never read by IRQ.
audio_phase = $0624               ; Three phases, 24-bit containers: phase<<4.
audio_pending_table = $062D       ; Six pointer bytes, published with steps.
audio_frequency = $0633           ; Mainline scratch: normalized phase step.
audio_stage_register = $0636
audio_stage_voice = $0637
audio_stage_pointer = $0638
audio_samples_left = $0639        ; IRQ-only state, not shared with stage.
audio_saved_bank = $063A
x16_audio_refills = $063B          ; 16-bit diagnostic batch counter.
x16_audio_underruns = $063D        ; Saturating count of empty FIFO on IRQ entry.

.segment "CODE"

x16_audio_init:
    stz PCM_RATE                 ; Stop before changing format or priming FIFO.
    lda #$AF                     ; Reset FIFO, 16-bit mono, maximum PCM volume.
    sta PCM_CTRL
    lda #0
    ldx #$3D
@clear_ram:
    sta $0600,x
    dex
    bpl @clear_ram
    ldx #9
@clear_zp:
    sta $70,x
    dex
    bpl @clear_zp
    lda #$A0                     ; wave0/volume0 is an all-128 lookup row.
    sta audio_table0+1
    sta audio_table1+1
    sta audio_table2+1
    lda #0
    ldy #4                       ; 1024 bytes = 512 silent mono samples.
    ldx #0
@prime:
    sta PCM_DATA
    dex
    bne @prime
    dey
    bne @prime
    lda #32
    sta PCM_RATE
    lda VERA_IEN
    ora #8                       ; AFLOW is level-triggered below 1024 bytes.
    sta VERA_IEN
    rts

x16_audio_stage:
    stz audio_stage_register
    stz audio_stage_voice
    stz audio_stage_pointer
    ldx #0                       ; Voice step offset: 0,3,6.
@voice:
    ldy audio_stage_register
    stz audio_frequency
    lda audio_stage_voice
    bne @low_nibble_done          ; Only voice0 implements frequency nibble0.
    lda X16_AUDIO_REGISTERS,y
    asl a
    asl a
    asl a
    asl a
    sta audio_frequency
@low_nibble_done:
    lda X16_AUDIO_REGISTERS+1,y
    and #15
    sta audio_frequency+1
    lda X16_AUDIO_REGISTERS+2,y
    asl a
    asl a
    asl a
    asl a
    ora audio_frequency+1
    sta audio_frequency+1
    lda X16_AUDIO_REGISTERS+3,y
    and #15
    sta audio_frequency+2
    lda X16_AUDIO_REGISTERS+4,y
    asl a
    asl a
    asl a
    asl a
    ora audio_frequency+2
    sta audio_frequency+2        ; frequency<<4, modulo24 bits.

    lda audio_frequency
    sta audio_pending_step,x
    lda audio_frequency+1
    sta audio_pending_step+1,x
    lda audio_frequency+2
    sta audio_pending_step+2,x
    ldy #3
@eight_ticks:
    asl audio_frequency
    rol audio_frequency+1
    rol audio_frequency+2
    dey
    bne @eight_ticks
    sec                          ; Seven ticks = eight ticks - one tick.
    lda audio_frequency
    sbc audio_pending_step,x
    sta audio_pending_step,x
    lda audio_frequency
    sta audio_pending_step+9,x
    lda audio_frequency+1
    sbc audio_pending_step+1,x
    sta audio_pending_step+1,x
    lda audio_frequency+1
    sta audio_pending_step+10,x
    lda audio_frequency+2
    sbc audio_pending_step+2,x
    sta audio_pending_step+2,x
    lda audio_frequency+2
    sta audio_pending_step+11,x

    ldy audio_stage_register
    lda X16_AUDIO_REGISTERS+5,y
    and #15
    pha
    asl a
    asl a
    asl a
    asl a
    asl a
    ldy audio_stage_pointer
    sta audio_pending_table,y    ; Low pointer = (volume&7)*32.
    pla
    lsr a
    lsr a
    lsr a
    sta audio_frequency
    ldy audio_stage_voice
    lda X16_AUDIO_WAVEFORM,y
    and #7
    asl a
    clc
    adc audio_frequency
    ora #$A0                     ; High pointer = $A0 + wave*2 + volume/8.
    ldy audio_stage_pointer
    sta audio_pending_table+1,y
    inc audio_stage_pointer
    inc audio_stage_pointer
    inc audio_stage_voice
    lda audio_stage_register
    clc
    adc #5
    sta audio_stage_register
    txa
    clc
    adc #3
    tax
    cpx #9
    beq @publish
    jmp @voice
@publish:
    php                          ; IRQ sees either complete old or new state.
    sei
    ldx #17
@publish_steps:
    lda audio_pending_step,x
    sta audio_step,x
    dex
    bpl @publish_steps
    ldx #5
@publish_tables:
    lda audio_pending_table,x
    sta audio_table0,x
    dex
    bpl @publish_tables
    plp
    rts

; Unrolled voices keep the per-sample cost bounded, with no CPU multiply.
; X selects the seven/eight-tick increment block. Rows are 32-byte aligned,
; so the indirect table loads cannot cross a page.
.macro AUDIO_VOICE offset, table, first
    clc
    lda audio_phase+offset
    adc audio_step+offset,x
    sta audio_phase+offset
    lda audio_phase+offset+1
    adc audio_step+offset+1,x
    sta audio_phase+offset+1
    lda audio_phase+offset+2
    adc audio_step+offset+2,x
    sta audio_phase+offset+2
    lsr a
    lsr a
    lsr a
    tay
    lda (table),y
    .if first
        sta audio_mix
        stz audio_mix+1
    .else
        clc
        adc audio_mix
        sta audio_mix
        bcc :+
        inc audio_mix+1
:
    .endif
.endmacro

x16_audio_irq:
    cld                          ; Root RTI restores interrupted decimal flag.
    lda RAM_BANK
    sta audio_saved_bank
    lda #2
    sta RAM_BANK
    lda PCM_CTRL
    and #$40
    beq @fifo_present
    lda x16_audio_underruns
    cmp #$FF
    beq @fifo_present
    inc x16_audio_underruns
@fifo_present:
    inc x16_audio_refills
    bne @counter_done
    inc x16_audio_refills+1
@counter_done:
    lda #x16_audio_batch_samples
    sta audio_samples_left
@sample:
    ; r +=2701 modulo3125, expressed as r -=424 to favor eight-tick samples.
    ldx #9
    sec
    lda audio_remainder
    sbc #$A8
    sta audio_remainder
    lda audio_remainder+1
    sbc #1
    sta audio_remainder+1
    bcs @ticks_ready
    clc
    lda audio_remainder
    adc #$35
    sta audio_remainder
    lda audio_remainder+1
    adc #$0C
    sta audio_remainder+1
    ldx #0
@ticks_ready:
    AUDIO_VOICE 0, audio_table0, 1
    AUDIO_VOICE 3, audio_table1, 0
    AUDIO_VOICE 6, audio_table2, 0

    ; (biased_sum-384)<<6: low byte from sum bits0/1; high=(sum>>2)-96.
    lda audio_mix
    lsr audio_mix+1
    ror a
    lsr audio_mix+1
    ror a
    sec
    sbc #96
    tax
    lda audio_mix
    ror a
    ror a
    ror a
    and #$C0
    sta PCM_DATA
    txa
    sta PCM_DATA
    dec audio_samples_left
    beq @done
    jmp @sample
@done:
    lda audio_saved_bank
    sta RAM_BANK
    ; AFLOW clears itself only once FIFO reaches 1024 bytes. If delayed by
    ; long SEI code, repeated bounded IRQs refill it; bit3 is not acknowledged.
    rts
