; Upright 224 x 256 cabinet. The loader installs the sprite patterns,
; glyphs, screen maps and palette once. All positions are unscaled.
.setcpu "65C02"
.importzp invaders
.import alien_x, alien_y, alien_image, shield, bomb_x, bomb_y, bomb_pose
.export video_init, video_tick

addr_l = $9f20
addr_m = $9f21
addr_h = $9f22
data   = $9f23
ctrl   = $9f25
map    = $9f2e

; invaders_t has two words and 31 consecutive bytes in cc8b.
score       = invaders
credits     = invaders+4
lives       = invaders+5
mode        = invaders+7
player_x    = invaders+10
death_timer = invaders+11
shot_x      = invaders+13
shot_y      = invaders+14
blast_x     = invaders+30
blast_y     = invaders+31
blast_timer = invaders+32
saucer_x    = invaders+33
saucer_step = invaders+34

; Scratch is private to this synchronous update.
page       = $22
value      = $23                 ; two bytes
digit      = $25
slots_left = $26
size       = $27
left_bits  = $28
right_bits = $29
pair_x     = $2a
block      = $2b

.segment "BSS"
record: .res 2

.segment "RODATA"
.include "video.inc"
; 2 KiB maps, selected by mode and presence of credits.
map_base: .byte $10, $14, $18, $18, $1c, $20
place_lo: .lobytes 1000,100,10,1
place_hi: .hibytes 1000,100,10,1
first_pose: .byte bomb_base, bomb_base+4, bomb_base+8
shield_x: .byte 32, 77, 122, 167
green_pair: .byte $00, $01, $10, $11

.segment "CODE"
.proc video_init
    stz ctrl
    lda #1
    sta $9f29
    lda #2
    sta ctrl
    lda #29                       ; 404 x 462 centered output
    sta $9f29
    lda #130
    sta $9f2a
    lda #5
    sta $9f2b
    lda #236
    sta $9f2c
    stz ctrl
    lda #71                       ; 128/71 on both axes
    sta $9f2a
    sta $9f2b
    stz $9f2c
    stz $9f2d                      ; 32 x 32 cells, 1 bpp
    lda #8                         ; 8 x 8 tiles at $01000
    sta $9f2f
    stz $9f30
    stz $9f31
    stz $9f32
    stz $9f33
    lda #6                         ; retire every previous sprite
    sta addr_l
    lda #$fc
    sta addr_m
    lda #$41
    sta addr_h
    ldx #128
:   stz data
    dex
    bne :-
    stz record
    stz record+1
    jsr video_tick
    lda #$51                       ; VGA, layer 0 and sprites
    sta $9f29
    rts
.endproc

.proc video_tick
    stz ctrl
    jsr status
    stz addr_l
    lda #$fc
    sta addr_m
    lda #$11
    sta addr_h
    lda #66                        ; 55 aliens + 7 actors + 4 shields
    sta slots_left
    lda mode
    cmp #1
    bne retire
    jsr actors
    jsr barriers
retire:
    ldx slots_left
    beq done
    lda addr_l
    ora #6
    sta addr_l
    lda #$41                       ; depth only, one byte every 8
    sta addr_h
:   stz data
    dex
    bne :-
done:
    lda mode
    cmp #1
    bne idle
    jmp damage
idle:
    rts
.endproc

.proc status
    lda credits
    cmp #1
    lda mode
    rol
    tax
    lda map_base,x
    sta map
    asl
    sta page
    lda #$20                       ; write glyph IDs, preserve colors
    sta addr_h
    lda score
    sta value
    lda score+1
    sta value+1
    cmp record+1
    bcc draw
    bne save
    lda value
    cmp record
    bcc draw
save:
    lda value
    sta record
    lda value+1
    sta record+1
draw:
    lda page
    sta addr_m
    lda #$84                       ; row 2, column 2
    sta addr_l
    ldx #0
    jsr number
    lda record
    sta value
    lda record+1
    sta value+1
    lda #$98                       ; column 12
    sta addr_l
    ldx #0
    jsr number
    lda page
    ora #7
    sta addr_m
    lda #$80                       ; row 30, column 0
    sta addr_l
    lda lives
    inc a
    sta data
    stz data
    ldx #1
reserve:
    cpx lives
    bcs blank
    lda #11
    sta data
    inc a
    sta data
    bra next
blank:
    stz data
    stz data
next:
    inx
    cpx #8
    bne reserve
    lda #$b0                       ; column 24
    sta addr_l
    lda credits
    sta value
    stz value+1
    ldx #2                         ; tail call for two digits
.endproc

; Repeated subtraction is bounded by nine per place. ID 1 draws a zero.
.proc number
position:
    lda #1
    sta digit
subtract:
    sec
    lda value
    sbc place_lo,x
    tay
    lda value+1
    sbc place_hi,x
    bcc publish
    sty value
    sta value+1
    inc digit
    bra subtract
publish:
    lda digit
    sta data
    inx
    cpx #4
    bne position
    rts
.endproc

.proc actors
    lda #$10                       ; 16 x 8
    sta size
    ldx #0
scan:
    lda alien_y,x
    beq skip
    tay
    lda alien_image,x              ; 16 source columns -> 64 VERA bytes
    lsr
    lsr
    lsr
    sta data
    stz data
    lda alien_x,x
    jsr locate
skip:
    inx
    cpx #55
    bne scan
    lda blast_timer
    beq ship
    lda #blast
    sta data
    stz data
    ldy blast_y
    lda blast_x
    jsr locate
ship:
    lda death_timer
    beq intact
    and #4
    beq second
    lda #burst_a
    bra player
second:
    lda #burst_b
    bra player
intact:
    lda #cannon
player:
    sta data
    stz data
    ldy #32
    lda player_x
    jsr locate
    lda saucer_step
    beq missiles
    lda #$20                       ; 32 x 8
    sta size
    lda #saucer
    sta data
    stz data
    ldy #208
    lda saucer_x
    jsr locate
missiles:
    stz size                       ; 8 x 8
    ldx #2
bomb:
    lda bomb_y,x
    beq next
    tay
    clc
    lda bomb_pose,x
    adc first_pose,x
    sta data
    stz data
    lda bomb_x,x
    dec a
    jsr locate
next:
    dex
    bpl bomb
    ldy shot_y
    beq done
    lda #shot
    sta data
    stz data
    lda shot_x
    jmp locate
done:
    rts
.endproc

; A = left edge, Y = height above floor. Sprites share the same colors
; at every overlap. Palette 1..8 tints exactly the rows below height 72.
.proc locate
    sta data
    stz data
    tya
    eor #$ff
    sec
    sbc #7
    sta data
    stz data
    lda #8
    sta data
    cpy #65
    bcc set
    cpy #72
    bcs upper
    tya
    eor #$ff
    clc
    adc #73
    bra set
upper:
    lda #0
    cpy #192
    bcc set
    lda #9
set:
    ora size
    sta data
    dec slots_left
    rts
.endproc

.proc barriers
    ldx #0
:   txa
    asl
    asl
    asl
    ora #$40                       ; $0800 + $100 per shield, in units of 32
    sta data
    stz data
    lda shield_x,x
    sta data
    stz data
    lda #192
    sta data
    stz data
    lda #8
    sta data
    lda #$68                       ; 32 x 16, green
    sta data
    dec slots_left
    inx
    cpx #4
    bne :-
    rts
.endproc

; Transpose two adjacent columns into a 4bpp byte per row. VERA steps
; up one sprite row at a time. Only the 22 visible columns are touched.
.proc damage
    lda #$58                       ; -16
    sta addr_h
    lda #8
    sta block
    ldx #0
shield_loop:
    stz pair_x
pair_loop:
    lda pair_x
    ora #$f0
    sta addr_l
    lda block
    sta addr_m
    jsr half
    inx
    jsr half
    inx
    inx
    inx
    inc pair_x
    lda pair_x
    cmp #11
    bne pair_loop
    inc block
    lda block
    cmp #12
    bne shield_loop
    rts
half:
    lda shield,x
    sta left_bits
    lda shield+2,x
    sta right_bits
    .repeat 8
        lda #0
        lsr left_bits
        rol
        lsr right_bits
        rol
        tay
        lda green_pair,y
        sta data
    .endrepeat
    rts
.endproc
