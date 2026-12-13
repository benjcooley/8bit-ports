; Reusable Commander X16 C64-SID to VERA-PSG shim (65C02, ca65).
;
; Translates a 25-byte C64 SID register block ($D400..$D418) into VERA PSG
; voices 0..2 ($1F9C0..$1F9CB) at 60 Hz with software ADSR envelopes.
;
; Interface:
;   Define C64_SID_REGS for a register image, or C64_VOICE_BANK for three
;   8-byte voices (pitch, pulse, wave, flags, AD, SR) followed by volume.
;   Optionally define C64_GATE_RELEASED for three writable, initially zero
;   bytes. Set a voice's byte on gate-off, even if it gates back on before
;   the next update. The update consumes these flags once per frame.
;   Uses work RAM $0600..$061F and ZP $70..$75.
;   c64_sid_x16_init   : silences PSG voices 0..2 and clears ADSR state.
;   c64_sid_x16_update : steps 3 ADSR envelopes and writes 12 bytes to VERA PSG.
;   c64_sid_x16_silence: mutes PSG voices 0..2 immediately (e.g. during exit/speech).

.setcpu "65C02"
.export c64_sid_x16_init, c64_sid_x16_update, c64_sid_x16_silence

VERA_ADDR_L = $9F20
VERA_ADDR_M = $9F21
VERA_ADDR_H = $9F22
VERA_DATA0  = $9F23
VERA_CTRL   = $9F25

; Select the source layout at assembly time. Both feed the same envelope
; and frequency converters without a per-frame copy.
.ifdef C64_VOICE_BANK
voice_base = C64_VOICE_BANK
voice_stride = 8
voice_gate = voice_base+5
voice_ad = voice_base+6
voice_sr = voice_base+7
wave_mask = $0F
.else
voice_base = C64_SID_REGS
voice_stride = 7
voice_gate = voice_base+4
voice_ad = voice_base+5
voice_sr = voice_base+6
wave_mask = $F0
.endif

; ZP scratch ($70..$75)
sid_tmp0    = $70
sid_tmp1    = $71
sid_tmp2    = $72
sid_tmp3    = $73
sid_reg_off = $74
sid_vidx    = $75

; Work RAM ($0600..$061F)
sid_env_val   = $0600   ; 3 bytes: 0..63 current envelope level
sid_env_stage = $0603   ; 3 bytes: 0=off, 1=attack, 2=decay, 3=sustain, 4=release
sid_prev_gate = $0606   ; 3 bytes: previous gate bit (0 or 1)
sid_master    = $0609   ; 1 byte: master volume 0..15

.segment "CODE"

c64_sid_x16_init:
    ldx #9
@clr:
    stz $0600,x
    dex
    bpl @clr
c64_sid_x16_silence:
    stz VERA_CTRL
    lda #$C0
    sta VERA_ADDR_L
    lda #$F9
    sta VERA_ADDR_M
    lda #$11                ; Bank 1, +1 auto-increment -> $1F9C0
    sta VERA_ADDR_H
    ldx #12
@mute:
    stz VERA_DATA0
    dex
    bne @mute
    rts

; Update all 3 SID voices -> VERA PSG voices 0..2 ($1F9C0..$1F9CB)
; Expects caller to have selected the RAM bank containing the voice data.
c64_sid_x16_update:
    lda voice_base + $18
    and #$0F
    sta sid_master

    ; Set VERA DATA0 to $1F9C0 with +1 increment
    stz VERA_CTRL
    lda #$C0
    sta VERA_ADDR_L
    lda #$F9
    sta VERA_ADDR_M
    lda #$11
    sta VERA_ADDR_H

    stz sid_vidx
    stz sid_reg_off
@voice_loop:
    ldx sid_vidx
    ldy sid_reg_off

    ; 1. Convert 16-bit SID freq -> 16-bit VERA PSG freq:
    ;    PSG = SID * 42 / 256 = (SID>>3) + (SID>>5) + (SID>>7)
    lda voice_base,y      ; freq lo
    sta sid_tmp0
    lda voice_base+1,y    ; freq hi
    sta sid_tmp1
    ; Shift right 3 -> sid_tmp2/3 (accumulator)
    lsr sid_tmp1
    ror sid_tmp0
    lsr sid_tmp1
    ror sid_tmp0
    lsr sid_tmp1
    ror sid_tmp0
    lda sid_tmp0
    sta sid_tmp2
    lda sid_tmp1
    sta sid_tmp3
    ; Shift right 2 more (total >>5) and add
    lsr sid_tmp1
    ror sid_tmp0
    lsr sid_tmp1
    ror sid_tmp0
    clc
    lda sid_tmp2
    adc sid_tmp0
    sta sid_tmp2
    lda sid_tmp3
    adc sid_tmp1
    sta sid_tmp3
    ; Shift right 2 more (total >>7) and add
    lsr sid_tmp1
    ror sid_tmp0
    lsr sid_tmp1
    ror sid_tmp0
    clc
    lda sid_tmp2
    adc sid_tmp0
    sta VERA_DATA0          ; PSG freq lo
    lda sid_tmp3
    adc sid_tmp1
    sta VERA_DATA0          ; PSG freq hi

    ; 2. Gate edge detection & 60 Hz ADSR envelope step
    lda voice_gate,y
    and #$01
.ifdef C64_GATE_RELEASED
    ; A final high gate AND a pending release imply a rising edge.
    ; STZ preserves BIT's zero flag. A final low gate keeps the real old
    ; level, so a repeated gate-off cannot restart an ongoing release.
    bit C64_GATE_RELEASED,x
    stz C64_GATE_RELEASED,x
    beq @compare_gate
    stz sid_prev_gate,x
@compare_gate:
.endif
    cmp sid_prev_gate,x
    beq @step_env
    sta sid_prev_gate,x
    bcc @gate_off           ; CMP leaves carry clear on 0 < 1 (falling edge)
    lda #1                  ; rising gate -> Attack
    sta sid_env_stage,x
    bra @step_env
@gate_off:
    lda #4                  ; falling gate -> Release
    sta sid_env_stage,x

@step_env:
    lda sid_env_stage,x
    bne :+
    jmp @env_done
:   cmp #1
    beq @do_attack
    cmp #2
    beq @do_decay
    cmp #4
    beq @do_release
    jmp @env_done           ; stage 3 = sustain

@do_attack:
    lda voice_ad,y    ; AD
    lsr a
    lsr a
    lsr a
    lsr a
    tax
    lda sid_attack_step,x
    ldx sid_vidx
    clc
    adc sid_env_val,x
    cmp #63
    bcc @atk_store
    lda #63
    sta sid_env_val,x
    lda #2                  ; -> Decay
    sta sid_env_stage,x
    bra @env_done
@atk_store:
    sta sid_env_val,x
    bra @env_done

@do_decay:
    lda voice_sr,y    ; SR: high nibble = sustain (0..15 -> *4 = 0..60)
    lsr a
    lsr a
    and #$3C
    sta sid_tmp0            ; sustain target (0..60)
    lda voice_ad,y
    and #$0F
    tax
    lda sid_decay_step,x
    ldx sid_vidx
    sta sid_tmp1
    lda sid_env_val,x
    sec
    sbc sid_tmp1
    bcs @dec_chk
    lda #0
@dec_chk:
    cmp sid_tmp0
    bcs @dec_store
    lda sid_tmp0
    sta sid_env_val,x
    lda #3                  ; -> Sustain
    sta sid_env_stage,x
    bra @env_done
@dec_store:
    sta sid_env_val,x
    bra @env_done

@do_release:
    lda voice_sr,y
    and #$0F
    tax
    lda sid_decay_step,x
    ldx sid_vidx
    sta sid_tmp1
    lda sid_env_val,x
    sec
    sbc sid_tmp1
    bcs @rel_store
    lda #0
    sta sid_env_stage,x
@rel_store:
    sta sid_env_val,x

@env_done:
    ; 3. Output Volume byte (L+R = $C0 | vol, or 0 if master==0 or waveform==0)
    lda sid_master
    beq @vol_zero
    lda voice_base+4,y
    and #wave_mask
    beq @vol_zero
    lda sid_env_val,x
    beq @vol_zero
    ; Scale by master_vol (if master < 8 halve it)
    ldx sid_master
    cpx #8
    bcs @vol_ok
    lsr a
@vol_ok:
    ora #$C0                ; Left + Right channels
    bra @write_vol
@vol_zero:
    lda #0
@write_vol:
    sta VERA_DATA0          ; PSG volume

    ; 4. Waveform + 6-bit Pulse Width byte
    lda voice_base+4,y
.ifdef C64_VOICE_BANK
    asl a
    asl a
    asl a
    asl a
.endif
    bmi @wf_noise           ; bit 7 = noise
    bit #$40
    bne @wf_pulse           ; bit 6 = pulse
    bit #$20
    bne @wf_saw             ; bit 5 = sawtooth
    bit #$10
    bne @wf_tri             ; bit 4 = triangle
    lda #0
    bra @write_wf
@wf_noise:
    lda #$C0
    bra @write_wf
@wf_saw:
    lda #$40
    bra @write_wf
@wf_tri:
    lda #$80
    bra @write_wf
@wf_pulse:
    ; 12-bit PW (reg2 lo, reg3 lo-nibble hi) >> 6 -> 6-bit VERA duty (0..63)
    lda voice_base+2,y
    rol a
    rol a
    rol a
    and #$03
    sta sid_tmp0
    lda voice_base+3,y
    asl a
    asl a
    and #$3C
    ora sid_tmp0
    ; Pulse waveform code = $00 (bits 7..6 = 00)
@write_wf:
    sta VERA_DATA0          ; PSG waveform/duty

    ; Next voice
    lda sid_reg_off
    clc
    adc #voice_stride
    sta sid_reg_off
    inc sid_vidx
    lda sid_vidx
    cmp #3
    bcs @done
    jmp @voice_loop
@done:
    rts

; Per-frame (60 Hz) envelope delta tables (0..63 range) for SID Attack/Decay/Release nibbles
sid_attack_step:
    .byte 63, 63, 63, 42, 28, 19, 15, 13, 10,  4,  2,  1,  1,  1,  1,  1
sid_decay_step:
    .byte 63, 42, 21, 14,  9,  6,  5,  4,  3,  2,  1,  1,  1,  1,  1,  1
