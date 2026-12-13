; Native Commodore 64 rebuild adapter for Impossible Mission (pure NMOS 6502).
; Links directly with cc8b-compiled impossible_mission_c64.c (im_boot / im_frame).
;
; Memory map of single self-contained IMPOSSIB_C64.PRG:
;   $0040..$0054 : cc8b zero page (adapter uses $22..$33)
;   $0801..$080C : BASIC stub (SYS 2061)
;   $080D..~$82FF: C64 shell + cc8b CODE + RODATA + DATA
;   $8300..$BEFF : At load time: 15,360 B VIC Bank 3 assets ($4400..$7FFF -> $C400..$FFFF)
;                  Copied to $C400..$FFFF under $01=$34 at boot, then zeroed as BSS!
;   $C000..$FFFF : VIC-II Bank 3 ($DD00 & 3 == 0):
;                    $C000..$C3E7 Screen RAM (40x25)
;                    $C3F8..$C3FF Sprite Pointers (0..7)
;                    $C800..$CFFF Elevator charset ($D018 = $02)
;                    $D000..$D7FF Room charset ($D018 = $04) — under I/O for CPU, RAM for VIC!
;                    $D800..$DFFF Pocket charset ($D018 = $06) — under I/O for CPU, RAM for VIC!
;                    $E000..$FFFF Agent & robot sprites ($80..$FF)

.setcpu "6502"
.include "c64_layout.inc"

.import im_boot, im_frame
.import im_screen, im_color, im_map, im_piece_work, im_bitrev
.import __BSS_RUN__, __BSS_SIZE__
.export c64_entry, c64_loop, c64_step_once, c64_present, c64_pending_ticks
; Let the native test use the same packed offsets as the shell.
.export IM_IN_ROOM, IM_CHARSET_SEL, IM_BG_COLOR, IM_BG1_COLOR, IM_BG2_COLOR

; Adapter zero page ($22..$33)
c_src       = $22   ; 2B
c_dst       = $24   ; 2B
c_cnt       = $26
c_tmp       = $27
c_irq_line  = $28   ; Scheduled compare line, independent of IRQ service latency
c64_pending_ticks = $2A
c_last_pkt  = $2B

; VIC-II, SID, CIA registers
CPU_PORT    = $01
VIC_BASE    = $D000
VIC_X_MSB   = $D010
VIC_CTRL1   = $D011
VIC_RASTER  = $D012
VIC_SPR_EN  = $D015
VIC_CTRL2   = $D016
VIC_EXP_Y   = $D017
VIC_MEMPTR  = $D018
VIC_IRR     = $D019
VIC_IMR     = $D01A
VIC_SPR_MC  = $D01C
VIC_EXP_X   = $D01D
VIC_SPR_COL = $D01E
VIC_BORDER  = $D020
VIC_BG0     = $D021
VIC_BG1     = $D022
VIC_BG2     = $D023
VIC_SMC1    = $D025
VIC_SMC2    = $D026
VIC_SCOL0   = $D027

SID_BASE    = $D400
COLOR_RAM   = $D800
CIA1_JOY2   = $DC00
CIA1_ICR    = $DC0D
CIA2_PRA    = $DD00
CIA2_ICR    = $DD0D

C64_SCREEN  = $C000
C64_SPRPTR  = $C3F8

.segment "LOADADDR"
    .word $0801

.segment "BASIC"
    .word basic_end, 2026
    .byte $9E, "2061", 0    ; SYS 2061 ($080D)
basic_end:
    .word 0

.segment "STARTUP"
c64_entry:
    sei
    cld
    ldx #$FF
    txs

    ; Disable CIA1/CIA2 timer IRQs
    lda #$7F
    sta CIA1_ICR
    sta CIA2_ICR
    lda CIA1_ICR
    lda CIA2_ICR

    ; Bank out BASIC, KERNAL, and I/O ($01 = $34) to copy 15,360 B ($3C pages)
    ; of VIC Bank 3 assets top-down from $9600..$D1FF -> $C400..$FFFF.
    lda #$34
    sta CPU_PORT

    lda #$00
    sta c_src
    lda #$D1
    sta c_src+1
    lda #$00
    sta c_dst
    lda #$FF
    sta c_dst+1
    ldx #$3C                ; 60 pages = 15,360 bytes
    ldy #$00
@cp_vic:
    lda (c_src),y
    sta (c_dst),y
    iny
    bne @cp_vic
    dec c_src+1
    dec c_dst+1
    dex
    bne @cp_vic

    ; Restore I/O ($D000..$DFFF) while keeping RAM under BASIC & KERNAL ($01 = $35)
    lda #$35
    sta CPU_PORT

    ; Zero BSS segment (__BSS_RUN__..__BSS_RUN__+__BSS_SIZE__)
    lda #<__BSS_RUN__
    sta c_dst
    lda #>__BSS_RUN__
    sta c_dst+1
    ldy #$00
    ldx #>__BSS_SIZE__
    lda #$00
    cpx #$00
    beq @bss_rem
@bss_page:
    sta (c_dst),y
    iny
    bne @bss_page
    inc c_dst+1
    dex
    bne @bss_page
@bss_rem:
    ldy #<__BSS_SIZE__
    beq @bss_done
@bss_tail:
    dey
    sta (c_dst),y
    bne @bss_tail
@bss_done:

    ; Select VIC Bank 3 ($C000..$FFFF): CIA2_PRA bits 1..0 = 00
    lda CIA2_PRA
    and #$FC
    sta CIA2_PRA

    ; Configure 40-column multicolor text mode, black border
    lda #$1B
    sta VIC_CTRL1
    lda #$18
    sta VIC_CTRL2
    lda #$02                ; Screen $C000, Charset $C800
    sta VIC_MEMPTR
    lda #$00
    sta VIC_BORDER
    sta c64_pending_ticks
    lda #$FF
    sta c_last_pkt

    ; Silence SID and set master volume 15
    ldx #24
    lda #$00
@clr_sid:
    sta SID_BASE,x
    dex
    bpl @clr_sid
    lda #$0F
    sta SID_BASE+$18

    ; Boot core C99 game engine
    lda VIC_RASTER
    bne :+
    lda #$37
:   sta IM_INPUT_RASTER
    lda #$00
    sta IM_INPUT_JOY
    sta IM_INPUT_OVERLAP
    lda #$FF
    sta IM_INPUT_TERM
    jsr im_boot
    jsr c64_present
    jsr c64_playfield

    ; Install native 6502 raster IRQ at $FFFE/$FFFF (RAM vector under $01=$35)
    lda #<c64_irq
    sta $FFFE
    lda #>c64_irq
    sta $FFFF
    lda #$F8
    sta c_irq_line
    sta VIC_RASTER
    lda #$01
    sta VIC_IMR
    sta VIC_IRR
    cli

c64_loop:
    lda c64_pending_ticks
    beq c64_loop
    ; Only the main loop consumes ticks. DEC also keeps an IRQ that
    ; arrived after the nonzero check queued for the next iteration.
    dec c64_pending_ticks
    jsr c64_step_once
    jmp c64_loop

; =========================================================================
; c64_step_once: sample CIA1 Joy 2 + VIC $D01E, run im_frame, present VIC/SID
; Exported so automated 6502 harnesses can drive exact frames deterministically.
; =========================================================================
c64_step_once:
    lda CIA1_JOY2           ; Active-LOW bits 0..4 match IM_JOY_UP/DN/LT/RT/FIRE!
    eor #$FF
    and #$1F
    sta IM_INPUT_JOY

    lda VIC_SPR_COL         ; Latch hardware sprite-sprite overlap ($D01E)
    sta IM_INPUT_OVERLAP

    lda VIC_RASTER
    eor #$37
    sta IM_INPUT_RASTER

    jsr im_frame
    jsr c64_present
    jsr c64_update_sid
    rts

; =========================================================================
; c64_irq: Native VIC-II raster split for row 15 pocket computer ($AA / $F8)
; =========================================================================
c64_irq:
    pha
    lda #$01
    sta VIC_IRR             ; Ack raster IRQ
    ; Reading $D012 returns the current raster, which may have advanced
    ; during a banked copy. Dispatch the compare we actually armed.
    lda c_irq_line
    cmp #$F8
    beq @vblank_irq

    ; Row 15 split ($AA): pocket computer charset ($D800) & colors
    lda #$06                ; Screen $C000, Pocket charset $D800
    sta VIC_MEMPTR
    lda #$00
    sta VIC_BG0
    lda #$0E
    sta VIC_BG1
    lda #$06
    sta VIC_BG2
@arm_vblank:
    lda #$F8
    bne @arm

@vblank_irq:
    jsr c64_playfield
    ; Only this edge queues a game frame. Saturate a full queue.
    inc c64_pending_ticks
    bne :+
    dec c64_pending_ticks
:   lda IM_IN_ROOM
    bne @arm_vblank
    lda #$AA                ; Row 15 pocket split outside rooms
@arm:
    sta c_irq_line
    sta VIC_RASTER
    pla
    rti

; Select the playfield at boot and at the frame boundary. A screen copy
; can span the row 15 interrupt, so c64_present must leave the split alone.
c64_playfield:
    lda IM_CHARSET_SEL
    bne @room_cs
    lda #$02                ; Elevator charset ($C800)
    bne @set_cs
@room_cs:
    lda #$04                ; Room charset ($D000)
@set_cs:
    sta VIC_MEMPTR
    lda IM_BG_COLOR
    sta VIC_BG0
    lda IM_BG1_COLOR
    sta VIC_BG1
    lda IM_BG2_COLOR
    sta VIC_BG2
    rts

; =========================================================================
; c64_present: flush im_screen -> $C000, im_color -> $D800, sprites -> VIC-II
; =========================================================================
c64_present:
    ; Copy 1000 bytes (4 x 250) of im_screen -> $C000 and im_color -> $D800
    ldx #250
@cp1:
    dex
    lda im_screen,x
    sta C64_SCREEN,x
    lda im_color,x
    sta COLOR_RAM,x
    lda im_screen+250,x
    sta C64_SCREEN+250,x
    lda im_color+250,x
    sta COLOR_RAM+250,x
    lda im_screen+500,x
    sta C64_SCREEN+500,x
    lda im_color+500,x
    sta COLOR_RAM+500,x
    lda im_screen+750,x
    sta C64_SCREEN+750,x
    lda im_color+750,x
    sta COLOR_RAM+750,x
    cpx #$00
    bne @cp1

    ; The sprite colors apply to both regions.
    lda IM_SPR_SHARED_COL
    sta VIC_SMC1
    lda IM_SPR_MC2_COLOR
    sta VIC_SMC2

    ; Sync live minimap (im_map -> $DC50 under I/O) once on mode change
    lda IM_IN_ROOM
    bne @skip_map
    lda IM_POCKET_MODE
    cmp c_last_pkt
    beq @skip_map
    sta c_last_pkt
    php
    sei
    lda #$34                ; RAM under I/O visible ($DC50 = pocket tiles $8A..$EF)
    sta CPU_PORT
    lda #<im_map
    sta c_src
    lda #>im_map
    sta c_src+1
    lda #$50
    sta c_dst
    lda #$DC
    sta c_dst+1
    ldx #$03                ; 3 pages + 48B = 816 bytes
    ldy #$00
@mp_pg:
    lda (c_src),y
    sta (c_dst),y
    iny
    bne @mp_pg
    inc c_src+1
    inc c_dst+1
    dex
    bne @mp_pg
    ldy #47
@mp_tl:
    lda (c_src),y
    sta (c_dst),y
    dey
    bpl @mp_tl
    lda #$35
    sta CPU_PORT
    plp
@skip_map:

    ; Sync all 8 VIC-II hardware sprites
    lda IM_SPR_X_MSB
    sta VIC_X_MSB
    lda IM_SPR_MC
    sta VIC_SPR_MC
    lda IM_SPR_EXPX
    sta VIC_EXP_X
    lda IM_SPR_EXPY
    sta VIC_EXP_Y
    lda IM_SPR_ENABLED
    sta VIC_SPR_EN

    ldx #$00
@spr_loop:
    txa
    asl a
    tay
    lda IM_SPR_X_LO,x
    sta VIC_BASE,y
    lda IM_SPR_Y,x
    sta VIC_BASE+1,y
    lda IM_SPR_COLOR,x
    sta VIC_SCOL0,x
    lda IM_SPR_IMAGE,x
    sta C64_SPRPTR,x
    inx
    cpx #$08
    bcc @spr_loop
    rts

; =========================================================================
; c64_update_sid: drive native C64 SID ($D400) from logical audio flags
; =========================================================================
c64_update_sid:
    lda IM_DEATH_TIMER
    beq @alive
    lda #$00
    sta SID_BASE+$04
    lda IM_TIMEOUT
    cmp #$02
    beq @death_off
    lda IM_DEATH_TIMER
    cmp #$07
    bcc @death_off
    lda #$00
    sta SID_BASE+$07
    sta SID_BASE+$09
    sta SID_BASE+$0C
    sta SID_BASE+$0E
    sta SID_BASE+$13
    lda #$04
    sta SID_BASE+$08
    lda #$0F
    sta SID_BASE+$0A
    lda #$F0
    sta SID_BASE+$0D
    lda #$E0
    sta SID_BASE+$0F
    lda #$70
    sta SID_BASE+$14
    lda IM_DEATH_VOL
    sta SID_BASE+$18
    lda #$41
    sta SID_BASE+$0B
    lda #$81
    sta SID_BASE+$12
    rts
@death_off:
    lda #$00
    sta SID_BASE+$0B
    sta SID_BASE+$12
    rts
@alive:
    lda #$05
    sta SID_BASE+$18
    lda IM_ELEV_MOTOR_ON
    beq @m_off
    lda IM_LFSR_A
    lsr a
    lsr a
    sta c_tmp
    lda IM_LFSR_A
    and #$01
    beq :+
    lda #$80
:   sta SID_BASE+$00
    sta SID_BASE+$07
    lda IM_ELEV_PITCH_A
    eor c_tmp
    sta SID_BASE+$01
    lda #$21
    sta SID_BASE+$04
    lda #$8F
    sta SID_BASE+$06
    lda IM_ELEV_PITCH_B
    eor c_tmp
    sta SID_BASE+$08
    lda #$81
    sta SID_BASE+$0B
    lda #$8F
    sta SID_BASE+$0D
    jmp @v3_check
@m_off:
    lda IM_IN_ROOM
    beq @v1_off
    lda IM_TERMINAL_REQ
    bne @v1_off
    lda IM_JUMP_STATE
    cmp #$FF
    bne @v1_off
    lda IM_ROBOT_LIST_END
    bmi @v1_off
    lda #$00
    sta SID_BASE+$00
    sta SID_BASE+$02
    sta SID_BASE+$05
    lda IM_LFSR_B
    lsr a
    sta SID_BASE+$01
    lda #$08
    sta SID_BASE+$03
    lda #$40
    sta SID_BASE+$06
    lda #$41
    sta SID_BASE+$04
    jmp @v2_check
@v1_off:
    lda #$00
    sta SID_BASE+$04
@v2_check:
    lda IM_ROBOT_TURN_SFX
    beq @v2_off
    lda #$00
    sta SID_BASE+$07
    sta SID_BASE+$0C
    lda IM_LFSR_A
    asl a
    eor #$20
    sta SID_BASE+$08
    lda #$40
    sta SID_BASE+$0D
    lda #$11
    sta SID_BASE+$0B
    jmp @v3_check
@v2_off:
    lda #$00
    sta SID_BASE+$0B
@v3_check:
    lda IM_ROBOT_PLASMA
    beq @foot_check
    lda #$04
    sta SID_BASE+$0E
    sta SID_BASE+$0F
    lda #$00
    sta SID_BASE+$10
    sta SID_BASE+$13
    lda IM_FRAME
    lsr a
    lsr a
    lsr a
    lsr a
    sta SID_BASE+$11
    lda #$C0
    sta SID_BASE+$14
    lda #$41
    sta SID_BASE+$12
    rts
@foot_check:
    lda IM_FOOTSTEP_SFX
    beq @v3_off
    lda IM_ELEV_DIR
    bmi @foot_l
    lda #$F3
    sta SID_BASE+$0E
    lda #$C8
    sta SID_BASE+$0F
    jmp @foot_on
@foot_l:
    lda #$1E
    sta SID_BASE+$0E
    lda #$86
    sta SID_BASE+$0F
@foot_on:
    lda #$05
    sta SID_BASE+$13
    lda #$39
    sta SID_BASE+$14
    lda #$81
    sta SID_BASE+$12
    rts
@v3_off:
    lda #$00
    sta SID_BASE+$12
    rts
