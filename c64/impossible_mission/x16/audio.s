; Commander X16 audio adapter for Impossible Mission.
; Reuses the shared C64 SID -> VERA PSG shim (ports/c64/shared/x16_sid_psg.s).

.setcpu "65C02"
.include "x16_layout.inc"

C64_SID_REGS = im_x16_sid_regs
.include "../../shared/x16_sid_psg.s"

.export x16_audio_init, x16_audio_update, x16_audio_silence

.segment "BSS"
im_x16_sid_regs: .res 25

.segment "CODE"

x16_audio_init:
    ldx #24
@clr:
    stz im_x16_sid_regs,x
    dex
    bpl @clr
    lda #$0F
    sta im_x16_sid_regs+$18
    jmp c64_sid_x16_init

x16_audio_silence:
    jmp c64_sid_x16_silence

; Synthesize Impossible Mission's logical sound events into C64 SID registers
; and feed them to the shared VERA PSG shim.
x16_audio_update:
    lda #$0F
    sta im_x16_sid_regs+$18

    ; Voice 1 & 2: Elevator motor hum ($85B3) when elev_motor_on != 0
    lda IM_ELEV_MOTOR_ON
    beq @motor_off
    lda IM_LFSR_A
    lsr a
    lsr a
    sta $2B
    lda IM_LFSR_A
    and #$01
    beq @lo0
    lda #$80
@lo0:
    sta im_x16_sid_regs+$00
    sta im_x16_sid_regs+$07
    lda IM_ELEV_PITCH_A
    eor $2B
    sta im_x16_sid_regs+$01
    lda #$21                ; Sawtooth gate on
    sta im_x16_sid_regs+$04
    lda #$8F
    sta im_x16_sid_regs+$06
    lda IM_ELEV_PITCH_B
    eor $2B
    sta im_x16_sid_regs+$08
    lda #$81                ; Noise gate on
    sta im_x16_sid_regs+$0B
    lda #$8F
    sta im_x16_sid_regs+$0D
    bra @voice3

@motor_off:
    ; Voice 1: Robot plasma crackle when robot_plasma != 0
    lda IM_ROBOT_PLASMA
    beq @no_plasma
    lda #$18
    sta im_x16_sid_regs+$01
    lda #$81                ; Noise
    sta im_x16_sid_regs+$04
    lda #$8F
    sta im_x16_sid_regs+$06
    bra @no_v2
@no_plasma:
    stz im_x16_sid_regs+$04
@no_v2:
    stz im_x16_sid_regs+$0B

@voice3:
    ; Voice 3: Footstep click / robot turn hum
    lda IM_FOOTSTEP_SFX
    beq @check_turn
    lda #$0A
    sta im_x16_sid_regs+$0F
    lda #$81
    sta im_x16_sid_regs+$12
    lda #$6F
    sta im_x16_sid_regs+$14
    bra @push
@check_turn:
    lda IM_ROBOT_TURN_SFX
    beq @v3_off
    lda #$04
    sta im_x16_sid_regs+$0F
    lda #$11                ; Triangle
    sta im_x16_sid_regs+$12
    lda #$4F
    sta im_x16_sid_regs+$14
    bra @push
@v3_off:
    stz im_x16_sid_regs+$12

@push:
    jmp c64_sid_x16_update
