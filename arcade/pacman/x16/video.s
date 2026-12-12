; Commander X16 presentation for the ROM-translated arcade core.
;
; The game owns all behavior. This adapter maps its original video RAM and
; six staged sprites onto VERA. Asset files are loaded before video_init.
; Bank 1 stays selected; no KERNAL or compiler runtime calls are made here.
; Entry: binary arithmetic mode. Exit: A/X/Y and adapter scratch clobbered.

.setcpu "65C02"
.include "x16_layout.inc"       ; ARCADE_FLIP_SCREEN is an absolute CPU address
.import arcade_video_tiles, arcade_video_colors
.import arcade_sprite_output, arcade_sprite_output_pixel
.export x16_video_init, x16_video_present

VERA_ADDR_L = $9f20
VERA_ADDR_M = $9f21
VERA_ADDR_H = $9f22
VERA_DATA0  = $9f23
VERA_DATA1  = $9f24
VERA_CTRL   = $9f25

; Reserved explicitly by the loader; independent of the compiler's $40..$54.
output_row    = $56
output_column = $57
cache_high    = $58
page_rows     = $59
physical_row  = $5a
map_high      = $5b
tile_value    = $5c
color_value   = $5d
tile_flags    = $5e
row_flags     = $5f
sprite_bytes  = $0400           ; eight bytes within reserved $0400..$043f
previous_flip = $0408

.segment "CODE"

.proc x16_video_init
    ; Hide video while clearing maps and old KERNAL sprites.
    stz VERA_CTRL
    lda #$01
    sta $9f29
    stz VERA_ADDR_L
    lda #$40
    sta VERA_ADDR_M
    lda #$11
    sta VERA_ADDR_H
    ldx #32                    ; two 32x64 maps, 8192 bytes total
    ldy #0
clear_maps:
    lda #VIDEO_BLANK_TILE
    sta VERA_DATA0
    stz VERA_DATA0
    dey
    dey
    bne clear_maps
    dex
    bne clear_maps

    ; Fractional scaling needs a four-pixel-aligned display window slightly
    ; wider than the 224-pixel field. An opaque black guard at source x224
    ; prevents sprites from appearing in that small rounding margin. This
    ; column is initialized once; presentation never touches it again.
    lda #$50                   ; layer1 map $15000
    sta VERA_ADDR_M
    ldy #56                    ; column28, two bytes per map entry
    ldx #64
right_guard:
    sty VERA_ADDR_L
    lda #VIDEO_BLANK_TILE
    sta VERA_DATA0
    lda #2                     ; opaque black variant, tile index bit9
    sta VERA_DATA0
    tya
    clc
    adc #64
    tay
    bcc guard_same_page
    inc VERA_ADDR_M
guard_same_page:
    dex
    bne right_guard

    stz VERA_ADDR_L
    lda #$fc
    sta VERA_ADDR_M
    ldx #4
    ldy #0
clear_sprites:
    stz VERA_DATA0
    dey
    bne clear_sprites
    dex
    bne clear_sprites

    ; Uniform 128/77 scaling fits all 288 source rows into VGA's 480 lines.
    ; The complete field occupies 373x479 output pixels. VERA's window has
    ; 4x2-pixel granularity: x132..507,y0..479 centers the field within1.5x0.5
    ; pixels. The right guard above and blank row36 absorb rounding margins.
    lda #2                     ; DCSEL=1
    sta VERA_CTRL
    lda #33                    ; x=132
    sta $9f29
    lda #127                   ; x=508, exclusive
    sta $9f2a
    stz $9f2b                  ; y=0
    lda #240                   ; y=480, exclusive
    sta $9f2c
    stz VERA_CTRL
    lda #77                    ; identical scale factors preserve aspect ratio
    sta $9f2a
    sta $9f2b
    stz $9f2c                  ; black border

    ; Both layers are 32x64, 8x8 tiles, four bits per pixel. Layer 1's four
    ; opaque HUD rows clip sprites vertically to the arcade's y=16..271.
    lda #$42
    sta $9f2d
    sta $9f34
    lda #$a0                   ; map0 $14000, address bits16:9
    sta $9f2e
    lda #$a8                   ; map1 $15000
    sta $9f35
    stz $9f2f
    stz $9f36
    stz $9f30
    stz $9f31
    stz $9f32
    stz $9f33
    stz $9f37
    stz $9f38
    stz $9f39
    stz $9f3a
    lda #$ff
    sta previous_flip
    jsr x16_video_present
    lda #$71                   ; sprites, both layers, VGA
    sta $9f29
    rts
.endproc

; Fast path: two original bytes are compared with an interleaved VRAM
; shadow. The unchanged path costs 25 cycles/entry, including loop control.
; Unrolling four pages avoids pointer arithmetic on every tile. Changes are
; uncommon after a scene is drawn, and only those entries need conversion.
.macro scan_page page
    .local loop, changed_tile, changed_color, next, done
    lda #$60 + page * 2
    sta cache_high
    lda #page * 8
    sta page_rows
    ldx #0
loop:
    lda arcade_video_tiles + page * 256,x
    cmp VERA_DATA1
    bne changed_tile
    lda arcade_video_colors + page * 256,x
    cmp VERA_DATA1
    bne changed_color
next:
    inx
    bne loop
    bra done
changed_tile:
    sta tile_value
    lda VERA_DATA1             ; consume matching color shadow byte
    ldy arcade_video_colors + page * 256,x
    lda tile_value
    jsr update_entry
    bra next
changed_color:
    tay
    lda arcade_video_tiles + page * 256,x
    jsr update_entry
    bra next
 done:
.endmacro

.macro redraw_page page
    .local loop
    lda #$60 + page * 2
    sta cache_high
    lda #page * 8
    sta page_rows
    ldx #0
loop:
    lda arcade_video_tiles + page * 256,x
    ldy arcade_video_colors + page * 256,x
    jsr update_entry
    inx
    bne loop
.endmacro

.proc x16_video_present
    stz VERA_CTRL
    lda #$11                   ; port0 increment1, upper VRAM bank
    sta VERA_ADDR_H
    lda ARCADE_FLIP_SCREEN
    and #1
    cmp previous_flip
    beq scan
    jmp redraw
scan:
    lda #1                     ; raw source shadow at VRAM $16000
    sta VERA_CTRL
    stz VERA_ADDR_L
    lda #$60
    sta VERA_ADDR_M
    lda #$11
    sta VERA_ADDR_H
    stz VERA_CTRL
    scan_page 0
    scan_page 1
    scan_page 2
    scan_page 3
    jmp sprites
redraw:
    sta previous_flip
    cmp #0
    beq normal_flags
    lda #$0c                   ; flip both axes inside every background tile
normal_flags:
    sta row_flags
    redraw_page 0
    redraw_page 1
    redraw_page 2
    redraw_page 3

sprites:
    stz VERA_ADDR_L
    lda #$fc
    sta VERA_ADDR_M
    lda #$11
    sta VERA_ADDR_H
    ldx #0
sprite:
    lda arcade_sprite_output,x
    and #$fc                   ; image*128 /32 is image*4
    sta sprite_bytes
    lda arcade_sprite_output+1,x
    and #31
    tay
    lda video_sprite_address_high,y
    pha                        ; bit7 marks an entirely transparent palette
    and #$0f
    sta sprite_bytes+1
    tya
    lsr
    ora #$50                   ; 16x16 size, palette bank color/2
    sta sprite_bytes+7
    cpx #4
    lda #239
    bcs ordinary_x
    lda #238                   ; original first-two-slot one-pixel correction
ordinary_x:
    sec
    sbc arcade_sprite_output_pixel,x
    sta sprite_bytes+2
    lda #0
    sbc #0
    and #3                     ; ten-bit signed coordinate
    sta sprite_bytes+3
    sec
    lda #16                    ; 272 - source column
    sbc arcade_sprite_output_pixel+1,x
    sta sprite_bytes+4
    lda #1
    sbc #0
    sta sprite_bytes+5
    lda arcade_sprite_output,x
    and #3
    tay
    lda video_sprite_flips,y
    ora #8                     ; sprite depth between layer0 and layer1
    sta sprite_bytes+6
    pla
    bpl visible
    stz sprite_bytes+6
visible:
    ; Hardware lower sprite numbers win, matching the host's 5-to-0 draw
    ; order. Each original slot has a second copy at y-256 for tunnel wrap.
    ldy #0
first_copy:
    lda sprite_bytes,y
    sta VERA_DATA0
    iny
    cpy #8
    bne first_copy
    lda sprite_bytes+5
    dec
    and #3
    sta sprite_bytes+5
    ldy #0
wrapped_copy:
    lda sprite_bytes,y
    sta VERA_DATA0
    iny
    cpy #8
    bne wrapped_copy
    inx
    inx
    cpx #12
    beq done
    jmp sprite
done:
    rts
.endproc

; A=source tile, Y=source color, X=byte index inside the current source page.
; Preserve X so the caller can continue its contiguous source scan.
.proc update_entry
    sta tile_value
    sty color_value
    txa
    asl
    sta VERA_ADDR_L
    lda cache_high
    adc #0                     ; carry is the source index's high bit
    sta VERA_ADDR_M
    lda tile_value
    sta VERA_DATA0
    lda color_value
    sta VERA_DATA0

    ; Reverse the arcade's rotated 32x32 video RAM addressing. The four
    ; outside RAM rows encode the top/bottom HUD; their corner bytes are
    ; invisible. All other RAM rows become columns in the upright maze.
    txa
    lsr
    lsr
    lsr
    lsr
    lsr
    ora page_rows
    sta physical_row
    cmp #2
    bcc bottom_hud
    cmp #30
    bcs top_hud
    lda #29
    sec
    sbc physical_row
    sta output_column
    txa
    and #31
    clc
    adc #2
    sta output_row
    bra mapped
bottom_hud:
    clc
    adc #34
    bra hud_column
top_hud:
    sec
    sbc #30
hud_column:
    sta output_row
    txa
    and #31
    cmp #2
    bcc invisible
    cmp #30
    bcs invisible
    sta output_column
    lda #29
    sec
    sbc output_column
    sta output_column
mapped:
    lda previous_flip
    beq positioned
    lda #35
    sec
    sbc output_row
    sta output_row
    lda #27
    sec
    sbc output_column
    sta output_column
positioned:
    lda color_value
    and #31
    tay
    lda video_palette_attributes,y
    ora row_flags
    sta tile_flags
    lda output_row
    lsr
    lsr
    ora #$40                   ; layer0 map at $14000
    sta map_high
    lda output_row
    cmp #2
    bcc opaque_hud
    cmp #34
    bcc write_entry
opaque_hud:
    lda map_high
    ora #$10                   ; layer1 HUD map at $15000
    sta map_high
    lda tile_flags
    ora #2                     ; opaque-background tile bank, index bit9
    sta tile_flags
write_entry:
    lda output_row
    and #3
    lsr
    ror                        ; row low two bits become address bits7:6
    ror
    asl output_column
    ora output_column
    sta VERA_ADDR_L
    lda map_high
    sta VERA_ADDR_M
    lda tile_value
    sta VERA_DATA0
    lda tile_flags
    sta VERA_DATA0
invisible:
    rts
.endproc

.segment "RODATA"
.include "video_assets.inc"
