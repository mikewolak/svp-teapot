; iram.s -- the part of the SSP program of the SVP teapot cartridge that executes from the SSP's internal program RAM
; (IRAM, program words 0x0000-0x03FF).  Project svp-teapot, Mike Wolak, EPROM Foundry Inc.
; SPDX-License-Identifier: GPL-3.0-only
;
; Assembled on its own at word 0 (gen/iram.raw); the image is stored in the cartridge ROM at word IRAM_IMG
; (gen/iram.inc) and copied to IRAM by the start-up code of cart/demo.s through PM4 (PM address 0x1C8000, mode
; 0x081C; svpdoc.txt section 3), which then jumps to word 0.  Every instruction executed after start-up is here; the
; ROM is read only as data (the model stream through ((r2)), RECIP through "ld A, (A)").
;
; Command k (1..0xFFFF): one wireframe frame of 256 x 160 pixels into buffer k & 1: words 64 (k & 1) .. 64 (k & 1) +
; 63 of DRAM rows 0..159 (128 words each, from 0x180000), 4 bpp, left pixel in bits 15..12.  The view comes from the
; mailbox at DRAM word 0x187000: MXX, MXY, MXZ, OX, MYX, MYY, MYZ, OY.  A model point (x, y, z) (Q14, tools/mkmodel.c)
; goes to the window point
;   X = hi(2 x MXX + 2 y MXY + 2 z MXZ) + OX,  Y = hi(2 x MYX + 2 y MYY + 2 z MYZ) + OY   (9.7 pixels)
; with the sum taken in the 32-bit accumulator.  Each polyline segment from (X0, Y0) to (X1, Y1) is drawn as n + 1
; pixels, n = max(|(X1 >> 7) - (X0 >> 7)|, |(Y1 >> 7) - (Y0 >> 7)|): pixel i at ((X0 + i SX) >> 7, (Y0 + i SY) >> 7),
; SX = hi(2 (X1 - X0) RECIP[n]), SY likewise (9.7 a step).  A pixel is one PM4 write in overwrite mode (PMC mode
; 0x0418, svpdoc.txt 2.2.7): the word holds colour 15 at the pixel's position and 0 elsewhere, and nibbles 0 are not
; written, so the other pixels of the word stay.  The frame is cleared first.  Window points must lie in 0..255.99 x
; 0..159.99 (the 68000's view keeps the model inside).  Reference model: tools/tref.c.
;
; Handshake (svpdoc.txt 2.2.1, 2.2.4): the 68000 writes k to XST (0xA15000); PM0 bit 1 reports the write; the SSP
; executes command k and writes k back to XST, which sets bit 0 of 0xA15004.
;
; Instruction subset: the MiSTer SSP160x core's (conditions always, z, n; mod shr, shl, neg, abs).  ST stays 0.
; Multiplier: P = 2 X Y (signed); "ld A, P" loads all 32 bits; with Y = 0x0100 hi(P) = X >> 7.  Flags are set by ALU
; instructions only; loads keep them.
        .include "common.inc"
        .include "addr.inc"

        org 0x0000
; ---------------------------------------------------------------- command
wait_cmd:
        ld A, EXT0
        andi 0x02
        bra z=1, wait_cmd
        ld A, EXT3
        ld ram0[K], A
        andi 0x01
        mod always, shl
        mod always, shl
        mod always, shl
        mod always, shl
        mod always, shl
        mod always, shl
        ld ram0[BUFOFF], A
        ld ram0[ROWB], A
        ldi (r3|00), MODE_OW
        ldi (r3|01), PTAB
; mailbox: the view to RAM0 MAT..MAT+7
        ld -, AL
        ldi EXT6, MBOX
        ldi EXT6, MODE_INC
        ld -, EXT4
        ldi r0, MAT
        ld A, EXT4
        ld (r0+!), A
        ld A, EXT4
        ld (r0+!), A
        ld A, EXT4
        ld (r0+!), A
        ld A, EXT4
        ld (r0+!), A
        ld A, EXT4
        ld (r0+!), A
        ld A, EXT4
        ld (r0+!), A
        ld A, EXT4
        ld (r0+!), A
        ld A, EXT4
        ld (r0+!), A
; clear: 160 rows of 64 words
        ldi Y, 0x0000
        ldi A, 0x0000
        ld ram0[J], A
clr_row:
        ld A, ram0[ROWB]
        ld EXT6, A
        ldi EXT6, MODE_INC
        ld EXT4, -
        ldi r4, 0xF8
clr_w:
        ld EXT4, Y
        ld EXT4, Y
        ld EXT4, Y
        ld EXT4, Y
        ld EXT4, Y
        ld EXT4, Y
        ld EXT4, Y
        ld EXT4, Y
        ld -, (r4+!)            ; 8 groups of 8: r4 = 0xF8..0xFF, then 0x00
        ld A, r4
        subi 0xF8
        bra n=0, clr_w
        ld A, ram0[ROWB]
        addi 0x80
        ld ram0[ROWB], A
        ld A, ram0[J]
        addi 0x01
        ld ram0[J], A
        subi 0xA0
        bra n=1, clr_row

; ---------------------------------------------------------------- model: polylines from ROM word MODEL
        ldi A, MODEL
        ld ram0[STREAM], A
        ldi r2, STREAM
poly:
        ld A, ((r2))            ; point count
        subi 0x01
        bra n=1, done           ; count 0: end of the model
        ld ram0[PN], A          ; points after the first
        call always, xform
        ld A, ram0[NX]
        ld ram0[PX], A
        ld A, ram0[NY]
        ld ram0[PY], A
seg:
        ld A, ram0[PN]
        subi 0x01
        bra n=1, poly
        ld ram0[PN], A
        call always, xform
        call always, line
        ld A, ram0[NX]
        ld ram0[PX], A
        ld A, ram0[NY]
        ld ram0[PY], A
        bra always, seg
done:
        ld A, ram0[K]
        ld EXT3, A
        bra always, wait_cmd

; ---------------------------------------------------------------- xform: the next model point to NX, NY
xform:
        ld A, ((r2))
        ld (r7|00), A
        ld A, ((r2))
        ld (r7|01), A
        ld A, ((r2))
        ld (r7|10), A
        ldi r1, MAT
        ld X, (r7|00)
        ld Y, (r1+!)
        ld A, P
        ld X, (r7|01)
        ld Y, (r1+!)
        add A, P
        ld X, (r7|10)
        ld Y, (r1+!)
        add A, P
        add A, (r1+!)
        ld ram0[NX], A
        ld X, (r7|00)
        ld Y, (r1+!)
        ld A, P
        ld X, (r7|01)
        ld Y, (r1+!)
        add A, P
        ld X, (r7|10)
        ld Y, (r1+!)
        add A, P
        add A, (r1+!)
        ld ram0[NY], A
        ret

; ---------------------------------------------------------------- line: (PX, PY) to (NX, NY)
line:
        ldi Y, 0x0100
        ld A, ram0[NX]          ; ADX = |(NX >> 7) - (PX >> 7)|
        ld X, A
        ld A, P
        ld ram0[T], A
        ld A, ram0[PX]
        ld X, A
        ld A, P
        ld ram0[T2], A
        ld A, ram0[T]
        sub A, ram0[T2]
        andi A, 0xFFFF          ; low word 0, so abs acts on the high word alone
        mod always, abs
        ld ram0[ADX], A
        ld A, ram0[NY]          ; ADY
        ld X, A
        ld A, P
        ld ram0[T], A
        ld A, ram0[PY]
        ld X, A
        ld A, P
        ld ram0[T2], A
        ld A, ram0[T]
        sub A, ram0[T2]
        andi A, 0xFFFF
        mod always, abs
        ld ram0[ADY], A
        ld A, ram0[ADX]         ; n = max(ADX, ADY)
        sub A, ram0[ADY]
        bra n=1, ln_y
        ld A, ram0[ADX]
        bra always, ln_n
ln_y:
        ld A, ram0[ADY]
ln_n:
        ld ram0[CNT], A
        addi A, RECIP
        ld A, (A)
        ld Y, A                 ; Y = RECIP[n]
        ld A, ram0[NX]
        sub A, ram0[PX]
        ld X, A
        ld A, P
        ld ram0[SX], A
        ld A, ram0[NY]
        sub A, ram0[PY]
        ld X, A
        ld A, P
        ld ram0[SY], A
        ld A, ram0[PX]
        ld ram0[XX], A
        ld A, ram0[PY]
        ld ram0[YY], A
        ldi Y, 0x0100
; pixel: word 128 (YY >> 7) + (XX >> 9) + BUFOFF, value PTAB[(XX >> 7) & 3]
pix:
        ld A, ram0[XX]
        ld X, A
        ld A, P                 ; XX >> 7
        ld ram0[T], A
        andi 0x03
        or A, (r3|01)
        ld A, (A)
        ld ram0[PAT], A
        ld A, ram0[YY]
        andi A, 0xFF80          ; 128 (YY >> 7)
        ld ram0[T2], A
        ld A, ram0[T]
        mod always, shr
        mod always, shr
        add A, ram0[T2]
        add A, ram0[BUFOFF]
        ld EXT6, A
        ld EXT6, (r3|00)
        ld EXT4, -
        ld A, ram0[PAT]
        ld EXT4, A
        ld A, ram0[CNT]
        subi 0x01
        bra n=1, pix_end
        ld ram0[CNT], A
        ld A, ram0[XX]
        add A, ram0[SX]
        ld ram0[XX], A
        ld A, ram0[YY]
        add A, ram0[SY]
        ld ram0[YY], A
        bra always, pix
pix_end:
        ret

; pixel words of positions 0..3, colour 15
        org PTAB
        dw 0xF000, 0x0F00, 0x00F0, 0x000F
