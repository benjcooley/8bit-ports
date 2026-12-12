; Self-contained BASIC/RUN PRG bootstrap. Only startup uses this code.
; First relocate the bootstrap below $0800, then stage the compressed archive
; in banks 4 onward. Unpacking can now replace the loaded PRG safely.
; The final native game and its CPU/VERA data are identical to the split build.
.setcpu "65C02"
.include "packed_layout.inc"
.import __BOOTSTRAP_LOAD__, __BOOTSTRAP_RUN__, __BOOTSTRAP_SIZE__
.import __PACKED_LOAD__, __PACKED_SIZE__
.import x16_unpack_lz, x16_expand_graphics
.export x16_unpack_getbyte, x16_unpack_error, x16_unpack_begin

copy_source = $22
copy_target = $24
copy_left = $26
packed_source = $28
packed_bank = $2A
packed_left = $2B
saved_bank = $2D
block_kind = $22
output_pointer = $30
output_left = $32

.segment "LOADADDR"
    .word $0801
.segment "BASIC"
    .word basic_end, 2026
    .byte $9E,"2061",0
basic_end: .word 0
.segment "LOADER"
    sei
    cld
    ldx #$FF
    txs
    stz $01
    lda #<__BOOTSTRAP_LOAD__
    sta copy_source
    lda #>__BOOTSTRAP_LOAD__
    sta copy_source+1
    lda #<__BOOTSTRAP_RUN__
    sta copy_target
    lda #>__BOOTSTRAP_RUN__
    sta copy_target+1
    lda #<__BOOTSTRAP_SIZE__
    sta copy_left
    lda #>__BOOTSTRAP_SIZE__
    sta copy_left+1
relocate:
    lda (copy_source)
    sta (copy_target)
    inc copy_source
    bne :+
    inc copy_source+1
:   inc copy_target
    bne :+
    inc copy_target+1
:   lda copy_left
    bne :+
    dec copy_left+1
:   dec copy_left
    lda copy_left
    ora copy_left+1
    bne relocate
    jmp x16_unpack_begin

.segment "BOOTSTRAP"
x16_unpack_begin:
    lda #<__PACKED_LOAD__
    sta copy_source
    lda #>__PACKED_LOAD__
    sta copy_source+1
    stz copy_target
    lda #$A0
    sta copy_target+1
    lda #<__PACKED_SIZE__
    sta copy_left
    sta packed_left
    lda #>__PACKED_SIZE__
    sta copy_left+1
    sta packed_left+1
    lda #4
    sta $00
    sta packed_bank
stage_archive:
    lda (copy_source)
    sta (copy_target)
    inc copy_source
    bne :+
    inc copy_source+1
:   inc copy_target
    bne :+
    inc copy_target+1
    lda copy_target+1
    cmp #$C0
    bne :+
    lda #$A0
    sta copy_target+1
    inc $00
:   lda copy_left
    bne :+
    dec copy_left+1
:   dec copy_left
    lda copy_left
    ora copy_left+1
    bne stage_archive
    stz packed_source
    lda #$A0
    sta packed_source+1

next_block:
    ; Each record: operation, destination bank, address16, decoded length16,
    ; then one LZ block. $FF ends the archive. Graphics/palette are expanded
    ; immediately, so the same bank3 staging area can serve both.
    jsr x16_unpack_getbyte
    cmp #$FF
    beq complete
    cmp #3
    bcc :+
    jmp x16_unpack_error
:
    sta block_kind
    jsr x16_unpack_getbyte
    sta $00
    jsr x16_unpack_getbyte
    sta output_pointer
    jsr x16_unpack_getbyte
    sta output_pointer+1
    jsr x16_unpack_getbyte
    sta output_left
    jsr x16_unpack_getbyte
    sta output_left+1
    jsr x16_unpack_lz
    lda block_kind
    beq next_block
    cmp #1
    bne palette
    jsr x16_expand_graphics
    bra next_block
palette:
    stz $9F25
    stz $9F20
    lda #$FA
    sta $9F21
    lda #$11
    sta $9F22
    stz copy_source
    lda #$A0
    sta copy_source+1
    ldx #2
    ldy #0
palette_page:
    lda (copy_source),y
    sta $9F23
    iny
    bne palette_page
    inc copy_source+1
    dex
    bne palette_page
    bra next_block
complete:
    lda packed_left
    ora packed_left+1
    bne x16_unpack_error
    lda #1
    sta $00
    jmp X16_PRELOADED_ENTRY

; Return one compressed byte, preserving X/Y and the output RAM bank.
; The entire archive is bounded; the decoder separately bounds every output
; run and backreference. No read crosses into a bank's ROM window.
x16_unpack_getbyte:
    lda packed_left
    ora packed_left+1
    beq x16_unpack_error
    lda packed_left
    bne :+
    dec packed_left+1
:   dec packed_left
    lda $00
    sta saved_bank
    lda packed_bank
    sta $00
    lda (packed_source)
    pha
    inc packed_source
    bne fetched
    inc packed_source+1
    lda packed_source+1
    cmp #$C0
    bne fetched
    lda #$A0
    sta packed_source+1
    inc packed_bank
fetched:
    lda saved_bank
    sta $00
    pla
    rts
x16_unpack_error:
    stz $9F25
    lda #2
    sta $9F2C                     ; red border, no partial game execution
    lda #1
    sta $9F29
    stz $9F3C
halt:
    bra halt
