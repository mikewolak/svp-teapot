# SVP Teapot Cartridge for the Sega Mega Drive

A Sega Mega Drive cartridge program for the SVP (Samsung SSP1601 DSP). The Utah teapot turns in a 256 x 160 pixel window. The SSP transforms, culls, lights and fills the model; the 68000 sorts the patches and copies the frames to video RAM.

## 1 Requirements

| Item | Requirement |
|---|---|
| Console | Sega Mega Drive / Genesis, NTSC |
| Cartridge | an SVP cartridge, or the UMDKv2 SVP cartridge (header serial MK-1229 enables its SVP) |
| Build host | C99 compiler, ssp16as, m68k-elf GCC (section 6) |

## 2 Features

| Feature | Value |
|---|---|
| Model | Utah teapot, 32 bicubic Bezier patches of 4 x 4 quads, 512 quads |
| Window | 256 x 160 pixels, screen rows 32..191, 4 bits a pixel |
| Shading | flat, one directional light, grey levels 1..7 with a 4 x 4 ordered dither |
| Visibility | back-face culling on the SSP; patches drawn from the farthest to the nearest |
| Frame rate | 30 frames a second at most (the 20 KB frame is copied in two blank windows) |
| SSP time a frame | at most 458,121 cycles, 19.9 ms at 23.01 MHz (instruction-set simulator) |

## 3 General Description

### 3.1 SSP

At reset the SSP copies its program into the internal program RAM (IRAM) and runs it from there. For each command it reads the mailbox, clears the frame buffer and draws the patches in the order given.

| Step | Work |
|---|---|
| Vertices | 25 a patch: two 3-term products to window x (9.7 fixed point) and row |
| Culling | a quad with n . view < 0 is not drawn |
| Lighting | colour value v = 24 + 100 max(0, n . light), 24..124 |
| Fill | each quad as two triangles; one row span is one DRAM word a 4 pixels, written through PM4 in overwrite mode, so the masked end words keep their other pixels |

### 3.2 68000

For each frame the 68000 writes the view to the mailbox: the 2 x 3 projection, the light and view directions in model space, and the 32 patches sorted by the depth of their centroids. While the SSP draws the next frame into one buffer, the 68000 copies the other buffer by DMA from the SVP cell-arrange window at 0x390000.

### 3.3 Memory Map

| Space | Address | Content |
|---|---|---|
| SSP program memory | 0x0000-0x01E6 | IRAM program |
| SSP program memory | 0x03F8-0x03FF | IRAM span masks |
| SSP program memory | 0x0400 | ROM: start-up and IRAM loader |
| SSP program memory | 0x6800-0x69FF | ROM: QW, the pixel words of the 4 dither rows for colour values 0..127 |
| SSP program memory | 0x6C00-0x6FFF | ROM: IRAM image |
| SSP program memory | 0x7000-0x70FF | ROM: RECIP[n] = 32768 / n |
| SSP program memory | 0x7100-0x88BF | ROM: patch index and records (vertices Q14, quads: normal and 4 vertex indices) |
| SVP DRAM | 0x180000-0x184FFF (68000 0x300000) | frame area, rows 0..159 of 128 words; buffer 0 at word offset 0, buffer 1 at 64 |
| SVP DRAM | 0x187000-0x18702D (68000 0x30E000) | mailbox, 46 words |
| VRAM | 0x0000, 0x5000 | pattern sets of frame parity 0 and 1, 640 patterns each |
| VRAM | 0xC000, 0xE000 | plane A name tables by parity; plane B 0xA000 (blank) |
| VRAM | 0xC800, 0xCC00, 0xD000, 0xF000 | sprite table, H scroll table, 5 x 7 font, blank pattern |

## 4 Measured Results

| Platform | Figure | Value |
|---|---|---|
| ssp16sim | frames bit-exact against the reference model tref | 512 of 512 |
| ssp16sim | cycles a frame | at most 458,121, mean 443,738 |
| UMDKv2 SVP cartridge | frame buffers equal to tref | 3 of 4 reads; the fourth read met a buffer being drawn |
| UMDKv2 SVP cartridge | frame rate and SSP time on screen | untested for the shaded build |

## 5 Fixed-Point Arithmetic

| Quantity | Format |
|---|---|
| Model points and normals | Q14, model radius 1 = 16384 |
| Window x, edge x and steps | 9.7 pixels |
| Projection coefficient | row of the rotation x 88 x 256 (hi(2 v M) gives 9.7 pixels) |
| Dot products | sum of hi-word products in the 32-bit accumulator; n . l x 8192 |

## 6 Building

1. Build the assembler: `git clone https://github.com/mikewolak/ssp16as.git ../ssp16as && make -C ../ssp16as`.
2. `make SSP16AS=../ssp16as/ssp16as` builds the host tools and `gen/teapot.bin`.
3. `make check` compares ssp16sim with the reference model for the frames of `CHECK_FRAMES`.
4. `make shots CORE=/path/to/genesis_plus_gx_libretro.dylib` captures frames in Genesis Plus GX.
5. `make STEPS=n` sets the grid lines a patch side (default 4).

## 7 Host Tools

| Tool | Function |
|---|---|
| `mkmodel` | tessellates the teapot, orients the normals, writes the ROM tables, the patch centroids for the 68000 and the IRAM include |
| `mkrom` | pads the image and writes the ROM end and header checksum |
| `tref` | bit-exact reference model of the SSP program; writes mailboxes and pictures |
| `ssp16sim` | SSP1601 instruction-set simulator with IRAM, PM4 and overwrite mode |
| `lrshot` | headless libretro front end: screen, SVP DRAM and 68000 work RAM at chosen frames |

## 8 Provenance and Licences

| Component | Origin | Licence |
|---|---|---|
| `cart/`, `tools/` except `tools/include/` and `tools/teapot.h`, `Makefile` | Mike Wolak, EPROM Foundry Inc., project svp-teapot; the 68000 display framework, `ssp16sim.c`, `lrshot.c`, `mkrom.c` and `cli.c` from the author's SVP cartridge programs; `tools/models.c` mesh builder and teapot tessellation from the author's motifwire program | GPL-3.0 (`LICENSE`) |
| `tools/teapot.h` | Utah teapot data set, Martin Newell, University of Utah, 1975 | distributed without restriction |
| `tools/include/libretro.h` | The RetroArch team, libretro API | MIT (notice in the file) |
| svpdoc.txt (referenced) | Grazvydas Ignotas, in Genesis Plus GX `core/cart_hw/svp/` | as Genesis Plus GX |
