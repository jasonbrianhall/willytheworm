; crt0.s - startup and NMI for the cc65 (C) NES port of Willy the Worm.
; Everything else is in willy.c. The NMI uploads what the C code prepared
; (sprites, status bar, queued tile writes, backdrop colour) and does the
; sprite-0 split that keeps the status bar still while the playfield scrolls.

.export   __STARTUP__ : absolute = 1
.export   _wait_nmi, _wait_frame
.exportzp _frame, _nmi_ready, _ppu_on, _split_on, _scroll_x, _pal_bg, _vq_len
.exportzp _status_buf
.export   _vq_hi, _vq_lo, _vq_t
.import   _main, copydata
.import   __STACK_START__, __STACKSIZE__
.importzp sp              ; "sp" works on every cc65 (newer ones also call it c_sp)

PPUCTRL   = $2000
PPUMASK   = $2001
PPUSTATUS = $2002
OAMADDR   = $2003
PPUSCROLL = $2005
PPUADDR   = $2006
PPUDATA   = $2007
OAMDMA    = $4014

.segment "HEADER"
  .byte "NES",$1A, 2, 1, $01, 0, 0,0,0,0,0,0,0,0   ; NROM-256, vertical mirroring

.segment "ZEROPAGE"
_frame:      .res 1
_nmi_ready:  .res 1
_ppu_on:     .res 1
_split_on:   .res 1
_scroll_x:   .res 1
_pal_bg:     .res 1
_vq_len:     .res 1
_status_buf: .res 64      ; two status rows, copied to $2020 each frame

.segment "BSS"
_vq_hi: .res 8
_vq_lo: .res 8
_vq_t:  .res 8

.segment "STARTUP"
Reset:
  sei
  cld
  ldx #$40
  stx $4017
  ldx #$FF
  txs
  inx
  stx PPUCTRL
  stx PPUMASK
  stx $4010
@vb1:
  bit PPUSTATUS
  bpl @vb1
  txa
@clr:
  sta $00,x
  sta $0100,x
  sta $0300,x
  sta $0400,x
  sta $0500,x
  sta $0600,x
  sta $0700,x
  inx
  bne @clr
  lda #$FF
@hide:
  sta $0200,x
  inx
  bne @hide
@vb2:
  bit PPUSTATUS
  bpl @vb2
  lda #<(__STACK_START__ + __STACKSIZE__)
  sta sp
  lda #>(__STACK_START__ + __STACKSIZE__)
  sta sp+1
  jsr copydata
  lda #$02
  sta _pal_bg
  lda #%10000000          ; NMI on
  sta PPUCTRL
  jmp _main

; void wait_nmi(void): hand this frame's data to the NMI and wait for it
_wait_nmi:
  lda #1
  sta _nmi_ready
: lda _nmi_ready
  bne :-
  rts

; void wait_frame(void): wait for the next NMI (also with rendering off)
_wait_frame:
  lda _frame
: cmp _frame
  beq :-
  rts

NMI:
  pha
  txa
  pha
  tya
  pha
  lda _ppu_on
  bne :+
  sta _nmi_ready          ; rendering off: nothing to upload
  jmp @noppu
: lda _nmi_ready
  beq @scroll             ; lag frame: just keep the scroll right
  lda #0
  sta OAMADDR
  lda #$02
  sta OAMDMA
  lda _split_on
  beq @nostatus
  bit PPUSTATUS
  lda #$20
  sta PPUADDR
  sta PPUADDR
  ldx #0
: lda _status_buf,x
  sta PPUDATA
  inx
  cpx #64
  bne :-
@nostatus:
  ldx #0
@q:
  cpx _vq_len
  beq @qdone
  lda _vq_hi,x
  sta PPUADDR
  lda _vq_lo,x
  sta PPUADDR
  lda _vq_t,x
  sta PPUDATA
  inx
  jmp @q
@qdone:
  lda #$3F
  sta PPUADDR
  lda #$00
  sta PPUADDR
  lda _pal_bg
  sta PPUDATA
  lda #0
  sta _vq_len
  sta _nmi_ready
@scroll:
  lda #%10000000
  sta PPUCTRL
  bit PPUSTATUS
  lda #0
  sta PPUSCROLL
  sta PPUSCROLL
  lda #%00011110
  sta PPUMASK
@noppu:
  inc _frame
  lda _ppu_on
  beq @out
  lda _split_on
  beq @out
@s0clr:                   ; wait for the end of vblank...
  bit PPUSTATUS
  bvs @s0clr
  ldx #0
  ldy #6
@s0set:                   ; ...then for sprite 0 on the separator line
  bit PPUSTATUS
  bvs @hit
  dex
  bne @s0set
  dey
  bne @s0set
  jmp @out
@hit:
  lda _scroll_x
  sta PPUSCROLL
  lda #0
  sta PPUSCROLL
@out:
  pla
  tay
  pla
  tax
  pla
IRQ:
  rti

.segment "VECTORS"
  .word NMI, Reset, IRQ

.segment "CHARS"
  .incbin "willy.chr.nes"
