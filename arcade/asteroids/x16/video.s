; VERA draws native 640x480 sprites. Build patterns once on startup
; from hardware lines or shaded art. Both use the same game loop.
.setcpu "65C02"
.include "layout.inc"
.import position_x, position_y, kind
.export video_init, prepare_sprites, publish_sprites, sprite_list
addr_l = $9f20
addr_m = $9f21
addr_h = $9f22
data0  = $9f23
data1  = $9f24
ctrl   = $9f25
src    = $22
dest   = $24
slot   = $26
pos_x  = $27
pos_y  = $29
temp   = $2b
; During upload the sprite destination pointer is available as scratch.
pass   = dest
ink    = dest+1

.segment "RODATA"
.include "sprites.inc"
art:     .incbin "sprites.bin"
.ifdef USE_FX
; Glow surrounds a one-pixel core. Each row holds pairs of even/odd
; starting columns for byte pitches 4, 8, 16 and 32 respectively.
glow_offset:
    .byte 0,0, 0,0, 0,0, 0,0            ; center
    .byte 4,4, 8,8, 16,16, 32,32        ; down
    .byte <-4,<-4, <-8,<-8, <-16,<-16, <-32,<-32
    .byte 0,1, 0,1, 0,1, 0,1            ; right
    .byte $ff,0, $ff,0, $ff,0, $ff,0    ; left
.endif
.segment "BSS"
sprite_list: .res 48 * 8

.segment "CODE"
.proc video_init
    lda #2
    sta ctrl
    stz $9f29
    lda #160
    sta $9f2a
    stz $9f2b
    lda #240
    sta $9f2c
    stz ctrl
    lda #128
    sta $9f2a
    sta $9f2b
    stz $9f2c
    stz addr_l
    lda #$fa
    sta addr_m
    lda #$11
    sta addr_h
    ldx #0
:   txa
    asl
    asl
    asl
    asl
    sta temp
    txa
    ora temp
    sta data0
    stx data0
    inx
    cpx #16
    bne :-

    ; Disable all 128 hardware slots, including those owned by BASIC.
    stz addr_l
    lda #$fc
    sta addr_m
    lda #$11
    sta addr_h
    ldx #0
:   .repeat 4
        stz data0
    .endrepeat
    inx
    bne :-

    stz addr_l
    stz addr_m
    lda #$10
    sta addr_h
    ldy #0
.ifdef USE_FX
    ; Clear only the region used by the patterns. IRQs stay masked and
    ; video output stays blank until the final stroke has been drawn.
    ldx #>pattern_bytes
:   stz data0
    iny
    bne :-
    dex
    bne :-
    ldx #<pattern_bytes
    beq :++
:   stz data0
    dex
    bne :-
:
    lda #4
    sta ctrl                    ; DCSEL 2
    lda #5
    sta $9f29                   ; FX line mode, 4-bit pixels
    ; Four dim offsets, then the bright center. Drawing all centers
    ; last keeps the halo from overwriting another stroke at a join.
    lda #32
    sta pass
next_pass:
    lda #<art
    sta src
    lda #>art
    sta src+1
    ldy #0
stroke:
    lda #6
    sta ctrl                    ; DCSEL 3, ADDR0
    lda (src),y
    beq finished
    sta addr_h                  ; minor-axis step
    iny
    lda #7
    sta ctrl                    ; DCSEL 3, ADDR1
    lda #$44
    ldx pass
    bne dim
    lda (src),y
    and #$f0
    sta ink
    lsr
    lsr
    lsr
    lsr
    ora ink
dim:
    sta ink
    lda (src),y
    and #7
    ora pass
    tax
    iny
    lda #0
    bit glow_offset,x
    bpl :+
    dec a                       ; sign-extend the signed byte offset
:
    sta temp
    clc
    lda (src),y
    adc glow_offset,x
    sta addr_l
    iny
    lda (src),y
    adc temp
    sta addr_m
    iny
    lda (src),y
    cpx #24
    bcc :+
    eor #2                      ; left and right toggle the nibble
:   sta addr_h
    iny
    lda (src),y
    sta $9f29                   ; slope low
    iny
    lda (src),y
    sta $9f2a                   ; slope high resets phase to 0.5
    iny
    lda (src),y
    tax
    lda ink
:   sta data1                   ; FX chooses the destination nibble
    dex
    bne :-
    iny                         ; eight bytes per record
    bne stroke
    inc src+1
    bra stroke
finished:
    sec
    lda pass
    sbc #8
    sta pass
    bcc :+
    jmp next_pass
:
    lda #4
    sta ctrl
    stz $9f29                   ; restore normal VRAM and PSG writes
    stz ctrl
.else
    ; High-bit runs are transparent pixels. Stream directly into VRAM.
    lda #<art
    sta src
    lda #>art
    sta src+1
token:
    lda (src),y
    beq ready
    tax
    iny
    bne :+
    inc src+1
:   txa
    bmi transparent
:   lda (src),y
    sta data0
    iny
    bne skip
    inc src+1
skip:
    dex
    bne :-
    bra token
transparent:
    and #$7f
    tax
:   stz data0
    dex
    bne :-
    bra token
.endif
ready:
    lda #$41              ; VGA, sprites only, palette zero as backdrop
    sta $9f29
    rts
.endproc

; Input positions are in eighths of a 1024x768 field. Multiplying
; by 5/64 maps the entire span to 640x480, retaining subpixel motion.
.macro scale array, result
    lda array+1,x
    sta result+1
    lda array,x
    asl
    rol result+1
    asl
    rol result+1
    clc
    adc array,x
    sta result
    lda result+1
    adc array+1,x
    sta result+1
    ; Move bits 6..15 into a little-endian word.
    asl result
    rol result+1
    lda #0
    rol
    asl result
    rol result+1
    rol
    ldy result+1
    sty result
    sta result+1
.endmacro

; X selects a packed image descriptor, dest points at a sprite record.
; Subtraction wraps clipped top and left coordinates in VERA's 10 bits.
.proc place
    ldy #0
    lda image_lo,x
    sta (dest),y
    iny
    lda image_hi,x
    sta (dest),y
    iny
    sec
    lda pos_x
    sbc half_width,x
    sta (dest),y
    iny
    lda pos_x+1
    sbc #0
    and #3
    sta (dest),y
    iny
    sec
    lda pos_y
    sbc half_height,x
    sta (dest),y
    iny
    lda pos_y+1
    sbc #0
    and #3
    sta (dest),y
    iny
    lda flip_depth,x
    sta (dest),y
    iny
    lda size_bits,x
    sta (dest),y
    bra advance
.endproc

hide:
    ldy #6
    lda #0
    sta (dest),y
advance:
    clc
    lda dest
    adc #8
    sta dest
    bcc :+
    inc dest+1
:   rts

.proc object
    ldx slot
    lda kind,x
    beq hide
    txa
    asl
    tax
    scale position_x, pos_x
    scale position_y, pos_y
    sec
    lda #<479
    sbc pos_y
    sta pos_y
    lda #>479
    sbc pos_y+1
    sta pos_y+1
    ldx slot
    lda kind,x
    bmi explosion
    cpx #27
    beq player
    bcs bullet
    tay
    ldx rock_id,y
    jmp place
bullet:
    ldx shot_id
    jmp place
player:
    ldy AST_ANGLE
    lda AST_PREVIOUS
    and AST_TICK
    and #4                   ; thrust held and the exhaust blink phase is on
    beq coast
    ldx thrust_id,y
    jmp place
coast:
    ldx ship_id,y
    jmp place
explosion:
    sec
    sbc #$a0
    lsr
    lsr
    tay
    ldx blast_id,y
    jmp place
.endproc

.proc number
    and #15
    tay
    ldx digit_id,y
    jsr place
    clc
    lda pos_x
    adc #15
    sta pos_x
    rts
.endproc

; The last ship frees all eleven life slots. Use three for GAME OVER,
; then three more for INSERT COIN or PUSH START after the explosion.
; X selects the first four-letter piece. All text lies in columns 256..511.
.proc message
    sta pos_x
    stx slot
    lda #3
    sta temp
:   ldy slot
    ldx notice_id,y
    jsr place
    inc slot
    clc
    lda pos_x
    adc #60
    sta pos_x
    dec temp
    bne :-
    rts
.endproc

.proc end_notice
    lda #<(sprite_list+37*8)
    sta dest
    lda #>(sprite_list+37*8)
    sta dest+1
    inc pos_x+1
    lda #79
    sta pos_y
    ldx #0
    lda #<277
    jsr message
    lda AST_STATUS
    cmp #2
    bne done
    lda #249
    sta pos_y
    lda AST_CREDITS
    bne credited
    ldx #3
    lda #<267
    jmp message
credited:
    ldx #6
    lda #<275
    jmp message
done:
    rts
.endproc

.proc prepare_sprites
    lda #<sprite_list
    sta dest
    lda #>sprite_list
    sta dest+1
    stz slot
    lda AST_STATUS
    cmp #2
    bne actors
    ; The final score stays visible while the cabinet waits for start.
    ldx #32
:   jsr hide
    dex
    bne :-
    bra score
actors:
    jsr object
    inc slot
    lda slot
    cmp #32
    bne actors
score:
    ; The score holds four packed decimal digits in tens of points.
    stz pos_x+1
    stz pos_y+1
    lda #62
    sta pos_x
    lda #27
    sta pos_y
    .repeat 2, byte_index
        lda AST_SCORE + 1-byte_index
        lsr
        lsr
        lsr
        lsr
        jsr number
        lda AST_SCORE + 1-byte_index
        jsr number
    .endrepeat
    lda #0
    jsr number
    lda #100
    sta pos_x
    lda #52
    sta pos_y
    stz slot
next_life:
    lda slot
    cmp AST_LIVES
    bcs empty
    ldx life_id
    jsr place
    clc
    lda pos_x
    adc #11
    sta pos_x
    bra more
empty:
    jsr hide
more:
    inc slot
    lda slot
    cmp #11
    bcc next_life
    lda AST_STATUS
    beq :+
    jmp end_notice
:   rts
.endproc

.proc publish_sprites
    stz ctrl
    stz addr_l
    lda #$fc
    sta addr_m
    lda #$11
    sta addr_h
    ; One full page of actors followed by half a page of HUD records.
    ldx #0
:   .repeat 16, i
        lda sprite_list+i,x
        sta data0
    .endrepeat
    txa
    clc
    adc #16
    tax
    bne :-
:   .repeat 16, i
        lda sprite_list+256+i,x
        sta data0
    .endrepeat
    txa
    clc
    adc #16
    tax
    bpl :-
    rts
.endproc
