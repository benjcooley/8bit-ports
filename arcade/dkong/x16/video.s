; Native 224x256 display. video.py supplies the tile and sprite patterns,
; fixed tile-map colors and four palettes in VRAM $00000..$05fff.
.setcpu "65C02"
.include "layout.inc"
.import dk_tiles, dk_sprites
.export dk_video_init, dk_video_present

addr_l = $9f20
addr_m = $9f21
addr_h = $9f22
data0  = $9f23
data1  = $9f24
ctrl   = $9f25

source   = $22                 ; two-byte address in the game's display RAM
slots    = $24                 ; remaining arcade sprite records
sprite   = $25                 ; one eight-byte VERA attribute record
last_bank = $2d                ; persists across frames

.segment "CODE"

.proc dk_video_init
    stz ctrl
    lda #1
    sta $9f29                  ; hide layers and sprites during setup
    lda #2                     ; DCSEL=1
    sta ctrl
    lda #29                    ; x=116..519
    sta $9f29
    lda #130
    sta $9f2a
    lda #4                     ; y=8..469
    sta $9f2b
    lda #235
    sta $9f2c
    stz ctrl
    lda #71                    ; uniform 128/71 scale, 404x462 output
    sta $9f2a
    sta $9f2b
    stz $9f2c                  ; black border
    lda #1                     ; 32x32 layer 0, 2 bits per pixel
    sta $9f2d
    lda #$28                   ; map at $05000
    sta $9f2e
    stz $9f2f                  ; 8x8 tile patterns at zero
    stz $9f30
    stz $9f31
    stz $9f32
    stz $9f33
    lda #$ff
    sta last_bank
    jsr dk_video_present
    lda #$51                   ; sprites over layer 0, VGA output
    sta $9f29
    rts
.endproc

; Port 1 reads the selected palette from $05800 + bank*512. Port 0
; writes it to the live VERA palette. Both addresses use increment 1.
.proc set_palette
    sta last_bank
    asl
    ora #$58
    ldx #1
    stx ctrl
    stz addr_l
    sta addr_m
    lda #$10
    sta addr_h
    stz ctrl
    stz addr_l
    lda #$fa
    sta addr_m
    lda #$11
    sta addr_h
    ldx #0
copy:
    lda data1
    sta data0
    lda data1
    sta data0
    dex
    bne copy
    rts
.endproc

; The original display RAM is rotated. Its 28 visible strips each hold
; 32 successive tile rows. VERA's 64-byte stride steps down a column,
; leaving the adjacent PROM-derived attribute byte intact.
.proc present_map
    lda #<(dk_tiles + 64)
    sta source
    lda #>(dk_tiles + 64)
    sta source+1
    lda #$70                   ; increment 64 in the lower VRAM bank
    sta addr_h
    ldx #54                    ; rightmost visible column, 27 * 2
column:
    stx addr_l
    lda #$50
    sta addr_m
    ldy #0
row:
    lda (source),y
    sta data0
    iny
    cpy #32
    bne row
    clc
    lda source
    adc #32
    sta source
    bcc next
    inc source+1
next:
    dex
    dex
    bpl column
    rts
.endproc

; X counts VERA slots. The highest-numbered visible arcade sprite
; wins a pixel, so it must occupy the lowest-numbered VERA slot.
.proc emit_sprite
    .repeat 8, i
        lda sprite+i
        sta data0
    .endrepeat
    inx
    rts
.endproc

.proc draw_sprite
    ; A holds the arcade X anchor. Crop 16 pixels and convert the
    ; horizontal anchor to the left edge, preserving negative X.
    sec
    sbc #23
    sta sprite+2
    lda #0
    sbc #0
    and #3
    sta sprite+3
    ldy #3
    lda (source),y
    sec
    sbc #8
    sta sprite+4
    stz sprite+5

    dey
    lda (source),y             ; color bit 7 reverses the rows
    and #15
    ora #$50                   ; 16x16, palette offset in the low nibble
    sta sprite+7
    lda (source),y
    asl
    lda #3                     ; depth 3, followed by vertical flip
    rol
    sta sprite+6
    dey
    lda (source),y             ; image bit 7 reverses the columns
    asl
    rol sprite+6
    stz sprite+1
    asl                        ; address in units of 32 bytes:
    rol sprite+1               ; ($1000 + 128 * image) / 32
    clc
    adc #$80
    sta sprite
    bcc ready
    inc sprite+1
ready:
    jsr emit_sprite
    lda sprite+4
    cmp #241                   ; preserve 8-bit vertical wrap
    bcc done
    cpx #128
    bcs done
    lda #3
    sta sprite+5               ; second copy at y - 256
    jmp emit_sprite
done:
    rts
.endproc

.proc present_sprites
    stz addr_l
    lda #$fc
    sta addr_m
    lda #$11
    sta addr_h
    lda #<(dk_sprites + 95 * 4)
    sta source
    lda #>(dk_sprites + 95 * 4)
    sta source+1
    lda #96
    sta slots
    ldx #0
scan:
    lda (source)
    cmp #8
    bcc next
    cmp #247
    bcs next
    jsr draw_sprite
    cpx #128
    bcs done
next:
    sec
    lda source
    sbc #4
    sta source
    bcs advance
    dec source+1
advance:
    dec slots
    bne scan

    ; Disable unused hardware slots by clearing just their depth.
    lda addr_l
    ora #6
    sta addr_l
    lda #$41                   ; increment 8, upper VRAM bank
    sta addr_h
hide:
    stz data0
    inx
    bpl hide
done:
    rts
.endproc

.proc dk_video_present
    stz ctrl
    lda DK_PALETTE
    and #3
    cmp last_bank
    beq ready
    jsr set_palette
ready:
    jsr present_sprites
    jmp present_map
.endproc
