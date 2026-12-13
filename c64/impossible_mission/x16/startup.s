; Native Commander X16 shell for Impossible Mission (C64 -> X16 port).
; Game code and all gameplay logic come directly from cc8b C
; (impossible_mission_c64.c). Hardware video, audio, and joystick live here.
;
; Memory map:
;   ZP $22..$3F    : X16 shell & video scratch (cc8b core uses $40..$FF)
;   RAM $0700..$073F : X16 runtime status / counters
;   MAIN $0801..$9EFF: BASIC stub + shell + cc8b CODE + DATA + BSS
;   HiRAM Bank 1   : Core RODATA (IMRODATA.BIN) — active during all C calls!
;   HiRAM Bank 2   : Charsets (elevator $A000, room $A800, pocket $B000),
;                    minimap border ($B800), Colodore RGB table ($B840)
;   HiRAM Bank 3   : VIC Bank 1 sprites $00..$7F ($A000..$BFFF)
;   HiRAM Bank 4   : VIC Bank 1 sprites $80..$FF ($A000..$BFFF)

.setcpu "65C02"
.include "x16_layout.inc"

.import im_boot, im_frame
.import x16_video_init, x16_video_present
.import x16_audio_init, x16_audio_update, x16_audio_irq, x16_audio_silence
.import x16_ess_active
.import __BSS_RUN__, __BSS_SIZE__
.import __HIRAM_BSS_RUN__, __HIRAM_BSS_SIZE__
.import __GOLDEN_BSS_RUN__, __GOLDEN_BSS_SIZE__
.import __BANK5_BSS_RUN__, __BANK5_BSS_SIZE__
.export x16_entry, x16_loop, x16_irq
.export x16_status, x16_frame_count, x16_pending_ticks

RAM_BANK    = $00
ROM_BANK    = $01

SETLFS      = $FFBA
SETNAM      = $FFBD
LOAD        = $FFD5
JOYSTICK_GET = $FF56
JOYSTICK_SCAN = $FF53

; ZP $22..$2A
s_ptr       = $22
s_joy_a     = $24
s_joy_x     = $25
s_mask      = $26
s_a         = $27
s_b         = $28
s_tmp       = $29

; Shell status block ($0700..$073F)
x16_status        = $0700   ; 1=loading, 2=booting, 3=running, $80+=load err
x16_frame_count   = $0701   ; 32-bit completed frames
x16_pending_ticks = $0705   ; queued 60Hz VSYNC ticks
old_irq           = $0706   ; saved $0314/$0315
intro_speech_st   = $0708   ; 1=wait phrase 2, 2=pause, 0=done
intro_speech_wait = $0709   ; 32-frame pause between "Another visitor." & "Stay awhile..."

.segment "LOADADDR"
    .word $0801

.segment "BASIC"
    .word basic_end, 2026
    .byte $9E, "2061", 0    ; SYS 2061 ($080D)
basic_end:
    .word 0

.segment "STARTUP"
x16_entry:
    sei
    cld
    ldx #$FF
    txs
    stz ROM_BANK

    lda #1
    sta x16_status
    cli

.macro load_bank fname, flen, bankno
    lda #bankno
    sta RAM_BANK
    lda #flen
    ldx #<fname
    ldy #>fname
    jsr load_file_a000
.endmacro

    load_bank name_rodata, 12, 1
    load_bank name_bank2,  11, 2
    load_bank name_bank3,  11, 3
    load_bank name_bank4,  11, 4
    load_bank name_bank5,  11, 5
    load_bank name_bank6,  11, 6
    load_bank name_bank7,  11, 7

    sei
    lda #1
    sta RAM_BANK

    ; Zero BSS segment
    lda #<__BSS_RUN__
    sta s_ptr
    lda #>__BSS_RUN__
    sta s_ptr+1
    ldy #0
    ldx #>__BSS_SIZE__
    lda #0
    cpx #0
    beq @bss_rem
@bss_page:
    sta (s_ptr),y
    iny
    bne @bss_page
    inc s_ptr+1
    dex
    bne @bss_page
@bss_rem:
    ldy #<__BSS_SIZE__
    beq @bss_done
@bss_tail:
    dey
    sta (s_ptr),y
    bne @bss_tail
@bss_done:
    ; Zero HIRAM_BSS segment in Bank 1
    lda #<__HIRAM_BSS_RUN__
    sta s_ptr
    lda #>__HIRAM_BSS_RUN__
    sta s_ptr+1
    ldy #0
    ldx #>__HIRAM_BSS_SIZE__
    lda #0
    cpx #0
    beq @hbss_rem
@hbss_page:
    sta (s_ptr),y
    iny
    bne @hbss_page
    inc s_ptr+1
    dex
    bne @hbss_page
@hbss_rem:
    ldy #<__HIRAM_BSS_SIZE__
    beq @hbss_done
@hbss_tail:
    dey
    sta (s_ptr),y
    bne @hbss_tail
@hbss_done:
    ; Zero GOLDEN_BSS ($0400..$06FF)
    lda #<__GOLDEN_BSS_RUN__
    sta s_ptr
    lda #>__GOLDEN_BSS_RUN__
    sta s_ptr+1
    ldy #0
    ldx #>__GOLDEN_BSS_SIZE__
    lda #0
    cpx #0
    beq @gbss_rem
@gbss_page:
    sta (s_ptr),y
    iny
    bne @gbss_page
    inc s_ptr+1
    dex
    bne @gbss_page
@gbss_rem:
    ldy #<__GOLDEN_BSS_SIZE__
    beq @gbss_done
@gbss_tail:
    dey
    sta (s_ptr),y
    bne @gbss_tail
@gbss_done:
    ; Zero BANK5_BSS in Bank 5, then restore Bank 1
    lda #5
    sta RAM_BANK
    lda #<__BANK5_BSS_RUN__
    sta s_ptr
    lda #>__BANK5_BSS_RUN__
    sta s_ptr+1
    ldy #0
    ldx #>__BANK5_BSS_SIZE__
    lda #0
    cpx #0
    beq @b5_rem
@b5_page:
    sta (s_ptr),y
    iny
    bne @b5_page
    inc s_ptr+1
    dex
    bne @b5_page
@b5_rem:
    ldy #<__BANK5_BSS_SIZE__
    beq @b5_done
@b5_tail:
    dey
    sta (s_ptr),y
    bne @b5_tail
@b5_done:
    lda #1
    sta RAM_BANK

    lda #2
    sta x16_status

    lda #$37
    sta IM_INPUT_RASTER
    stz IM_INPUT_JOY
    stz IM_INPUT_OVERLAP
    lda #$FF
    sta IM_INPUT_TERM

    jsr im_boot
    jsr x16_video_init
    jsr x16_video_present
    jsr x16_audio_init

    ; Start counting after the KERNAL loads and video initialization.
    ; Clear both the completed frame count and queued ticks under SEI.
    ldx #(x16_pending_ticks - x16_frame_count)
@clr_ticks:
    stz x16_frame_count,x
    dex
    bpl @clr_ticks

    ; Install 60 Hz VERA VSYNC IRQ handler
    lda $0314
    sta old_irq
    lda $0315
    sta old_irq+1
    lda #<x16_irq
    sta $0314
    lda #>x16_irq
    sta $0315
    lda #$01
    sta $9F27               ; Discard a stale VSYNC from startup
    sta $9F26               ; VERA IEN: VSYNC only

    lda #3
    sta x16_status
    ; Queue opening 1984 ESS greeting: Phrase 2 ("Another visitor.") -> Phrase 3 ("Stay awhile...")
    lda #3
    sta IM_SPEECH_REQ
    lda #1
    sta intro_speech_st
    stz intro_speech_wait
    cli

x16_loop:
    lda x16_pending_ticks
    beq x16_loop
    dec x16_pending_ticks   ; Atomic consume, even if VSYNC arrived after LDA

    jsr read_input
    jsr compute_overlap

    ; Ensure Bank 1 (RODATA) is active for cc8b core
    lda #1
    sta RAM_BANK
    lda x16_frame_count
    eor #$37
    sta IM_INPUT_RASTER
    jsr im_frame
    jsr x16_audio_update

    ; Chain Phrase 3 ("Stay awhile... stay forever!") 32 frames after Phrase 2 finishes
    lda intro_speech_st
    beq @no_intro_chain
    cmp #1
    bne @intro_pause
    lda x16_ess_active
    bne @no_intro_chain
    lda #2
    sta intro_speech_st
    lda #32
    sta intro_speech_wait
    bra @no_intro_chain
@intro_pause:
    dec intro_speech_wait
    bne @no_intro_chain
    stz intro_speech_st
    lda #4                  ; Phrase 3 (1-based) = "Stay awhile... stay forever!"
    sta IM_SPEECH_REQ
@no_intro_chain:

    jsr x16_video_present

    inc x16_frame_count
    bne x16_loop
    inc x16_frame_count+1
    bne x16_loop
    inc x16_frame_count+2
    bne x16_loop
    inc x16_frame_count+3
    bra x16_loop

; -------------------------------------------------------------------------
; VERA AFLOW (ESS PCM speech refill) + 60 Hz VERA VSYNC IRQ
; Protects RAM_BANK and both VERA address ports around ROM CINV handler.
; -------------------------------------------------------------------------
x16_irq:
    cld
    lda $9F27               ; VERA ISR
    and #$08                ; AFLOW (PCM FIFO < 1 KiB)
    beq @chk_vsync
    jsr x16_audio_irq
@chk_vsync:
    lda $9F27
    and #$01                ; VSYNC
    beq @irq_done
    inc x16_pending_ticks
    bne @kernal_irq
    dec x16_pending_ticks   ; Saturate at $FF instead of wrapping to empty
@kernal_irq:
    lda RAM_BANK
    pha
    lda $9F25
    pha
    stz $9F25
    lda $9F20
    pha
    lda $9F21
    pha
    lda $9F22
    pha
    lda #1
    sta $9F25
    lda $9F20
    pha
    lda $9F21
    pha
    lda $9F22
    pha
    stz $9F25
    lda #>@after_kernal
    pha
    lda #<@after_kernal
    pha
    php
    pha
    phx
    phy
    jmp (old_irq)
@after_kernal:
    lda #1
    sta $9F25
    pla
    sta $9F22
    pla
    sta $9F21
    pla
    sta $9F20
    stz $9F25
    pla
    sta $9F22
    pla
    sta $9F21
    pla
    sta $9F20
    pla
    sta $9F25
    pla
    sta RAM_BANK
@irq_done:
    ply
    plx
    pla
    rti

; -------------------------------------------------------------------------
; Load file with 2-byte PRG header into currently selected HiRAM bank ($A000)
; -------------------------------------------------------------------------
load_file_a000:
    jsr SETNAM
    lda #1                  ; LFN
    ldx #8                  ; Device 8 (host/SD)
    ldy #1                  ; Secondary 1: honor 2-byte PRG load address ($A000)
    jsr SETLFS
    lda #0                  ; Load to RAM
    jsr LOAD
    bcs @load_err
    rts
@load_err:
    ora #$80
    sta x16_status
@halt:
    bra @halt

; -------------------------------------------------------------------------
; Read X16 keyboard-joystick (0) + gamepad (1) -> IM_INPUT_JOY
; X16 JOYSTICK_GET returns active-LOW bits in A:
;   bit 7=B, 6=Y, 5=Sel, 4=Start, 3=Up, 2=Down, 1=Left, 0=Right
;   X bit 7=A
; IM_JOY_* active-HIGH:
;   bit 0=Up, 1=Down, 2=Left, 3=Right, 4=Fire
; -------------------------------------------------------------------------
read_input:
    jsr JOYSTICK_SCAN
    lda #0
    jsr JOYSTICK_GET
    sta s_joy_a
    stx s_joy_x
    lda #1
    jsr JOYSTICK_GET
    and s_joy_a
    sta s_joy_a
    txa
    and s_joy_x
    sta s_joy_x

    stz s_mask
    lda s_joy_a
    eor #$FF                ; active-HIGH
    sta s_joy_a
    and #$08                ; Up
    beq :+
    lda #$01
    tsb s_mask
:   lda s_joy_a
    and #$04                ; Down
    beq :+
    lda #$02
    tsb s_mask
:   lda s_joy_a
    and #$02                ; Left
    beq :+
    lda #$04
    tsb s_mask
:   lda s_joy_a
    and #$01                ; Right
    beq :+
    lda #$08
    tsb s_mask
:   lda s_joy_a
    and #$C0                ; B or Y
    bne @fire
    lda s_joy_x
    eor #$FF
    and #$80                ; A
    beq @done_joy
@fire:
    lda #$10
    tsb s_mask
@done_joy:
    lda s_mask
    sta IM_INPUT_JOY
    rts

; -------------------------------------------------------------------------
; Lightweight sprite bounding overlap approximation (agent sprite 1 vs
; hazard sprites 0 and 4..7) -> IM_INPUT_OVERLAP (matches VIC-II $D01E).
; -------------------------------------------------------------------------
compute_overlap:
    stz IM_INPUT_OVERLAP
    lda IM_IN_ROOM
    beq @ov_done
    lda IM_SPR_ENABLED
    and #$02                ; Agent sprite 1 enabled?
    beq @ov_done

    ; Check sprite 0 and sprites 4..7 against sprite 1
    ldx #0
    jsr @chk_one
    ldx #4
@ov_loop:
    jsr @chk_one
    inx
    cpx #8
    bcc @ov_loop
@ov_done:
    rts

@chk_one:
    lda im_bit_mask_local,x
    and IM_SPR_ENABLED
    beq @ov_no
    ; |y[x] - y[1]| < 18
    lda IM_SPR_Y,x
    sec
    sbc IM_SPR_Y+1
    bcs :+
    eor #$FF
    inc a
:   cmp #18
    bcs @ov_no
    ; |(x[x]/2) - (x[1]/2)| < 12 (or 20 if sprite 0 expanded)
    lda IM_SPR_X_LO,x
    lsr a
    sta s_a
    lda im_bit_mask_local,x
    and IM_SPR_X_MSB
    beq :+
    lda #$80
    tsb s_a
:   lda IM_SPR_X_LO+1
    lsr a
    sta s_b
    lda IM_SPR_X_MSB
    and #$02
    beq :+
    lda #$80
    tsb s_b
:   lda s_a
    sec
    sbc s_b
    bcs :+
    eor #$FF
    inc a
:   sta s_tmp
    lda #11
    cpx #0
    bne :+
    lda IM_SPR_EXPX
    and #$01
    beq :+
    lda #22
:   cmp s_tmp
    bcc @ov_no
    lda im_bit_mask_local,x
    ora #$02
    ora IM_INPUT_OVERLAP
    sta IM_INPUT_OVERLAP
@ov_no:
    rts

im_bit_mask_local:
    .byte $01, $02, $04, $08, $10, $20, $40, $80

name_rodata: .byte "IMRODATA.BIN"
name_bank2:  .byte "IMBANK2.BIN"
name_bank3:  .byte "IMBANK3.BIN"
name_bank4:  .byte "IMBANK4.BIN"
name_bank5:  .byte "IMBANK5.BIN"
name_bank6:  .byte "IMBANK6.BIN"
name_bank7:  .byte "IMBANK7.BIN"
