; VERA draws native 640x480 sprites. Build patterns once on startup
; from hardware lines or shaded art. Both use the same game loop.
.setcpu "65C02"
.include "layout.inc"
.import position_x, position_y, kind, high_scores, initials
.import debris_count, debris_x, debris_y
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
corner = slot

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
; Actor sprite indices match the object arrays. Keep the score and
; eleven life icons after the last object, including the saucer.
saucer_slot = 28
actor_count = 35
first_life = actor_count + 5
sprite_bytes = (first_life + 11 + 2 + 6) * 8  ; seat label and six fragments
sprite_list: .res sprite_bytes

; Cabinet phases from asteroid_t.status that affect the sprite layout.
final_frame = 2
editing_name = 3
attract_mode = 5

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
    bne :+
    jmp finished
:   sta addr_h                  ; minor-axis step
    iny
    lda #7
    sta ctrl                    ; DCSEL 3, ADDR1
    lda (src),y
    and #8
    sta corner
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
    ; The first pixel at a sharp corner gets a white core and a
    ; slightly stronger halo. No extra records or per-frame work.
    lda corner
    beq line
    lda pass
    beq :+
    lda #$77
    bra :++
:   lda #$ff
:   sta data1
    dex
    beq next
line:
    lda ink
:   sta data1                   ; FX chooses the destination nibble
    dex
    bne :-
next:
    iny                         ; eight bytes per record
    bne :+
    inc src+1
:   jmp stroke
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
    bpl solid
    cpx #27
    bne explosion
    lda debris_count
    beq player             ; collision tick still draws the hull
    jmp hide
solid:
    cpx #27
    beq player
    bcc rock
    cpx #saucer_slot
    beq saucer
    ldx shot_id
    jmp place
rock:
    tay
    ldx rock_id,y
    jmp place
saucer:
    tay
    ldx saucer_id-1,y         ; 1 small, 2 large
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

; Both scores in RAM and the current score store four BCD digits in tens.
.proc digit_pair
    pha
    lsr
    lsr
    lsr
    lsr
    jsr number
    pla
.endproc
.proc number
    and #15
    tay
    ldx digit_id,y
    jsr place
.endproc
next_column:
    clc
    lda pos_x
    adc #15
    sta pos_x
    bcc :+
    inc pos_x+1
:   rts

.proc current_score
    stz pos_x+1
    stz pos_y+1
    lda #62
    sta pos_x
    lda #27
    sta pos_y
    lda AST_SCORE+1
    jsr digit_pair
    lda AST_SCORE
    jsr digit_pair
    lda #0
    jmp number
.endproc

; End screens reuse the fixed sprite records. Hide any records left over
; from a previous screen, including partially filled score pages.
.proc clear_tail
:   lda dest
    cmp #<(sprite_list+sprite_bytes)
    bne more
    lda dest+1
    cmp #>(sprite_list+sprite_bytes)
    beq done
more:
    jsr hide
    bra :-
done:
    rts
.endproc

; X selects the first four-letter piece. These headings and prompts
; occupy three records each, centered in columns 256..511.
.proc message
    sta pos_x
    lda #1
    sta pos_x+1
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

.proc prompt
    ; The default 1 COIN 1 PLAY price line stays visible with credit.
    ; Numerals have a baseline origin. The two word sprites are centered.
    lda #1
    sta pos_y+1
    stz pos_x+1
    lda #<417
    sta pos_y
    lda #226
    sta pos_x
    lda #1
    jsr number
    inc pos_x+1
    lda #<409
    sta pos_y
    lda #<284
    sta pos_x
    ldx notice_id+3
    jsr place
    lda #<417
    sta pos_y
    lda #<332
    sta pos_x
    lda #1
    jsr number
    lda #<409
    sta pos_y
    lda #<388
    sta pos_x
    ldx notice_id+4
    jsr place
    lda AST_CREDITS
    beq done
    lda AST_TICK
    and #32
    bne done
    stz pos_y+1
    lda #36
    sta pos_y
    ldx #6
    lda #<275
    jsr message
done:
    jmp clear_tail
.endproc

.proc letter
    beq space
    tay
    ldx letter_id-1,y       ; 1..26 select A..Z
    jsr place
    jmp next_column
space:
    jsr hide
    jmp next_column
.endproc

; The pattern upload pointer is free once VERA starts scanning out.
rank = src
rows_left = src+1
.proc name
    lda rank
    asl
    adc rank
    sta slot
    stz temp
next:
    lda AST_STATUS
    cmp #editing_name
    bne visible
    lda temp
    cmp AST_LETTER
    bne visible
    lda AST_TICK
    and #16
    beq visible
    lda #0
    bra draw
visible:
    ldx slot
    lda initials,x
draw:
    jsr letter
    inc slot
    inc temp
    lda temp
    cmp #3
    bne next
    rts
.endproc

.segment "RODATA"
hints: .byte "LEFT RIGHT", "H TO ENTER"
.segment "CODE"

.proc hint
    lda #250
    sta pos_x
    stz pos_x+1
    lda #10
    sta temp
:   ldx slot
    lda hints,x
    sec
    sbc #('A'-1)
    bcs :+
    lda #0
:   jsr letter
    inc slot
    dec temp
    bne :--
    rts
.endproc

; Place the hull strokes after the HUD. Use the signed high byte of
; each 8.8 displacement. Pieces disappear before they travel 64 units
; on either axis, so the low seven bits include the sign.
.segment "RODATA"
drift_pixels:
    .repeat 128, n
        .byte <((((n ^ 64) * 5) >> 3) - 40)
    .endrepeat
.segment "CODE"

; Add one scaled signed displacement to the saved center.
.macro displace offsets, base_lo, base_hi, result
    lda offsets+1,x
    and #$7f
    tay
    lda drift_pixels,y
    ldy #0
    cmp #$80
    bcc :+
    dey
:   clc
    adc base_lo
    sta result
    tya
    adc base_hi
    sta result+1
.endmacro

.proc fragments
    ldx #54                   ; ship slot 27, two bytes per axis
    scale position_x, src
    scale position_y, pos_y
    lda pos_y
    sta slot
    lda pos_y+1
    sta temp
    lda debris_count
    dec a
    asl
next:
    pha
    tax
    displace debris_x, src, src+1, pos_x
    displace debris_y, slot, temp, pos_y
    sec
    lda #<479
    sbc pos_y
    sta pos_y
    lda #>479
    sbc pos_y+1
    sta pos_y+1
    txa
    lsr
    tay
    ldx shard_id,y
    jsr place
    pla
    dec a
    dec a
    bpl next
    rts
.endproc

; Mark the active seat beside its score in a two-player game.
.proc seat_label
    ldx letter_id+15
    jsr place
    jsr next_column
    lda AST_PLAYER
    inc a
    jmp number
.endproc

.proc show_seat
    lda AST_PLAYERS
    cmp #2
    bne banner
    stz pos_x+1
    stz pos_y+1
    lda #20
    sta pos_x
    lda #27
    sta pos_y
    jsr seat_label
banner:
    ; Both game types draw PLAYER during the initial 128-tick wait.
    lda AST_BANNER
    beq done
    lda #1
    sta pos_x+1
    stz pos_y+1
    lda #96
    sta pos_y
    lda #<286
    sta pos_x
    ldx notice_id+4
    jsr place
    lda #<346
    sta pos_x
    ldx notice_id+5
    jsr place
    lda #104
    sta pos_y
    lda #<370
    sta pos_x
    lda AST_PLAYER
    inc a
    jsr number
done:
    lda debris_count
    beq :+
    jsr fragments
:   jmp clear_tail
.endproc

.proc enter_initials
    lda AST_RANK
    sta rank
    lda #<305
    sta pos_x
    lda #>305
    sta pos_x+1
    lda #186
    sta pos_y
    jsr name
    jsr current_score
    stz slot
    lda #>281
    sta pos_y+1
    lda #<281
    sta pos_y
    jsr hint
    lda #<321
    sta pos_y
    jsr hint
    jmp show_seat
.endproc

; Five rows fit together with the heading and prompt. Only page the
; table if there really is a sixth score. Each half lasts 128 ticks.
.proc leaderboard
    stz rank
    lda high_scores+10
    ora high_scores+11
    bne pages
    jsr hide
    bra rows
pages:
    lda #<447
    sta pos_x
    lda #77
    sta pos_y
    lda #1
    bit AST_TICK
    bpl :+
    ldx #5
    stx rank
    inc a
:   jsr number
rows:
    lda #5
    sta rows_left
    lda #119
    sta pos_y
next:
    lda rank
    asl
    tax
    lda high_scores,x
    ora high_scores+1,x
    beq done
    lda #230
    sta pos_x
    stz pos_x+1
    phx
    lda high_scores+1,x
    jsr digit_pair
    plx
    lda high_scores,x
    jsr digit_pair
    lda #0
    jsr number
    ; Digits use the original baseline. Letter sprites are centered.
    sec
    lda pos_y
    sbc #8
    sta pos_y
    bcs :+
    dec pos_y+1
:   lda #<370
    sta pos_x
    lda #>370
    sta pos_x+1
    jsr name
    clc
    lda pos_y
    adc #60
    sta pos_y
    bcc :+
    inc pos_y+1
:   inc rank
    dec rows_left
    bne next
done:
    jmp prompt
.endproc

.proc prepare_sprites
    lda #<sprite_list
    sta dest
    lda #>sprite_list
    sta dest+1
    stz slot
    lda AST_STATUS
    cmp #final_frame
    bcc actors
    beq final
    cmp #attract_mode
    beq actors
    stz pos_y+1
    lda #69
    sta pos_y
    ldx #9
    lda #<265
    jsr message
    lda AST_STATUS
    cmp #editing_name
    bne :+
    jmp enter_initials
:   jmp leaderboard
final:
    ldx #actor_count
:   jsr hide
    dex
    bne :-
    bra score
actors:
    jsr object
    inc slot
    lda slot
    cmp #actor_count
    bne actors
score:
    jsr current_score
    lda AST_STATUS
    beq lives
    cmp #attract_mode
    bne :+
    jmp prompt
:   lda #79
    sta pos_y
    ldx #0
    lda #<277
    jsr message
    jmp show_seat
lives:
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
    jmp show_seat
.endproc

.proc publish_sprites
    stz ctrl
    stz addr_l
    lda #$fc
    sta addr_m
    lda #$11
    sta addr_h
    ; One full page, then the remaining eight-byte records.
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
:   .repeat 8, i
        lda sprite_list+256+i,x
        sta data0
    .endrepeat
    txa
    clc
    adc #8
    tax
    cpx #<sprite_bytes
    bne :-
    rts
.endproc
