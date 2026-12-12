; Expand compact original graphics during the single-PRG bootstrap.
;
; Entry: IRQs disabled, D=0, RAM bank 3 selected. $A000-$AFFF holds the 256
; original tiles and $B000-$BFFF holds the 64 sprites, in row-major 2bpp order.
; Exit: VRAM $00000-$13FFF matches X16TILES.BIN + X16SPR.BIN payloads exactly.
; A/X/Y and boot-only ZP $60-$64 are scratch. RAM bank and source art survive.
; No fixed work RAM is used: the loader itself occupies $0400-$07FF.

.setcpu "65C02"
.export x16_expand_graphics

art_source = $60
art_pages = $62
art_variant = $63
art_pixels = $64

.segment "BOOTSTRAP"
x16_expand_graphics:
    stz $9f25                  ; address port 0, display control bank 0
    stz $9f20
    stz $9f21
    lda #$10                   ; VRAM address 0, byte increment 1
    sta $9f22
    stz art_source
    stz art_variant
next_variant:
    lda art_variant
    cmp #$40                   ; four tile variants, then six sprite variants
    lda #$a0
    bcc source_selected
    lda #$b0
source_selected:
    sta art_source+1
    lda #16                    ; each pass reads 4 KiB and writes 8 KiB
    sta art_pages
    ldy #0
next_byte:
    lda (art_source),y
    sta art_pixels
    lsr
    lsr
    lsr
    lsr
    ora art_variant
    tax
    lda pair_lookup,x
    sta $9f23
    lda art_pixels
    and #15
    ora art_variant
    tax
    lda pair_lookup,x
    sta $9f23
    iny
    bne next_byte
    inc art_source+1
    dec art_pages
    bne next_byte
    lda art_variant
    clc
    adc #16
    sta art_variant
    cmp #$a0
    bne next_variant
    rts

; Each row maps one pair of 2bpp pixels to a VERA 4bpp byte. The high nibble
; selects the left pixel. Reusing each input for its palette/transparency
; variants avoids storing 80 KiB of repetitive expanded artwork in the PRG.
pair_lookup:
    ; Tiles: normal low/upper palette groups, then opaque black backgrounds.
    .byte $00,$01,$02,$03,$10,$11,$12,$13,$20,$21,$22,$23,$30,$31,$32,$33
    .byte $00,$05,$06,$07,$50,$55,$56,$57,$60,$65,$66,$67,$70,$75,$76,$77
    .byte $88,$81,$82,$83,$18,$11,$12,$13,$28,$21,$22,$23,$38,$31,$32,$33
    .byte $88,$85,$86,$87,$58,$55,$56,$57,$68,$65,$66,$67,$78,$75,$76,$77
    ; Sprites: normal groups, pixel 2 transparent, then pixel 3 transparent.
    .byte $00,$01,$02,$03,$10,$11,$12,$13,$20,$21,$22,$23,$30,$31,$32,$33
    .byte $00,$05,$06,$07,$50,$55,$56,$57,$60,$65,$66,$67,$70,$75,$76,$77
    .byte $00,$01,$00,$03,$10,$11,$10,$13,$00,$01,$00,$03,$30,$31,$30,$33
    .byte $00,$05,$00,$07,$50,$55,$50,$57,$00,$05,$00,$07,$70,$75,$70,$77
    .byte $00,$01,$02,$00,$10,$11,$12,$10,$20,$21,$22,$20,$00,$01,$02,$00
    .byte $00,$05,$06,$00,$50,$55,$56,$50,$60,$65,$66,$60,$00,$05,$06,$00
