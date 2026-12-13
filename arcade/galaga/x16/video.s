; Upright 224 x 288 cabinet. The VERA palette and patterns are installed
; once by the loader. Layer 1 covers the sprites, which cover layer 0.
.setcpu "65C02"
.import galaga_video, galaga_prompt, star_bank, star_scroll
.export video_init, video_sprites, video_tiles

addr_l  = $9f20
addr_m  = $9f21
addr_h  = $9f22
data0   = $9f23
data1   = $9f24
ctrl    = $9f25

; Temporary state, private to these non-interruptible transfers.
tiles   = $26
colors  = $28
column  = $2a
width   = $2b
high    = $2c
flags   = $2d

; The first byte is the display phase, followed by four 128-byte arrays.
codes   = galaga_prompt + 1 + 128
coords  = codes + 128
attrs   = coords + 128

.segment "RODATA"
.include "video.inc"
; VERA flip bits are in the opposite order to the upright arcade axes.
depth_flip: .byte 8, 10, 9, 11
dimensions: .byte $50, $50, $60, $a0

.segment "CODE"
.proc video_init
    stz ctrl
    lda #1
    sta $9f29                    ; layers hidden until first complete map
    lda #2
    sta ctrl
    lda #33                      ; x=132..503, y=2..479
    sta $9f29
    lda #126
    sta $9f2a
    lda #1
    sta $9f2b
    lda #240
    sta $9f2c
    stz ctrl
    lda #77                      ; 128/77 scaling in both dimensions
    sta $9f2a
    sta $9f2b
    stz $9f2c
    lda #$83                     ; 32 x 128 cells, 8-bit star graphics
    sta $9f2d
    lda #$80                     ; star patterns at $10000
    sta $9f2f
    stz $9f30
    stz $9f31
    lda #$41                     ; 32 x 64 cells, 2-bit foreground
    sta $9f34
    lda #$70                     ; screen at $0e000
    sta $9f35
    lda #$50                     ; character sets at $0a000
    sta $9f36
    stz $9f37
    stz $9f38
    stz $9f39
    stz $9f3a
    ; Hide all 128 VERA slots, including any left over from BASIC.
    lda #6
    sta addr_l
    lda #$fc
    sta addr_m
    lda #$41
    sta addr_h
    ldx #128
:   stz data0
    dex
    bne :-
    jsr video_sprites
    jsr video_tiles
    lda #$71
    sta $9f29
    rts
.endproc

.proc video_sprites
    stz ctrl
    ; Select one of four combined near/far banks at $14000..$1a000.
    lda star_bank
    asl
    asl
    asl
    asl
    adc #$a0                     ; bank 0..3 leaves carry clear
    sta $9f2e
    sec
    lda #<320
    sbc star_scroll
    sta $9f32
    lda #>320
    sbc star_scroll+1
    sta $9f33

    stz addr_l
    lda #$fc
    sta addr_m
    lda #$11
    sta addr_h
    ldx #126                     ; highest arcade slot wins an overlap
    ldy #64
scan:
    lda coords,x
    beq skip
    phy
    jsr publish
    ply
    dey
skip:
    dex
    dex
    bpl scan
    ; Only depth needs clearing on inactive records.
    cpy #0
    beq done
    lda addr_l
    ora #6
    sta addr_l
    lda #$41
    sta addr_h
:   stz data0
    dey
    bne :-
done:
    rts
.endproc

.proc publish
    lda attrs,x
    and #15
    sta flags
    lsr
    lsr
    tay
    lda dimensions,y
    sta width
    stz high
    cpy #2
    bcs wide
    ; A small sprite is 128 bytes, hence four 32-byte address units.
    lda codes,x
    and #127
    asl
    asl
    rol high
    bra address
wide:
    ; A 32-wide points label or blast occupies a 512-byte slot.
    lda codes,x
    and #127
    asl
    asl
    rol high
    asl
    rol high
    asl
    rol high
address:
    sta data0
    lda high
    sta data0
    lda coords,x
    sec
    sbc #17
    sta data0
    lda #0
    bcc negative
    ; A wide pose beyond x=224 wraps back to the left at x=256.
    cpy #2
    bcc positive
    lda coords,x
    cmp #242
    lda #0
    bcc positive
negative:
    lda #3
positive:
    sta data0
    sec
    lda coords+1,x
    sbc #40
    sta data0
    lda attrs+1,x
    sbc #0
    and #3
    sta data0
    lda flags
    and #3
    tay
    lda depth_flip,y
    sta data0
    lda codes+1,x
    and #15
    ora width
    sta data0
    rts
.endproc

; VERA writes two independent streams to interleaved tile and attribute
; bytes. Walk the interior columns upwards, then the four edge rows to
; the right. No transpose buffer or display RAM shadow is required.
.proc video_tiles
    stz ctrl
    lda #$78                     ; -64, one 32-cell row upwards
    jsr stride
    lda #<(galaga_video+$40)
    sta tiles
    sta colors
    lda #>(galaga_video+$40)
    sta tiles+1
    clc
    adc #4
    sta colors+1
    lda #$40+54                  ; last visible column at row 33
    sta column
interior:
    lda column
    ldx #$e8
    ldy #31
    jsr stripe
    clc
    lda tiles
    adc #32
    sta tiles
    sta colors
    bcc next
    inc tiles+1
    inc colors+1
next:
    dec column
    dec column
    lda column
    cmp #$40
    bcs interior
    lda #$20                     ; +2, one cell to the right
    jsr stride
    ; Rows 0,1 begin at offset $3c2. Rows 34,35 begin at $002.
    lda #<(galaga_video+$3c2)
    sta tiles
    sta colors
    lda #>(galaga_video+$3c2)
    sta tiles+1
    clc
    adc #4
    sta colors+1
    lda #0
    ldx #$e0
    jsr edge
    lda #<(galaga_video+2)
    sta tiles
    sta colors
    lda #>(galaga_video+2)
    sta tiles+1
    clc
    adc #4
    sta colors+1
    lda #$80
    ldx #$e8
edge:
    sta column
    phx
    ldy #27
    jsr stripe
    plx
    clc
    lda tiles
    adc #32
    sta tiles
    sta colors
    bcc :+
    inc tiles+1
    inc colors+1
:   lda column
    ora #$40
    ldy #27
stripe:
    sta addr_l
    stx addr_m
    inc ctrl
    inc a
    sta addr_l
    stx addr_m
    stz ctrl
cell:
    lda (colors),y
    and #63
    tax
    lda (tiles),y
    and #127
    ora tile_mask,x
    sta data0
    lda color_attribute,x
    sta data1
    dey
    bpl cell
    rts
stride:
    sta addr_h
    inc ctrl
    sta addr_h
    stz ctrl
    rts
.endproc
