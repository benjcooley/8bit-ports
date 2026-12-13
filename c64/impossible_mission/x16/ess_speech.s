; Bit-accurate 65C02 Electronic Speech Systems (ESS) synthesizer for Commander X16.
; Synthesizes all 8 Impossible Mission speech phrases directly from the verbatim
; 7,168-byte C64 ESS ROM ($E000..$FBFF) loaded in HiRAM Bank 7 ($A000..$BBFF) and
; streams 8-bit signed mono PCM to VERA's audio FIFO ($9F3D) at ~10,300 Hz.
;
; Matches ports/c64/shared/c64_ess.h (C64_ESS_FMT_IM) sample-for-sample.
;
; Bank 7 layout:
;   $A000..$BBFF : Verbatim C64 $E000..$FBFF ESS tables (-$4000 offset)
;   $BE00..$BE1F : ESS synthesizer state variables
;   $BF00..$BFFF : 256-byte page-aligned symmetric waveform double-buffer

.setcpu "65C02"
.export x16_ess_init, x16_ess_start, x16_ess_irq, x16_ess_active

RAM_BANK   = $00
VERA_IEN   = $9F26
AUDIO_CTRL = $9F3B
AUDIO_RATE = $9F3C
AUDIO_DATA = $9F3D

ESS_BANK   = 7
ESS_WAVE   = $BF00

; State variables in Bank 7 ($BE00..$BE15)
ess_mode_flag  = $BE00
ess_next_nmi   = $BE01
ess_wave_base  = $BE02
ess_half_len   = $BE03
ess_sil_len    = $BE04
ess_frame_rep  = $BE05
ess_per_reload = $BE06
ess_per_cnt    = $BE07
ess_unv_len    = $BE08
ess_unv_step   = $BE09
ess_prev_base  = $BE0A
ess_pitch_cnt  = $BE0B
ess_pitch_val  = $BE0C
ess_pitch_dlt  = $BE0D
ess_phase_hnd  = $BE0E
ess_build_hnd  = $BE0F
ess_nmi_state  = $BE10
ess_cur_idx    = $BE11
ess_cnt_fwd    = $BE12
ess_cnt_rev    = $BE13
ess_cnt_sil    = $BE14
ess_last_samp  = $BE15

.segment "ZEROPAGE"
ess_p_pitch: .res 2
ess_p_frame: .res 2
ess_p_data:  .res 2
ess_tmp0:    .res 1
ess_tmp1:    .res 1
ess_tmp2:    .res 1
ess_tmp3:    .res 1
ess_end_x:   .res 1
ess_scale:   .res 1
ess_samp_lo: .res 1
ess_samp_hi: .res 1

.segment "BSS"
x16_ess_active: .res 1

.segment "CODE"

x16_ess_init:
    php
    sei
    stz x16_ess_active
    stz AUDIO_RATE
    lda #$80                ; Reset FIFO, volume 0
    sta AUDIO_CTRL
    lda #$08                ; Disable VERA AFLOW IRQ
    trb VERA_IEN
    plp
    rts

; Start ESS phrase A (1..8, 1-based IM_SPEECH_REQ). Preserves RAM_BANK.
x16_ess_start:
    cmp #1
    bcs :+
    rts
:   cmp #9
    bcc :+
    rts
:   dec a                   ; 0..7
    asl a
    asl a                   ; header offset (0, 4, ..., 28)
    tax
    php
    sei
    lda RAM_BANK
    pha
    lda #ESS_BANK
    sta RAM_BANK

    ; Stop prior PCM and reset FIFO
    stz AUDIO_RATE
    lda #$80
    sta AUDIO_CTRL
    lda #$08
    trb VERA_IEN

    ; Clear Bank 7 state block ($BE00..$BE1F)
    phx
    ldx #$1F
@clr:
    stz $BE00,x
    dex
    bpl @clr
    plx

    ; Phrase header table at $A000 (4 bytes/phrase, offsets relative to $A000)
    lda $A000,x
    sta ess_p_pitch
    lda $A001,x
    clc
    adc #$A0
    sta ess_p_pitch+1

    lda $A002,x
    sta ess_p_frame
    lda $A003,x
    clc
    adc #$A0
    sta ess_p_frame+1

    lda #$FF
    sta ess_pitch_cnt
    lda #$C3
    sta ess_nmi_state
    lda #1
    sta ess_cnt_sil
    lda #7
    sta ess_last_samp
    lda #1
    sta x16_ess_active

    jsr ess_next_frame
    jsr ess_build_period

    ; 8-bit mono PCM, max volume ($0F); prefill 2048 samples into 4 KiB FIFO
    lda #$0F
    sta AUDIO_CTRL
    stz ess_samp_lo
    lda #$08                ; 2048 samples
    sta ess_samp_hi
    jsr ess_fill_fifo

    ; Start VERA PCM at ~10,300 Hz (27 * 48828.125 / 128) & arm AFLOW IRQ
    lda #27
    sta AUDIO_RATE
    lda #$08
    tsb VERA_IEN

    pla
    sta RAM_BANK
    plp
    rts

; Called from x16_irq when VERA AFLOW ($9F27 & $08) is set. Preserves RAM_BANK.
x16_ess_irq:
    lda x16_ess_active
    beq @stop_pcm
    lda RAM_BANK
    pha
    lda #ESS_BANK
    sta RAM_BANK
    stz ess_samp_lo
    lda #$04                ; Refill 1024 samples (clears AFLOW cleanly)
    sta ess_samp_hi
    jsr ess_fill_fifo
    pla
    sta RAM_BANK
    rts
@stop_pcm:
    stz AUDIO_RATE
    lda #$08
    trb VERA_IEN
    rts

; Synthesize ess_samp_lo/hi samples into AUDIO_DATA ($9F3D). Bank 7 active.
; Pads with zero silence after phrase end so AFLOW clears while the FIFO drains.
ess_fill_fifo:
@loop:
    lda ess_samp_lo
    ora ess_samp_hi
    beq @done
    lda x16_ess_active
    beq @pad_zero
    jsr ess_step_sample
    bra @write_s
@pad_zero:
    lda #0
@write_s:
    sta AUDIO_DATA
    lda ess_samp_lo
    bne :+
    dec ess_samp_hi
:   dec ess_samp_lo
    bra @loop
@done:
    rts

; Advance one ESS tick (~10,126 Hz) and return signed 8-bit PCM sample in A.
ess_step_sample:
    lda ess_nmi_state
    cmp #$83
    beq @st_fwd
    cmp #$A4
    beq @st_rev
    cmp #$C3
    beq @st_sil0
    cmp #$D9
    beq @st_sil1
    ; $E1 = stop
    lda #7
    sta ess_last_samp
    stz x16_ess_active
    bra @ret_pcm

@st_fwd:
    ldx ess_cur_idx
    lda ESS_WAVE,x
    lsr a
    and #$0F
    sta ess_last_samp
    dec ess_cnt_fwd
    bne @fwd_inc
    lda #$A4
    sta ess_nmi_state
    bra @ret_pcm
@fwd_inc:
    inc ess_cur_idx
    bra @ret_pcm

@st_rev:
    ldx ess_cur_idx
    lda ESS_WAVE,x
    lsr a
    and #$0F
    sta ess_last_samp
    dec ess_cnt_rev
    bne @rev_dec
    lda ess_cnt_sil
    beq @rev_done
    lda #$C3
    sta ess_nmi_state
    bra @ret_pcm
@rev_done:
    jsr ess_period_done
    bra @ret_pcm
@rev_dec:
    dec ess_cur_idx
    bra @ret_pcm

@st_sil0:
    lda #7
    sta ess_last_samp
    dec ess_cnt_sil
    beq @s0_done
    lda #$D9
    sta ess_nmi_state
    bra @ret_pcm
@s0_done:
    jsr ess_period_done
    bra @ret_pcm

@st_sil1:
    dec ess_cnt_sil
    bne @ret_pcm
    jsr ess_period_done

@ret_pcm:
    ldx ess_last_samp
    lda ess_pcm_tbl,x
    rts

; Period boundary callback (matches c64_ess_period_done)
ess_period_done:
    lda ess_next_nmi
    sta ess_nmi_state
    lda ess_wave_base
    sta ess_cur_idx
    lda ess_half_len
    sta ess_cnt_fwd
    sta ess_cnt_rev
    lda ess_sil_len
    sta ess_cnt_sil

    inc ess_per_cnt
    bne @not_end_per
    inc ess_frame_rep
    bne :+
    jsr ess_next_frame
:   jmp ess_build_period

@not_end_per:
    lda ess_phase_hnd
    cmp #1
    beq @ph_voiced
    cmp #2
    beq @ph_unv
    rts

@ph_voiced:
    lda ess_prev_base
    cmp ess_wave_base
    beq :+
    jsr ess_interp
:   jmp ess_pitch_step

@ph_unv:
    lda ess_half_len
    cmp #$10
    bne @unv_step
    lda ess_wave_base
    and #$40
    sta ess_wave_base
    lda ess_unv_len
    sta ess_half_len
    rts
@unv_step:
    lda ess_half_len
    sec
    sbc ess_unv_step
    sta ess_half_len
    lda ess_wave_base
    clc
    adc ess_unv_step
    sta ess_wave_base
    rts

ess_pitch_step:
    inc ess_pitch_cnt
    beq @p_new
    clc
    lda ess_pitch_val
    adc ess_pitch_dlt
    sta ess_pitch_val
    lsr a
    sta ess_sil_len
    rts
@p_new:
    lda (ess_p_pitch)
    tax
    and #$FE
    sta ess_pitch_val
    txa
    and #$01
    asl a
    asl a
    asl a
    asl a
    sta ess_tmp0
    inc ess_p_pitch
    bne :+
    inc ess_p_pitch+1
:   lda (ess_p_pitch)
    tax
    lsr a
    lsr a
    lsr a
    lsr a
    ora ess_tmp0
    ora #$E0
    sta ess_pitch_cnt
    txa
    and #$0F
    tax
    lda ess_delta_tbl,x
    sta ess_pitch_dlt
    inc ess_p_pitch
    bne :+
    inc ess_p_pitch+1
:   lda ess_pitch_val
    lsr a
    sta ess_sil_len
    rts

ess_interp:
    lda ess_wave_base
    and #$40
    eor #$40
    ora #$20
    sta ess_tmp0            ; dst
    ldy #0
@iloop:
    cpy ess_half_len
    bcs @idone
    tya
    clc
    adc ess_prev_base
    tax
    lda ESS_WAVE,x
    sta ess_tmp1
    tya
    clc
    adc ess_wave_base
    tax
    lda ESS_WAVE,x
    sec                     ; +1 rounding
    adc ess_tmp1
    ror a                   ; >> 1 (with carry)
    sta ess_tmp2
    tya
    clc
    adc ess_tmp0
    tax
    lda ess_tmp2
    sta ESS_WAVE,x
    iny
    bra @iloop
@idone:
    lda ess_tmp0
    sta ess_wave_base
    rts

; Impossible Mission (C64_ESS_FMT_IM) 4-byte frame descriptor decoder
ess_next_frame:
    lda ess_mode_flag
    and #$80                ; IM stop bit = $80
    beq @nf_read
    stz ess_build_hnd
    rts
@nf_read:
    ldy #0
    lda (ess_p_frame),y
    sta ess_tmp3            ; f0
    ora #$C0
    sta ess_frame_rep
    iny
    lda (ess_p_frame),y
    sta ess_tmp0            ; f1
    lsr a
    lsr a
    lsr a
    ora #$E0
    sta ess_per_reload
    lda ess_tmp0
    and #$04
    beq @nf_wave
    ; Silence frame: mode_flag = f3
    ldy #3
    lda (ess_p_frame),y
    sta ess_mode_flag
    stz ess_phase_hnd
    lda #1
    sta ess_build_hnd
    bra @nf_adv
@nf_wave:
    iny                     ; Y = 2 (f2)
    lda (ess_p_frame),y
    sta ess_p_data
    iny                     ; Y = 3 (f3)
    lda (ess_p_frame),y
    sta ess_mode_flag
    and #$3F
    clc
    adc #$A0                ; Base $A000 in Bank 7
    sta ess_p_data+1
    lda #$83
    sta ess_next_nmi
    lda ess_tmp0
    and #$03
    cmp #2
    bcs @nf_voiced
    ; Unvoiced (mode 0 or 1)
    ldx #$20
    lda ess_tmp3            ; f0
    and #$40
    beq :+
    ldx #$40
:   stx ess_unv_len
    txa
    lsr a
    lsr a
    lsr a
    sta ess_unv_step
    lda #2
    sta ess_phase_hnd
    stz ess_sil_len
    lda ess_tmp0
    and #$01
    bne :+
    lda #3
    bra @nf_sb
:   lda #2
@nf_sb:
    sta ess_build_hnd
    bra @nf_adv
@nf_voiced:
    lda ess_tmp3            ; f0
    rol a
    rol a
    rol a
    and #$03
    tax
    lda ess_len_tbl,x
    sta ess_half_len
    lda #1
    sta ess_phase_hnd
    lda ess_tmp0
    and #$01
    bne :+
    lda #5
    bra @nf_sb
:   lda #4
    bra @nf_sb
@nf_adv:
    clc
    lda ess_p_frame
    adc #4
    sta ess_p_frame
    bcc :+
    inc ess_p_frame+1
:   rts

ess_build_period:
    lda ess_per_reload
    sta ess_per_cnt
    lda ess_wave_base
    and #$40
    eor #$40
    tax                     ; x_start
    lda ess_build_hnd
    beq @b_stop
    cmp #1
    beq @b_sil
    cmp #2
    beq @b_1bit
    cmp #3
    beq @b_2bit_u
    cmp #4
    beq @b_2bit_v
    ; 5 = 4-bit voiced
    stx ess_prev_base
    txa
    clc
    adc ess_half_len
    sta ess_end_x
    jsr ess_dec_4bit
    bra @b_voiced_tail
@b_stop:
    lda #$E1
    sta ess_next_nmi
    rts
@b_sil:
    lda #$C3
    sta ess_next_nmi
    lda #$80
    sta ess_sil_len
    rts
@b_1bit:
    stx ess_wave_base
    lda ess_unv_len
    sta ess_half_len
    txa
    clc
    adc ess_unv_len
    sta ess_end_x
    jmp ess_dec_1bit
@b_2bit_u:
    stx ess_wave_base
    lda ess_unv_len
    sta ess_half_len
    txa
    clc
    adc ess_unv_len
    sta ess_end_x
    lda #1                  ; force_scale1 = 1
    jmp ess_dec_2bit
@b_2bit_v:
    stx ess_prev_base
    txa
    clc
    adc ess_half_len
    sta ess_end_x
    lda #0                  ; force_scale1 = 0
    jsr ess_dec_2bit
@b_voiced_tail:
    lda ess_mode_flag
    and #$40                ; IM skip_mask = $40
    beq @b_do_interp
    lda ess_mode_flag
    eor #$40
    sta ess_mode_flag
    lda ess_prev_base
    sta ess_wave_base
    jmp ess_pitch_step
@b_do_interp:
    jsr ess_interp
    jmp ess_pitch_step

; X = x_start, ess_end_x = end, A = force_scale1
ess_dec_2bit:
    sta ess_tmp0
    lda (ess_p_data)
    inc ess_p_data
    bne :+
    inc ess_p_data+1
:   ldy ess_tmp0
    beq :+
    and #$FC
    ora #$01
:   sta ess_tmp1
    and #$03
    asl a
    asl a
    sta ess_scale
    lsr ess_tmp1
    lsr ess_tmp1
    lda #3
    sta ess_tmp2
@d2_first:
    lda ess_tmp1
    and #$03
    ora ess_scale
    tay
    lda ess_qtbl,y
    sta ESS_WAVE,x
    inx
    lsr ess_tmp1
    lsr ess_tmp1
    dec ess_tmp2
    bne @d2_first
@d2_loop:
    cpx ess_end_x
    beq @d2_done
    lda (ess_p_data)
    sta ess_tmp1
    inc ess_p_data
    bne :+
    inc ess_p_data+1
:   lda #4
    sta ess_tmp2
@d2_byte:
    cpx ess_end_x
    beq @d2_done
    lda ess_tmp1
    and #$03
    ora ess_scale
    tay
    lda ess_qtbl,y
    sta ESS_WAVE,x
    inx
    lsr ess_tmp1
    lsr ess_tmp1
    dec ess_tmp2
    bne @d2_byte
    bra @d2_loop
@d2_done:
    rts

ess_dec_4bit:
    lda (ess_p_data)
    inc ess_p_data
    bne :+
    inc ess_p_data+1
:   lsr a
    lsr a
    lsr a
    and #$1E
    sta ESS_WAVE,x
    inx
@d4_loop:
    cpx ess_end_x
    beq @d4_done
    lda (ess_p_data)
    sta ess_tmp1
    inc ess_p_data
    bne :+
    inc ess_p_data+1
:   asl a
    and #$1E
    sta ESS_WAVE,x
    inx
    cpx ess_end_x
    beq @d4_done
    lda ess_tmp1
    lsr a
    lsr a
    lsr a
    and #$1E
    sta ESS_WAVE,x
    inx
    bra @d4_loop
@d4_done:
    rts

ess_dec_1bit:
    lda (ess_p_data)
    inc ess_p_data
    bne :+
    inc ess_p_data+1
:   lsr a
    lsr a
    sta ess_tmp1
    lda #6
    sta ess_tmp2
@d1_bits:
    cpx ess_end_x
    beq @d1_done
    lsr ess_tmp1
    lda #$0E
    bcc :+
    lda #$10
:   sta ESS_WAVE,x
    inx
    dec ess_tmp2
    bne @d1_bits
    cpx ess_end_x
    beq @d1_done
    lda (ess_p_data)
    sta ess_tmp1
    inc ess_p_data
    bne :+
    inc ess_p_data+1
:   lda #8
    sta ess_tmp2
    bra @d1_bits
@d1_done:
    rts

ess_delta_tbl:
    .byte $F4,$F6,$F8,$FA,$FC,$FE,$FF,$00
    .byte $01,$02,$04,$06,$08,$0A,$0C,$0E
ess_len_tbl:
    .byte $08,$10,$18,$20
ess_qtbl:
    .byte $0E,$0E,$0E,$0E
    .byte $0C,$0E,$10,$12
    .byte $08,$0C,$10,$14
    .byte $02,$0A,$12,$1A
ess_pcm_tbl:
    .byte $90,$A0,$B0,$C0,$D0,$E0,$F0,$00
    .byte $10,$20,$30,$40,$50,$60,$70,$7F
