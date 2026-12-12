; Native Commander X16 shell. Game code and all rules come from cc8b C.
; Bank1 holds ordinary C state/constants. Bank2 holds PCM amplitude tables.
; ZP $22..$27 and work RAM $0700..$077F belong to this shell.
.setcpu "65C02"
X16_EXPORT_LAYOUT = 1
.include "x16_layout.inc"
.import arcade_boot, arcade_frame, arcade_frame__arg0, arcade_frame__arg1
.import x16_video_init, x16_video_present
.import x16_audio_init, x16_audio_stage, x16_audio_irq
.import __BSS_RUN__, __BSS_SIZE__, __RODATA_RUN__
.export x16_entry, x16_loop, x16_irq, x16_input, x16_irq_install
.export x16_preloaded_entry
.export x16_status, x16_frame_count, x16_pending_ticks, x16_min_sp

ram_bank = $00
rom_bank = $01
ptr = $22
load_mode = $24
load_address = $25
joy = $27

x16_status = $0700                 ; 1 loading, 2 booting, 3 running, $80+load error
x16_frame_count = $0701            ; little-endian 32-bit completed game frames
x16_pending_ticks = $0705
tick_phase = $0706
old_irq = $0707
coin_pulse = $0709
start_pulse = $070A
start_mask = $070B
direction_latch = $070C
x16_min_sp = $070D
exit_hold = $070E                  ; consecutive pad frames, $80 until release

.segment "LOADADDR"
    .word $0801
.segment "BASIC"
    .word basic_end, 2026
    .byte $9E,"2061",0             ; SYS2061: startup immediately after BASIC stub
basic_end: .word 0
.segment "STARTUP"
x16_entry:
    sei
    cld
    ldx #$FF
    txs                             ; standalone application, never returns to BASIC
    lda #0
initialize_shell:
    pha                             ; one-file loader enters with A=1
    stz rom_bank
    ldx #$7F
clear_shell:
    stz $0700,x
    dex
    bpl clear_shell
    lda #$FF
    sta direction_latch
    sta x16_min_sp
    lda #1
    sta ram_bank
    sta x16_status
    pla
    beq :+
    jmp assets_ready
:
    ; KERNAL input remains active while HostFS/SD loads the separate sections.
    cli

.macro load_asset name, length, bank, mode, address
    lda #bank
    sta ram_bank
    lda #mode
    sta load_mode
    lda #<address
    sta load_address
    lda #>address
    sta load_address+1
    lda #length
    ldx #<name
    ldy #>name
    jsr load_file
.endmacro
    load_asset core_name, 11, 1, 0, __RODATA_RUN__
    load_asset wave_name, 11, 2, 0, $A000
    load_asset tiles_name, 12, 1, 2, $0000
    load_asset sprites_name, 10, 1, 2, $8000
    load_asset palette_name, 10, 1, 3, $FA00
assets_ready:
    sei
    lda #1
    sta ram_bank
    ; Zero only the linked BSS, preserving freshly loaded constants.
    lda #<__BSS_RUN__
    sta ptr
    lda #>__BSS_RUN__
    sta ptr+1
    ldy #0
    ldx #>__BSS_SIZE__
    lda #0
    cpx #0
    beq clear_bss_remainder
clear_bss_page:
    sta (ptr),y
    iny
    bne clear_bss_page
    inc ptr+1
    dex
    bne clear_bss_page
clear_bss_remainder:
    ldy #<__BSS_SIZE__
    beq bss_done
clear_bss_tail:
    dey
    sta (ptr),y
    bne clear_bss_tail
bss_done:
    lda #2
    sta x16_status
    jsr arcade_boot
    jsr x16_video_init
    jsr x16_video_present
    jsr x16_irq_install
    lda #3
    sta x16_status
    cli
x16_loop:
    lda x16_pending_ticks
    beq x16_loop
    sei
    dec x16_pending_ticks
    cli
    jsr x16_input
    jsr arcade_frame
    jsr x16_audio_stage
    jsr x16_video_present
    inc x16_frame_count
    bne x16_loop
    inc x16_frame_count+1
    bne x16_loop
    inc x16_frame_count+2
    bne x16_loop
    inc x16_frame_count+3
    bra x16_loop

; Caller has initialized video/core and loaded wave bank2; returns with I set.
x16_irq_install:
    sei
    ; Keep the KERNAL keyboard/mouse clock handler, with VERA state protected.
    lda $0314
    sta old_irq
    lda $0315
    sta old_irq+1
    lda #<x16_irq
    sta $0314
    lda #>x16_irq
    sta $0315
    jsr x16_audio_init
    jsr x16_audio_stage
    ; VIA1 T1 free-runs at 44,000 clocks; three ticks = original 16.5ms.
    ; Timer output is disconnected from PB7; joystick/I2C port bits stay intact.
    lda $9F0B
    and #$3F
    ora #$40
    sta $9F0B
    lda #<43998
    sta $9F04
    lda #>43998
    sta $9F05
    lda #$C0
    sta $9F0E
    rts

; SETNAM(A=len,X/Y=name); explicit load address skips every two-byte file header.
load_file:
    jsr $FFBD
    lda #1
    ldx #8
    ldy #0
    jsr $FFBA
    lda load_mode
    ldx load_address
    ldy load_address+1
    jsr $FFD5
    bcs load_error
    rts
load_error:
    ora #$80
    sta x16_status
    lda #<error_text
    ldy #>error_text
    sta ptr
    sty ptr+1
    ldy #0
print_error:
    lda (ptr),y
    beq load_failed
    phy
    jsr $FFD2
    ply
    iny
    bra print_error
load_failed:
    bra load_failed

; The one-file unpacker has already populated RAM banks 1/2 and VERA.
; Reuse ordinary shell/state initialization and skip external asset loading.
x16_preloaded_entry:
    sei
    cld
    ldx #$FF
    txs
    lda #1
    jmp initialize_shell

core_name: .byte "X16CORE.BIN"
wave_name: .byte "X16WAVE.BIN"
tiles_name: .byte "X16TILES.BIN"
sprites_name: .byte "X16SPR.BIN"
palette_name: .byte "X16PAL.BIN"
error_text: .byte 13,"PACMAN ASSET LOAD FAILED",13,0

; Both loaders replace BASIC's stack, workspace and display. Quiesce the
; game IRQ sources and let the KERNAL reset vector rebuild a clean prompt.
exit_game:
    sei
    cld
    lda #$40
    sta $9F0E                    ; disable VIA1 timer 1 IRQ
    bit $9F04                    ; acknowledge timer 1
    trb $9F0B                    ; stop free-running timer 1
    stz $9F26                    ; no VERA IRQ during teardown
    stz $9F3C                    ; stop PCM playback
    lda #$80
    sta $9F3B                    ; clear FIFO and mute
    sta $9F25                    ; reset VERA, including the game display window
    lda old_irq
    sta $0314
    lda old_irq+1
    sta $0315
    stz ram_bank
    stz rom_bank
    jmp ($FFFC)

; Arrows/SNES pad are held inputs. WASD text queues a direction until changed.
; Coin and start keys generate four game-frame pulses, satisfying arcade debounce.
x16_input:
    lda #0
    jsr $FF56
    sta joy
    lda #1
    jsr $FF56
    ; Test physical port 1 before merging the keyboard joystick. Holding
    ; START+SELECT for 60 game frames exits even during an intermission.
    ; Swallow both buttons through release so they cannot buy/start a game.
    tay
    and #$30
    beq exit_chord
    cmp #$30
    beq buttons_up
    ldx exit_hold
    beq merge_pad
    lda #$80
    sta exit_hold
    bra mask_buttons
exit_chord:
    lda exit_hold
    bmi mask_buttons
    inc exit_hold
    lda exit_hold
    cmp #60
    bcs exit_game
mask_buttons:
    tya
    ora #$30
    bra merge_keyboard
buttons_up:
    stz exit_hold
merge_pad:
    tya
merge_keyboard:
    and joy
    sta joy
    lda #1
    sta ram_bank
    lda #$FF
    sta arcade_frame__arg0
    sta arcade_frame__arg1
read_key:
    jsr $FFE4
    cmp #$1B                     ; ESC from the KERNAL keyboard buffer
    beq exit_game
    cmp #'5'
    bne :+
    lda coin_pulse
    bne apply_input
    lda #4
    sta coin_pulse
    bra apply_input
:   cmp #'1'
    bne :+
    lda #$DF
    bra start_key
:   cmp #'2'
    bne :+
    lda #$BF
start_key:
    sta start_mask
    lda #4
    sta start_pulse
    bra apply_input
:   and #$DF                      ; PETSCII/ASCII lower case to upper case
    ldx #3
find_direction:
    cmp wasd,x
    beq direction_key
    dex
    bpl find_direction
    bra apply_input
direction_key:
    lda key_masks,x
    sta direction_latch
apply_input:
    ; Held arrows/pad override and cancel a queued WASD direction. Releasing
    ; them gives neutral input, letting the game's own movement state continue.
    lda joy
    and #$0F
    tax
    cpx #$0F
    beq queued_direction
    lda #$FF
    sta direction_latch
    ; Original input order U,L,R,D differs from SNES U,D,L,R.
    lda directions,x
    bra save_direction
queued_direction:
    lda direction_latch
save_direction:
    sta arcade_frame__arg0
    sta arcade_frame__arg1
    lda joy
    and #$20                      ; SELECT is coin
    beq coin_active
    lda coin_pulse
    beq no_coin
    dec coin_pulse
coin_active:
    lda arcade_frame__arg0
    and #$DF
    sta arcade_frame__arg0
no_coin:
    lda joy
    and #$10                      ; START is one player
    bne :+
    lda arcade_frame__arg1
    and #$DF
    sta arcade_frame__arg1
:   lda start_pulse
    beq input_done
    dec start_pulse
    lda arcade_frame__arg1
    and start_mask
    sta arcade_frame__arg1
input_done:
    lda #1
    sta ram_bank
    rts

directions: .byte $F0,$F4,$F2,$F6,$F8,$FC,$FA,$FE,$F1,$F5,$F3,$F7,$F9,$FD,$FB,$FF
wasd: .byte "WADS"
key_masks: .byte $FE,$FD,$FB,$F7

; CINV enters with A/X/Y already stacked by ROM. IRQ code never calls C.
; RTI restores the interrupted P, including decimal state of a BCD intrinsic.
x16_irq:
    cld
    tsx
    cpx x16_min_sp
    bcs :+
    stx x16_min_sp
:   lda $9F0D
    and #$40
    beq check_audio
    bit $9F04                     ; reading T1 low acknowledges its IRQ
    inc tick_phase
    lda tick_phase
    cmp #3
    bne check_audio
    stz tick_phase
    lda x16_pending_ticks
    cmp #$FF
    beq check_audio
    inc x16_pending_ticks
check_audio:
    lda $9F27
    and #8
    beq check_vblank
    jsr x16_audio_irq
check_vblank:
    lda $9F27
    and #1
    bne kernal_irq
irq_done:
    ply
    plx
    pla
    rti
kernal_irq:
    ; The ROM cursor/mouse routines may touch VERA. Protect both address ports
    ; even if VBlank interrupted a partially written tile or sprite attribute.
    lda ram_bank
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
    ; Synthetic IRQ frame lets the original RTI return here, then we restore
    ; hardware state and return through the ROM's original interrupt frame.
    lda #>after_kernal_irq
    pha
    lda #<after_kernal_irq
    pha
    php
    pha
    phx
    phy
    jmp (old_irq)
after_kernal_irq:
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
    sta ram_bank
    bra irq_done
