; common.inc -- equates shared by the ROM part (cart/demo.s) and the IRAM part (cart/iram.s) of the SSP program of
; the SVP teapot cartridge.  Project svp-teapot, Mike Wolak, EPROM Foundry Inc.
; SPDX-License-Identifier: GPL-3.0-only
;
; RAM0: 0x00..0x01 (r3|00, r3|01) constants of the pixel loop; 0x10..0x24 variables; 0x30..0x37 the view (mailbox).
; RAM1: 0x00..0x02 (r7|00..r7|10) the model point being transformed.
K       equ 0x10        ; command from the 68000
BUFOFF  equ 0x11        ; (k & 1) * 64
ROWB    equ 0x12        ; clear: DRAM word offset of the row
J       equ 0x13        ; clear: row 0..159
PN      equ 0x14        ; points of the polyline left
NX      equ 0x15        ; transformed point, 9.7 pixels
NY      equ 0x16
PX      equ 0x17        ; previous point, 9.7 pixels
PY      equ 0x18
T       equ 0x19        ; scratch
T2      equ 0x1A
ADX     equ 0x1B        ; |dx|, |dy| in pixels
ADY     equ 0x1C
CNT     equ 0x1D        ; loader: words left - 1; line: pixels left - 1
SX      equ 0x1E        ; line step a pixel, 9.7
SY      equ 0x1F
XX      equ 0x20        ; line position, 9.7
YY      equ 0x21
PAT     equ 0x22        ; pixel word for the overwrite write
STREAM  equ 0x23        ; program-memory address read with ((r2))
MAT     equ 0x30        ; view: MXX, MXY, MXZ, OX, MYX, MYY, MYZ, OY
VIEW_W  equ 8

MODE_INC   equ 0x0818   ; PMC mode: DRAM (address bits 20..16 = 0x18), increment 1
MODE_OW    equ 0x0418   ; PMC mode: DRAM, no increment, overwrite (nibbles 0 are not written)
MBOX       equ 0x7000   ; mailbox, DRAM word 0x187000
MODE_IRAM  equ 0x081C   ; PMC mode: IRAM (address bits 20..16 = 0x1C), increment 1
IRAM_PM    equ 0x8000   ; IRAM word 0 as PM address 0x1C8000 (svpdoc.txt section 3)
PTAB       equ 0x03FC   ; IRAM: pixel words of positions 0..3, colour 15
