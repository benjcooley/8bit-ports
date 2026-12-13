; Commander X16 audio adapter for Impossible Mission.
; Combines the shared C64 SID -> VERA PSG shim (ports/c64/shared/x16_sid_psg.s)
; with the 65C02 VERA PCM ESS digitized speech engine (ess_speech.s).

.setcpu "65C02"
.include "x16_layout.inc"

C64_SID_REGS = im_x16_sid_regs
.include "../../shared/x16_sid_psg.s"

.import x16_ess_init, x16_ess_start, x16_ess_irq, x16_ess_active
.export x16_audio_init, x16_audio_update, x16_audio_irq, x16_audio_silence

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
    jsr c64_sid_x16_init
    jmp x16_ess_init

x16_audio_silence:
    jsr c64_sid_x16_silence
    jmp x16_ess_init

x16_audio_irq:
    jmp x16_ess_irq

; Synthesize Impossible Mission's logical sound events into C64 SID registers
; and feed them to the shared VERA PSG shim + trigger VERA PCM ESS speech.
x16_audio_update:
    ; Dispatch any pending ESS speech phrase (1..8)
    lda IM_SPEECH_REQ
    beq @no_speech
    stz IM_SPEECH_REQ
    jsr x16_ess_start
@no_speech:

    ; Electrocution / fall-scream death sequence ($95E8..$97D6)
    lda IM_DEATH_TIMER
    beq @alive
    stz im_x16_sid_regs+$04
    lda IM_TIMEOUT
    cmp #$02
    beq @death_quiet
    lda IM_DEATH_TIMER
    cmp #$07
    bcc @death_quiet
    lda IM_DEATH_VOL
    asl a
    sta im_x16_sid_regs+$18
    stz im_x16_sid_regs+$07
    lda #$04
    sta im_x16_sid_regs+$08
    stz im_x16_sid_regs+$09
    lda #$0F
    sta im_x16_sid_regs+$0A
    stz im_x16_sid_regs+$0C
    lda #$F0
    sta im_x16_sid_regs+$0D
    lda #$41                ; Voice 2 Pulse gate on ($0400, PW=$0F00)
    sta im_x16_sid_regs+$0B
    stz im_x16_sid_regs+$0E
    lda #$E0
    sta im_x16_sid_regs+$0F
    stz im_x16_sid_regs+$13
    lda #$70
    sta im_x16_sid_regs+$14
    lda #$81                ; Voice 3 Noise gate on ($E000)
    sta im_x16_sid_regs+$12
    jmp c64_sid_x16_update
@death_quiet:
    stz im_x16_sid_regs+$0B
    stz im_x16_sid_regs+$12
    jmp c64_sid_x16_update

@alive:
    lda #$0A
    sta im_x16_sid_regs+$18

    ; Simon-Says 3-octave shimmering pulse chime ($A929..$A9F7)
    lda IM_SIMON_FREQ
    ora IM_SIMON_FREQ+1
    beq @no_simon
    lda IM_FRAME
    and #$0F
    ora #$08
    sta im_x16_sid_regs+$03
    sta im_x16_sid_regs+$0A
    sta im_x16_sid_regs+$11
    stz im_x16_sid_regs+$02
    stz im_x16_sid_regs+$09
    stz im_x16_sid_regs+$10
    ; Voice 3 = f
    lda IM_SIMON_FREQ
    sta im_x16_sid_regs+$0E
    lda IM_SIMON_FREQ+1
    sta im_x16_sid_regs+$0F
    lda #$58
    sta im_x16_sid_regs+$13
    stz im_x16_sid_regs+$14
    ; Voice 2 = f >> 1
    lda IM_SIMON_FREQ+1
    lsr a
    sta im_x16_sid_regs+$08
    lda IM_SIMON_FREQ
    ror a
    sta im_x16_sid_regs+$07
    lda #$5A
    sta im_x16_sid_regs+$0C
    stz im_x16_sid_regs+$0D
    ; Voice 1 = f >> 2
    lda im_x16_sid_regs+$08
    lsr a
    sta im_x16_sid_regs+$01
    lda im_x16_sid_regs+$07
    ror a
    sta im_x16_sid_regs+$00
    lda #$5A
    sta im_x16_sid_regs+$05
    stz im_x16_sid_regs+$06
    lda #$41                ; Pulse gate on all 3 voices
    sta im_x16_sid_regs+$04
    sta im_x16_sid_regs+$0B
    sta im_x16_sid_regs+$12
    jmp c64_sid_x16_update
@no_simon:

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
    ; Voice 1: Robot patrol hum ($9244) when in room with active robots
    lda IM_IN_ROOM
    beq @v1_off
    lda IM_TERMINAL_REQ
    bne @v1_off
    lda IM_JUMP_STATE
    cmp #$FF
    bne @v1_off
    lda IM_ROBOT_LIST_END
    bmi @v1_off
    stz im_x16_sid_regs+$00
    lda IM_LFSR_B
    lsr a
    sta im_x16_sid_regs+$01
    stz im_x16_sid_regs+$02
    lda #$08
    sta im_x16_sid_regs+$03
    stz im_x16_sid_regs+$05
    lda #$40
    sta im_x16_sid_regs+$06
    lda #$41                ; Pulse gate on
    sta im_x16_sid_regs+$04
    bra @check_v2
@v1_off:
    stz im_x16_sid_regs+$04

@check_v2:
    ; Voice 2: Robot turning chirp ($9220)
    lda IM_ROBOT_TURN_SFX
    beq @v2_off
    stz im_x16_sid_regs+$07
    lda IM_LFSR_A
    asl a
    eor #$20
    sta im_x16_sid_regs+$08
    stz im_x16_sid_regs+$0C
    lda #$40
    sta im_x16_sid_regs+$0D
    lda #$11                ; Triangle gate on
    sta im_x16_sid_regs+$0B
    bra @voice3
@v2_off:
    stz im_x16_sid_regs+$0B

@voice3:
    ; Voice 3: Pocket computer short triangle beep ($3F87), plasma ($9265), or footsteps ($8E77)
    lda IM_SFX_TIMER
    beq @check_plasma
    lda IM_SFX_FREQ
    ora IM_SFX_FREQ+1
    beq @check_plasma
    lda IM_SFX_FREQ
    sta im_x16_sid_regs+$0E
    lda IM_SFX_FREQ+1
    sta im_x16_sid_regs+$0F
    stz im_x16_sid_regs+$13
    lda #$F0
    sta im_x16_sid_regs+$14
    lda #$11                ; Triangle gate on
    sta im_x16_sid_regs+$12
    bra @push
@check_plasma:
    lda IM_ROBOT_PLASMA
    beq @check_foot
    lda #$04
    sta im_x16_sid_regs+$0E
    sta im_x16_sid_regs+$0F
    stz im_x16_sid_regs+$10
    lda IM_FRAME
    lsr a
    lsr a
    lsr a
    lsr a
    sta im_x16_sid_regs+$11
    stz im_x16_sid_regs+$13
    lda #$C0
    sta im_x16_sid_regs+$14
    lda #$41                ; Pulse gate on
    sta im_x16_sid_regs+$12
    bra @push
@check_foot:
    lda IM_FOOTSTEP_SFX
    beq @v3_off
    lda IM_ELEV_DIR
    bmi @foot_left
    lda #$F3
    sta im_x16_sid_regs+$0E
    lda #$C8
    sta im_x16_sid_regs+$0F
    bra @foot_go
@foot_left:
    lda #$1E
    sta im_x16_sid_regs+$0E
    lda #$86
    sta im_x16_sid_regs+$0F
@foot_go:
    lda #$05
    sta im_x16_sid_regs+$13
    lda #$39
    sta im_x16_sid_regs+$14
    lda #$81                ; Noise gate on
    sta im_x16_sid_regs+$12
    bra @push
@v3_off:
    stz im_x16_sid_regs+$12

@push:
    jmp c64_sid_x16_update
