; Commander X16 VERA video adapter for Impossible Mission (C64 VIC-II -> VERA).
;
; Display: 320x200 scaled 2x -> 640x400 centered in 640x480 (VSTART=20, VSTOP=220).
; Single 4bpp Layer 0 tilemap (64x32) with 1024 tiles provides an exact,
; flicker-free row-15 pocket-computer charset & palette split without raster IRQs:
;   $00000..$01FFF : Tiles   0..255  Active top charset, Hi-Res 4bpp (0=bg, 1=fg)
;   $02000..$03FFF : Tiles 256..511  Active top charset, Multicolor 4bpp (0=bg,2=mc1,3=mc2,1=fg)
;   $04000..$05FFF : Tiles 512..767  Pocket charset, Hi-Res 4bpp (4=black, 1=fg)
;   $06000..$07FFF : Tiles 768..1023 Pocket charset, Multicolor 4bpp (4=blk,6=ltblu,7=dkblu,1=fg)
;   $08000..$08FFF : Layer 0 Tilemap (64x32, 4bpp)
;   $09000..$0CFFF : 8 Dynamic Sprite Slots ($0800 B each, 32x32 / 64x32 / 32x64 4bpp)
;   $1FA00..$1FBFF : Palette (sub-pals 0..7 tiles, sub-pals 8..15 sprites 0..7)
;   $1FC00..$1FC3F : Sprite Attributes 0..7
;
; ZP scratch: $2C..$3F. Work RAM lives in BSS (non-overlapping with GOLDEN_BSS).

.setcpu "65C02"
.include "x16_layout.inc"

.import im_screen, im_color, im_map, im_piece_work, im_bitrev, im_term_color_bak
.export x16_video_init, x16_video_present

RAM_BANK    = $00
VERA_ADDR_L = $9F20
VERA_ADDR_M = $9F21
VERA_ADDR_H = $9F22
VERA_DATA0  = $9F23
VERA_CTRL   = $9F25
DC_VIDEO    = $9F29
DC_HSCALE   = $9F2A
DC_VSCALE   = $9F2B
DC_BORDER   = $9F2C
DC_HSTART   = $9F29
DC_HSTOP    = $9F2A
DC_VSTART   = $9F2B
DC_VSTOP    = $9F2C
L0_CONFIG   = $9F2D
L0_MAPBASE  = $9F2E
L0_TILEBASE = $9F2F
L0_HSCROLL_L= $9F30
L0_HSCROLL_H= $9F31
L0_VSCROLL_L= $9F32
L0_VSCROLL_H= $9F33

; ZP scratch ($2C..$3F)
v_src       = $2C   ; 2B
v_scr       = $2E   ; 2B
v_col       = $30   ; 2B
v_cnt       = $32
v_row       = $33
v_tmp0      = $34
v_tmp1      = $35
v_tmp2      = $36
v_tmp3      = $37
v_spr       = $38
v_flg       = $39
v_xlo       = $3A
v_xhi       = $3B
v_ylo       = $3C
v_yhi       = $3D
v_bg_nib    = $3E
v_bank      = $3F

.segment "BSS"
spr_buf:       .res 64  ; scratch copy of 1 C64 sprite (flipped or dragged piece)
spr_cache_img: .res 8   ; cached image ptr ($FF = invalid)
spr_cache_flg: .res 8   ; cached flags (mc|ex|ey|flip)
cur_charset:   .res 1   ; currently uploaded top charset ($FF = none)
cur_pkt_mode:  .res 1   ; cached pocket_mode ($FF = none)
cur_simon_dyn: .res 1   ; nonzero when tiles $00..$11 hold im_simon_buf
cur_pkt_sum:   .res 1   ; additive checksum of im_map / im_piece_work
cur_pkt_xor:   .res 1   ; xor checksum of im_map / im_piece_work
cur_drag_slot: .res 1   ; active dragged pocket slot (0..5, or $FF none)
c64_rgb_tbl:   .res 32  ; 16 x 2B VERA Colodore RGB copied from Bank 2

.segment "CODE"

; =========================================================================
; x16_video_init: configure VERA, copy palette table, upload pocket charset
; =========================================================================
x16_video_init:
    stz VERA_CTRL           ; DCSEL=0, ADDRSEL=0
    lda #$51                ; VGA + Layer 0 + Sprites
    sta DC_VIDEO
    lda #64                 ; 2x H scale (320px)
    sta DC_HSCALE
    lda #64                 ; 2x V scale (200px)
    sta DC_VSCALE
    lda #4                  ; Palette entry 4 = pure black border
    sta DC_BORDER

    lda #$02                ; DCSEL=1
    sta VERA_CTRL
    stz DC_HSTART
    lda #160                ; 640px
    sta DC_HSTOP
    lda #20                 ; 40px top margin
    sta DC_VSTART
    lda #220                ; 440px bottom (400px active)
    sta DC_VSTOP
    stz VERA_CTRL           ; DCSEL=0

    ; Layer 0: 64x32 4bpp tiles, map=$08000 ($40), tiles=$00000 ($00)
    lda #$12                ; mapw=64 (01<<4), maph=32 (00<<6), 4bpp (10)
    sta L0_CONFIG
    lda #$40                ; $08000 >> 9
    sta L0_MAPBASE
    stz L0_TILEBASE         ; $00000, 8x8 tiles
    stz L0_HSCROLL_L
    stz L0_HSCROLL_H
    stz L0_VSCROLL_L
    stz L0_VSCROLL_H

    ; Copy 32-byte Colodore VERA RGB table from Bank 2 $B840 -> c64_rgb_tbl
    lda #2
    sta RAM_BANK
    ldx #31
@cp_rgb:
    lda $B840,x
    sta c64_rgb_tbl,x
    dex
    bpl @cp_rgb

    ; Invalidate caches
    lda #$FF
    sta cur_charset
    sta cur_pkt_mode
    sta cur_drag_slot
    stz cur_simon_dyn
    stz cur_pkt_sum
    stz cur_pkt_xor
    ldx #7
@inv_spr:
    sta spr_cache_img,x
    sta spr_cache_flg,x
    dex
    bpl @inv_spr

    ; Clear 64x32 tilemap ($08000..$08FFF) to blank tile 0
    stz VERA_ADDR_L
    lda #$80
    sta VERA_ADDR_M
    lda #$10                ; Bank 0, inc +1
    sta VERA_ADDR_H
    ldx #$10                ; 16 pages = 4096 bytes
    ldy #0
@clr_map:
    stz VERA_DATA0
    iny
    bne @clr_map
    dex
    bne @clr_map

    ; Upload base Pocket Computer charset (Bank 2 $B000, 256 chars)
    ; into tiles 512..767 ($04000) and 768..1023 ($06000)
    lda #2
    sta v_bank
    lda #$00
    sta v_src
    lda #$B0
    sta v_src+1
    lda #0                  ; 256 chars
    sta v_cnt
    lda #$40                ; VRAM $04000 (Hi-Res pocket)
    ldx #$60                ; VRAM $06000 (Multicolor pocket)
    ldy #1                  ; is_pocket = 1
    jsr upload_charset_pair

    ; Upload minimap border tiles ($F0..$F5, 6 chars from Bank 2 $B800)
    lda #2
    sta v_bank
    lda #$00
    sta v_src
    lda #$B8
    sta v_src+1
    lda #6
    sta v_cnt
    lda #$5E                ; $04000 + $F0*32 = $05E00
    ldx #$7E                ; $06000 + $F0*32 = $07E00
    ldy #1
    jsr upload_charset_pair

    ; Initialize static entries of tile sub-palettes 0..7
    jsr init_tile_palettes

    lda #1
    sta RAM_BANK
    rts

; =========================================================================
; x16_video_present: sync charsets, palette, 40x25 tilemap, and 8 sprites
; =========================================================================
x16_video_present:
    ; 1. Upload active top charset if charset_sel changed (0=elev, 1=room)
    lda IM_CHARSET_SEL
    cmp cur_charset
    beq @charset_ok
    sta cur_charset
    lda #2
    sta v_bank
    stz v_src
    lda cur_charset
    bne @room_chr
    lda #$A0                ; Elevator charset ($A000 in Bank 2)
    bra @do_top_chr
@room_chr:
    lda #$A8                ; Room charset ($A800 in Bank 2)
@do_top_chr:
    sta v_src+1
    stz v_cnt               ; 256 chars
    lda #$00                ; VRAM $00000 (Hi-Res top)
    ldx #$20                ; VRAM $02000 (Multicolor top)
    ldy #0                  ; is_pocket = 0
    jsr upload_charset_pair
    stz cur_simon_dyn
@charset_ok:

    ; 1b. Sync dynamic tiles $00..$11 (im_simon_buf = im_term_color_bak in GOLDEN_BSS)
    ;     during room furniture search popups and Simon-Says keyboard rooms.
    lda cur_charset
    cmp #1
    bne @simon_ok
    lda IM_SEARCH_POPUP
    bne @want_simon
    lda IM_ROOM_MODE
    cmp #$11
    beq @want_simon
    cmp #$1B
    beq @want_simon
    lda cur_simon_dyn
    beq @simon_ok
    stz cur_simon_dyn
    lda #2
    sta v_bank
    stz v_src
    lda #$A8                ; Restore original room tiles $00..$11 from Bank 2
    sta v_src+1
    bra @do_simon_up
@want_simon:
    lda #1
    sta cur_simon_dyn
    sta v_bank              ; GOLDEN_BSS ($0400..$05FF) is always visible
    lda #<im_term_color_bak
    sta v_src
    lda #>im_term_color_bak
    sta v_src+1
@do_simon_up:
    lda #18                 ; 18 tiles = 144 bytes ($00..$11)
    sta v_cnt
    lda #$00                ; VRAM $00000 (Hi-Res top)
    ldx #$20                ; VRAM $02000 (Multicolor top)
    ldy #0
    jsr upload_charset_pair
@simon_ok:

    ; 2. When in elevator mode, keep live minimap / pocket pieces ($8A..$EF) synced
    ;    whenever pocket_mode or the tile bitmap checksum changes.
    lda IM_IN_ROOM
    beq :+
    jmp @pkt_ok
:   lda IM_POCKET_MODE
    bne @chk_pieces
    lda #<im_map
    sta v_scr
    lda #>im_map
    sta v_scr+1
    lda #48                 ; 816 = 3*256 + 48
    bra @do_pkt_hash
@chk_pieces:
    lda #<im_piece_work
    sta v_scr
    lda #>im_piece_work
    sta v_scr+1
    lda #96                 ; 864 = 3*256 + 96
@do_pkt_hash:
    sta v_tmp2              ; tail count
    stz v_tmp0              ; sum
    stz v_tmp1              ; xor
    ldx #3                  ; 3 full pages
@hash_pg:
    ldy #0
@hash_b:
    lda (v_scr),y
    clc
    adc v_tmp0
    sta v_tmp0
    lda (v_scr),y
    eor v_tmp1
    sta v_tmp1
    iny
    bne @hash_b
    inc v_scr+1
    dex
    bne @hash_pg
    ldy v_tmp2
    beq @hash_cmp
@hash_tl:
    dey
    lda (v_scr),y
    clc
    adc v_tmp0
    sta v_tmp0
    lda (v_scr),y
    eor v_tmp1
    sta v_tmp1
    cpy #0
    bne @hash_tl
@hash_cmp:
    lda IM_POCKET_MODE
    cmp cur_pkt_mode
    bne @pkt_dirty
    lda v_tmp0
    cmp cur_pkt_sum
    bne @pkt_dirty
    lda v_tmp1
    cmp cur_pkt_xor
    beq @pkt_ok
@pkt_dirty:
    lda IM_POCKET_MODE
    sta cur_pkt_mode
    lda v_tmp0
    sta cur_pkt_sum
    lda v_tmp1
    sta cur_pkt_xor
    lda #1
    sta v_bank              ; MAIN RAM (Bank 1 active)
    lda cur_pkt_mode
    bne @pkt_pieces
    lda #<im_map
    sta v_src
    lda #>im_map
    sta v_src+1
    lda #102                ; 816 / 8 = 102 chars ($8A..$EF)
    bra @do_pkt_dyn
@pkt_pieces:
    lda #<im_piece_work
    sta v_src
    lda #>im_piece_work
    sta v_src+1
    lda #108                ; 864 / 8 = 108 chars
@do_pkt_dyn:
    sta v_cnt
    ; Target VRAM: $04000 + $8A*32 = $05140 and $06000 + $8A*32 = $07140
    lda #$40
    sta v_tmp2              ; low byte $40
    lda #$51
    ldx #$71
    ldy #1
    jsr upload_charset_pair_lo
@pkt_ok:

    ; 3. Sync dynamic palette colors (bg, bg1, bg2, sprite colors)
    jsr sync_palette

    ; 4. Copy 40x25 logical tilemap (im_screen/im_color) -> VERA Layer 0 ($08000)
    jsr sync_tilemap

    ; 5. Sync all 8 hardware sprites (bitmaps + VERA attributes $1FC00..$1FC3F)
    jsr sync_sprites

    ; Always restore HiRAM Bank 1 (RODATA) before returning to C core
    lda #1
    sta RAM_BANK
    rts

; =========================================================================
; init_tile_palettes: populate fixed fg/black/pocket-MC colors for pals 0..7
; =========================================================================
init_tile_palettes:
    ldx #0                  ; sub-palette k = 0..7
@pal_loop:
    stx v_tmp0
    ; Palette VRAM addr = $1FA00 + k*32
    txa
    asl a
    asl a
    asl a
    asl a
    asl a                   ; k * 32
    sta VERA_ADDR_L
    lda #$FA
    sta VERA_ADDR_M
    lda #$11                ; Bank 1, inc +1
    sta VERA_ADDR_H

    ; Entry 0: placeholder black (updated in sync_palette)
    stz VERA_DATA0
    stz VERA_DATA0
    ; Entry 1: C64 color k
    txa
    asl a
    tay
    lda c64_rgb_tbl,y
    sta VERA_DATA0
    lda c64_rgb_tbl+1,y
    sta VERA_DATA0
    ; Entry 2 & 3: placeholders (bg1, bg2 updated in sync_palette)
    stz VERA_DATA0
    stz VERA_DATA0
    stz VERA_DATA0
    stz VERA_DATA0
    ; Entry 4 & 5: pure black ($000) for pocket bg & border
    stz VERA_DATA0
    stz VERA_DATA0
    stz VERA_DATA0
    stz VERA_DATA0
    ; Entry 6: C64 light blue ($0E) for pocket MC1
    lda c64_rgb_tbl+28
    sta VERA_DATA0
    lda c64_rgb_tbl+29
    sta VERA_DATA0
    ; Entry 7: C64 dark blue ($06) for pocket MC2
    lda c64_rgb_tbl+12
    sta VERA_DATA0
    lda c64_rgb_tbl+13
    sta VERA_DATA0

    ldx v_tmp0
    inx
    cpx #8
    bcc @pal_loop
    rts

; =========================================================================
; sync_palette: update bg_color, bg1_color, bg2_color, and sprite palettes
; =========================================================================
sync_palette:
    ; Global backdrop ($1FA00) = bg_color
    stz VERA_ADDR_L
    lda #$FA
    sta VERA_ADDR_M
    lda #$11
    sta VERA_ADDR_H
    lda IM_BG_COLOR
    and #$0F
    asl a
    tay
    lda c64_rgb_tbl,y
    sta VERA_DATA0
    lda c64_rgb_tbl+1,y
    sta VERA_DATA0

    ; Update entries 2 (bg1) and 3 (bg2) in tile sub-palettes 0..7
    lda IM_BG1_COLOR
    and #$0F
    asl a
    tay
    lda c64_rgb_tbl,y
    sta v_tmp0
    lda c64_rgb_tbl+1,y
    sta v_tmp1
    lda IM_BG2_COLOR
    and #$0F
    asl a
    tay
    lda c64_rgb_tbl,y
    sta v_tmp2
    lda c64_rgb_tbl+1,y
    sta v_tmp3

    ldx #0
    lda #$04                ; entry 2 offset = 4 bytes into sub-palette
@bg12_loop:
    sta VERA_ADDR_L
    lda #$FA
    sta VERA_ADDR_M
    lda #$11
    sta VERA_ADDR_H
    lda v_tmp0
    sta VERA_DATA0
    lda v_tmp1
    sta VERA_DATA0
    lda v_tmp2
    sta VERA_DATA0
    lda v_tmp3
    sta VERA_DATA0
    lda VERA_ADDR_L         ; advanced by 4 -> add 28 to reach next sub-palette+4
    clc
    adc #28
    inx
    cpx #8
    bcc @bg12_loop

    ; Update sprite sub-palettes 8..15 ($1FB00 + s*32):
    ;   entry 1 = spr_shared_col ($D025)
    ;   entry 2 = im_sprites.color[s]
    ;   entry 3 = spr_mc2_color ($D026)
    lda IM_SPR_SHARED_COL
    and #$0F
    asl a
    tay
    lda c64_rgb_tbl,y
    sta v_tmp0
    lda c64_rgb_tbl+1,y
    sta v_tmp1
    lda IM_SPR_MC2_COLOR
    and #$0F
    asl a
    tay
    lda c64_rgb_tbl,y
    sta v_tmp2
    lda c64_rgb_tbl+1,y
    sta v_tmp3

    ldx #0
@spal_loop:
    txa
    asl a
    asl a
    asl a
    asl a
    asl a
    ora #$02                ; start at entry 1 (offset +2)
    sta VERA_ADDR_L
    lda #$FB
    sta VERA_ADDR_M
    lda #$11
    sta VERA_ADDR_H
    ; entry 1: shared mc1
    lda v_tmp0
    sta VERA_DATA0
    lda v_tmp1
    sta VERA_DATA0
    ; entry 2: sprite individual color
    lda IM_SPR_COLOR,x
    and #$0F
    asl a
    tay
    lda c64_rgb_tbl,y
    sta VERA_DATA0
    lda c64_rgb_tbl+1,y
    sta VERA_DATA0
    ; entry 3: shared mc2
    lda v_tmp2
    sta VERA_DATA0
    lda v_tmp3
    sta VERA_DATA0
    inx
    cpx #8
    bcc @spal_loop
    rts

; =========================================================================
; sync_tilemap: copy 40x25 im_screen + im_color to VERA Layer 0 ($08000)
; Rows 15..24 use pocket tiles (tile_hi +2) whenever IM_IN_ROOM == 0.
; =========================================================================
sync_tilemap:
    lda #<im_screen
    sta v_scr
    lda #>im_screen
    sta v_scr+1
    lda #<im_color
    sta v_col
    lda #>im_color
    sta v_col+1

    stz v_row
    stz v_tmp0              ; VRAM addr low
    lda #$80
    sta v_tmp1              ; VRAM addr mid ($08000)

@row_loop:
    lda v_tmp0
    sta VERA_ADDR_L
    lda v_tmp1
    sta VERA_ADDR_M
    lda #$10                ; Bank 0, inc +1
    sta VERA_ADDR_H

    ; v_tmp2 = base tile_hi (0 for top, 2 for pocket split on rows >= 15 in elev)
    stz v_tmp2
    lda IM_IN_ROOM
    bne @not_pkt
    lda v_row
    cmp #15
    bcc @not_pkt
    lda #2
    sta v_tmp2
@not_pkt:

    ldy #0
@col_loop:
    lda (v_scr),y
    sta VERA_DATA0          ; tile_idx low byte
    lda (v_col),y
    tax
    and #$07
    asl a
    asl a
    asl a
    asl a                   ; pal_offset << 4
    ora v_tmp2              ; +0 (top) or +2 (pocket)
    cpx #$08
    bcc @hires_tile
    ora #$01                ; +1 -> multicolor tile bank
@hires_tile:
    sta VERA_DATA0
    iny
    cpy #40
    bcc @col_loop

    ; Advance v_scr / v_col by 40, VERA row addr by 128 (64 tiles * 2B)
    lda v_scr
    clc
    adc #40
    sta v_scr
    bcc :+
    inc v_scr+1
:   lda v_col
    clc
    adc #40
    sta v_col
    bcc :+
    inc v_col+1
:   lda v_tmp0
    clc
    adc #128
    sta v_tmp0
    bcc :+
    inc v_tmp1
:   inc v_row
    lda v_row
    cmp #25
    bcc @row_loop
    rts

; =========================================================================
; upload_charset_pair: convert v_cnt (0=256) 8x8 C64 chars at (v_bank:v_src)
; into Hi-Res 4bpp at (A<<8 | 0) and Multicolor 4bpp at (X<<8 | 0).
; Y = 0 (top charset) or 1 (pocket charset).
; =========================================================================
upload_charset_pair:
    stz v_tmp2              ; low byte = 0
upload_charset_pair_lo:
    sta v_tmp0              ; Hi-Res VRAM mid
    stx v_tmp1              ; Multicolor VRAM mid
    sty v_flg               ; 0=top, 1=pocket
    lda #0
    cpy #0
    beq :+
    lda #4                  ; pocket bg nibble = 4 (black)
:   sta v_bg_nib

    ; Save source pointer for second pass (multicolor)
    lda v_src
    sta v_scr
    lda v_src+1
    sta v_scr+1

    lda v_bank
    sta RAM_BANK

    ; --- Pass 1: Hi-Res 4bpp ---
    lda v_tmp2
    sta VERA_ADDR_L
    lda v_tmp0
    sta VERA_ADDR_M
    lda #$10                ; Bank 0, inc +1
    sta VERA_ADDR_H

    lda v_cnt
    sta v_row
@hr_char:
    ldy #0
@hr_row:
    lda (v_src),y
    sta v_xlo
    ldx #4                  ; 4 pairs of 2 pixels -> 4 VERA bytes
@hr_pair:
    lda v_bg_nib
    asl v_xlo
    bcc :+
    lda #1
:   asl a
    asl a
    asl a
    asl a
    sta v_xhi
    lda v_bg_nib
    asl v_xlo
    bcc :+
    lda #1
:   ora v_xhi
    sta VERA_DATA0
    dex
    bne @hr_pair
    iny
    cpy #8
    bcc @hr_row
    lda v_src
    clc
    adc #8
    sta v_src
    bcc :+
    inc v_src+1
:   dec v_row
    bne @hr_char

    ; --- Pass 2: Multicolor 4bpp ---
    lda v_scr
    sta v_src
    lda v_scr+1
    sta v_src+1

    lda v_tmp2
    sta VERA_ADDR_L
    lda v_tmp1
    sta VERA_ADDR_M
    lda #$10
    sta VERA_ADDR_H

    lda v_cnt
    sta v_row
@mc_char:
    ldy #0
@mc_row:
    lda (v_src),y
    sta v_xlo
    ldx #4                  ; 4 2-bit multicolor pairs -> 4 VERA bytes
@mc_pair:
    lda #0
    asl v_xlo
    rol a
    asl v_xlo
    rol a
    phx
    ldx v_flg
    beq :+
    ora #$04                ; pocket MC table offset
:   tax
    lda mc_nibble_tbl,x
    sta VERA_DATA0
    plx
    dex
    bne @mc_pair
    iny
    cpy #8
    bcc @mc_row
    lda v_src
    clc
    adc #8
    sta v_src
    bcc :+
    inc v_src+1
:   dec v_row
    bne @mc_char
    rts

; Double-pixel 4bpp bytes for 2-bit multicolor values (00, 01, 10, 11)
mc_nibble_tbl:
    .byte $00, $22, $33, $11    ; Top: 0=bg, 2=bg1, 3=bg2, 1=fg
    .byte $44, $66, $77, $11    ; Pocket: 4=black, 6=ltblue, 7=dkblue, 1=fg

; =========================================================================
; sync_sprites: upload dirty C64 sprites -> VERA 4bpp slots & update attrs
; =========================================================================
sync_sprites:
    ; Track dragged puzzle piece slot ($36/$37) and invalidate affected slots on change
    lda #$FF
    ldx IM_POCKET_UI
    cpx #2
    bne @chk_drag_chg
    ldx IM_POCKET_DRAG
    cpx #6
    bcs @chk_drag_chg
    txa
@chk_drag_chg:
    cmp cur_drag_slot
    beq @drag_ok
    sta cur_drag_slot
    lda #$FF
    sta spr_cache_img+4
    sta spr_cache_img+5
    sta spr_cache_img+6
@drag_ok:
    stz v_spr
@sp_loop:
    ldx v_spr
    lda spr_bit_tbl,x
    sta v_tmp3              ; bitmask for sprite s

    ; Check enabled
    and IM_SPR_ENABLED
    bne @sp_enabled

    ; Disabled: zero Z-depth in sprite attr byte 6 ($1FC06 + s*8)
    txa
    asl a
    asl a
    asl a
    ora #$06
    sta VERA_ADDR_L
    lda #$FC
    sta VERA_ADDR_M
    lda #$01                ; Bank 1, inc 0
    sta VERA_ADDR_H
    stz VERA_DATA0
    jmp @sp_next

@sp_enabled:
    ; Build packed flags byte: bit0=mc, bit1=ex, bit2=ey, bit3=flip_x
    stz v_flg
    lda v_tmp3
    and IM_SPR_MC
    beq :+
    lda #$01
    tsb v_flg
:   lda v_tmp3
    and IM_SPR_EXPX
    beq :+
    lda #$02
    tsb v_flg
:   lda v_tmp3
    and IM_SPR_EXPY
    beq :+
    lda #$04
    tsb v_flg
:   lda v_tmp3
    and IM_SPR_FLIPX
    beq :+
    lda #$08
    tsb v_flg
:
    ; Check cache (image + flags)
    lda IM_SPR_IMAGE,x
    cmp spr_cache_img,x
    bne @need_upload
    lda v_flg
    cmp spr_cache_flg,x
    beq @write_attr

@need_upload:
    lda IM_SPR_IMAGE,x
    sta spr_cache_img,x
    lda v_flg
    sta spr_cache_flg,x
    jsr upload_sprite_slot

@write_attr:
    ldx v_spr
    ; Compute signed 10-bit X = (x_lo | (x_msb ? 256 : 0)) - 24
    lda #0
    sta v_xhi
    lda v_tmp3
    and IM_SPR_X_MSB
    beq :+
    lda #1
    sta v_xhi
:   lda IM_SPR_X_LO,x
    sec
    sbc #24
    sta v_xlo
    lda v_xhi
    sbc #0
    sta v_xhi

    ; Compute signed 10-bit Y = y - 50
    lda IM_SPR_Y,x
    sec
    sbc #50
    sta v_ylo
    lda #0
    sbc #0
    sta v_yhi

    ; Write 8 attribute bytes to $1FC00 + s*8
    txa
    asl a
    asl a
    asl a
    sta VERA_ADDR_L
    lda #$FC
    sta VERA_ADDR_M
    lda #$11                ; Bank 1, inc +1
    sta VERA_ADDR_H

    lda spr_addr_lo,x
    sta VERA_DATA0
    lda spr_addr_hi,x       ; includes $80 for 4bpp
    sta VERA_DATA0
    lda v_xlo
    sta VERA_DATA0
    lda v_xhi
    sta VERA_DATA0
    lda v_ylo
    sta VERA_DATA0
    lda v_yhi
    sta VERA_DATA0
    lda #$0C                ; Z-depth = 3 (in front of L0)
    sta VERA_DATA0
    ; Size bits from expand_x (bit1) and expand_y (bit2) + pal offset (8 + s)
    lda #$A0                ; 32x32 default
    bit v_flg
    ; bit 1 = expand_x -> +$10 (width 64)
    lda v_flg
    and #$02
    beq :+
    lda #$B0
    bra @chk_ey
:   lda #$A0
@chk_ey:
    sta v_tmp0
    lda v_flg
    and #$04
    beq :+
    lda v_tmp0
    ora #$40                ; height 64
    sta v_tmp0
:   txa
    ora #$08                ; palette offset 8 + s
    ora v_tmp0
    sta VERA_DATA0

@sp_next:
    inc v_spr
    lda v_spr
    cmp #8
    bcs :+
    jmp @sp_loop
:   rts

; =========================================================================
; upload_sprite_slot: convert C64 sprite ptr -> VERA 4bpp in slot v_spr
; =========================================================================
upload_sprite_slot:
    ldx v_spr
    lda IM_SPR_IMAGE,x
    sta v_tmp0

    ; Dragged 48x21 puzzle piece ($36 left / $37 right) packed from im_piece_work
    lda cur_drag_slot
    cmp #6
    bcs @normal_spr
    lda v_tmp0
    cmp #$36
    beq @pack_drag
    cmp #$37
    bne @normal_spr
@pack_drag:
    ldx cur_drag_slot
    lda #<im_piece_work
    clc
    adc drag_slot_lo,x
    sta v_src
    lda #>im_piece_work
    adc drag_slot_hi,x
    sta v_src+1
    lda v_tmp0
    cmp #$37
    bne @drag_start
    lda v_src
    clc
    adc #24
    sta v_src
    bcc @drag_start
    inc v_src+1
@drag_start:
    ldx #0                  ; spr_buf index (0..62)
@drag_tr:
    ldy #0                  ; py = 0..7
@drag_py:
    lda (v_src),y
    sta spr_buf,x
    inx
    tya
    clc
    adc #8
    tay
    lda (v_src),y
    sta spr_buf,x
    inx
    tya
    clc
    adc #8
    tay
    lda (v_src),y
    sta spr_buf,x
    inx
    cpx #63
    bcs @drag_done
    tya
    sec
    sbc #15
    tay
    cpy #8
    bcc @drag_py
    lda v_src
    clc
    adc #48
    sta v_src
    bcc @drag_tr
    inc v_src+1
    bra @drag_tr
@drag_done:
    jmp @render_spr

@normal_spr:
    ; Bank 3 if ptr < 128, Bank 4 if ptr >= 128
    lda #3
    bit v_tmp0
    bpl :+
    lda #4
:   sta RAM_BANK
    ; Source addr = $A000 + ((ptr & $7F) << 6)
    lda v_tmp0
    and #$7F
    stz v_src+1
    asl a
    rol v_src+1
    asl a
    rol v_src+1
    asl a
    rol v_src+1
    asl a
    rol v_src+1
    asl a
    rol v_src+1
    asl a
    rol v_src+1
    sta v_src
    lda v_src+1
    ora #$A0
    sta v_src+1

    ; Copy 63 bytes to spr_buf ($0600), applying horizontal bit-reversal if flip_x
    lda v_flg
    and #$08
    bne @copy_flipped
    ldy #62
@cp_norm:
    lda (v_src),y
    sta spr_buf,y
    dey
    bpl @cp_norm
    bra @render_spr

@copy_flipped:
    ldy #0
@cp_flip_row:
    ; row bytes y, y+1, y+2 -> reversed y+2, y+1, y via im_bitrev
    lda (v_src),y
    tax
    lda im_bitrev,x
    sta spr_buf+2,y
    iny
    lda (v_src),y
    tax
    lda im_bitrev,x
    sta spr_buf,y
    iny
    lda (v_src),y
    tax
    lda im_bitrev,x
    sta spr_buf-2,y
    iny
    cpy #63
    bcc @cp_flip_row

@render_spr:
    ; Set VERA destination to $09000 + v_spr * $0800
    ldx v_spr
    stz VERA_ADDR_L
    lda spr_vram_mid,x
    sta VERA_ADDR_M
    lda #$10                ; Bank 0, inc +1
    sta VERA_ADDR_H

    ; Render 21 source rows (each row emitted twice if expand_y)
    stz v_row
    stz v_cnt               ; byte offset into spr_buf (0, 3, 6, ..., 60)
@srow_loop:
    jsr emit_sprite_row
    lda v_flg
    and #$04                ; expand_y?
    beq @no_ey_dup
    jsr emit_sprite_row
@no_ey_dup:
    lda v_cnt
    clc
    adc #3
    sta v_cnt
    inc v_row
    lda v_row
    cmp #21
    bcc @srow_loop

    ; Pad remaining transparent rows to 32 (if !ey) or 64 (if ey)
    lda v_flg
    and #$04
    bne @pad64
    lda #(32 - 21)          ; 11 pad rows
    bra @do_pad
@pad64:
    lda #(64 - 42)          ; 22 pad rows
@do_pad:
    sta v_row
@pad_row:
    ldx #16                 ; 32px = 16 bytes
    lda v_flg
    and #$02
    beq :+
    ldx #32                 ; 64px = 32 bytes
:
@pad_z:
    stz VERA_DATA0
    dex
    bne @pad_z
    dec v_row
    bne @pad_row
    rts

; Emit one 3-byte row starting at spr_buf + v_cnt into VERA_DATA0
emit_sprite_row:
    lda v_flg
    and #$01                ; multicolor?
    bne @emit_mc
    lda v_flg
    and #$02                ; expand_x?
    bne @emit_hr_ex

    ; --- Hi-Res 1x (24px = 12 bytes + 4 pad bytes) ---
    ldy v_cnt
    ldx #3
@hr1_b:
    lda spr_buf,y
    sta v_xlo
    phx
    ldx #4
@hr1_p:
    lda #0
    asl v_xlo
    bcc :+
    lda #$20                ; pixel color 2 in high nibble
:   asl v_xlo
    bcc :+
    ora #$02                ; pixel color 2 in low nibble
:   sta VERA_DATA0
    dex
    bne @hr1_p
    plx
    iny
    dex
    bne @hr1_b
    stz VERA_DATA0
    stz VERA_DATA0
    stz VERA_DATA0
    stz VERA_DATA0
    rts

@emit_hr_ex:
    ; --- Hi-Res 2x X (48px = 24 bytes + 8 pad bytes) ---
    ldy v_cnt
    ldx #3
@hr2_b:
    lda spr_buf,y
    sta v_xlo
    phx
    ldx #8
@hr2_p:
    lda #0
    asl v_xlo
    bcc :+
    lda #$22                ; doubled pixel color 2
:   sta VERA_DATA0
    dex
    bne @hr2_p
    plx
    iny
    dex
    bne @hr2_b
    ldx #8
@hr2_pad:
    stz VERA_DATA0
    dex
    bne @hr2_pad
    rts

@emit_mc:
    lda v_flg
    and #$02
    bne @emit_mc_ex

    ; --- Multicolor 1x (24px = 12 bytes + 4 pad bytes) ---
    ldy v_cnt
    ldx #3
@mc1_b:
    lda spr_buf,y
    sta v_xlo
    phx
    ldx #4
@mc1_p:
    lda #0
    asl v_xlo
    rol a
    asl v_xlo
    rol a
    phx
    tax
    lda spr_mc_dbl,x
    sta VERA_DATA0
    plx
    dex
    bne @mc1_p
    plx
    iny
    dex
    bne @mc1_b
    stz VERA_DATA0
    stz VERA_DATA0
    stz VERA_DATA0
    stz VERA_DATA0
    rts

@emit_mc_ex:
    ; --- Multicolor 2x X (48px = 24 bytes + 8 pad bytes) ---
    ldy v_cnt
    ldx #3
@mc2_b:
    lda spr_buf,y
    sta v_xlo
    phx
    ldx #4
@mc2_p:
    lda #0
    asl v_xlo
    rol a
    asl v_xlo
    rol a
    phx
    tax
    lda spr_mc_dbl,x
    sta VERA_DATA0
    sta VERA_DATA0
    plx
    dex
    bne @mc2_p
    plx
    iny
    dex
    bne @mc2_b
    ldx #8
@mc2_pad:
    stz VERA_DATA0
    dex
    bne @mc2_pad
    rts

spr_mc_dbl:
    .byte $00, $11, $22, $33

spr_bit_tbl:
    .byte $01, $02, $04, $08, $10, $20, $40, $80

spr_vram_mid:
    .byte $90, $98, $A0, $A8, $B0, $B8, $C0, $C8

spr_addr_lo:
    .byte $80, $C0, $00, $40, $80, $C0, $00, $40

spr_addr_hi:
    .byte $04, $04, $05, $05, $05, $05, $06, $06

drag_slot_lo:
    .byte <0, <144, <288, <432, <576, <720
drag_slot_hi:
    .byte >0, >144, >288, >432, >576, >720
