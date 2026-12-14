# SVP Teapot Cartridge for the Sega Mega Drive

**A flat-shaded Utah teapot drawn by the SVP's Samsung SSP1601 DSP. The SSP transforms, culls, lights and fills 512 quads a frame in a 256 x 160 window. The 68000 sorts the patches and copies the frames to video RAM.**

<p align="center"><img src="docs/img/fig1_teapot.png" width="768" alt="Flat-shaded Utah teapot, 256 x 160 pixels, from the SVP DRAM of a running cartridge"></p>
<p align="center"><sub><b>Figure 1.</b> Frame buffer 0 at scene frame 184. SVP DRAM read back over USB from a UMDKv2 SVP cartridge in a Mega Drive, enlarged 3 times without interpolation.</sub></p>

---

## 1 Features

| Item | Value |
|---|---|
| Model | Utah teapot, 32 bicubic Bezier patches |
| Tessellation | 4 x 4 quads a patch, 512 quads |
| Window | 256 x 160 pixels at screen rows 32 to 191 |
| Pixel format | 4 bits a pixel, grey levels 1 to 7 |
| Shading | Flat, one directional light |
| Dither | 4 x 4 ordered dither between grey levels |
| Visibility | Back-face culling and back-to-front patch order |
| Frame rate | 30 frames a second at most |
| SSP time a frame | 458,121 cycles at most, 19.9 ms at 23.01 MHz |
| SSP program | 487 words, all in the SSP's internal program RAM |

## 2 Requirements

| Item | Requirement |
|---|---|
| Console | Sega Mega Drive or Genesis, NTSC |
| Cartridge | An SVP cartridge, or the UMDKv2 SVP cartridge |
| Header serial | MK-1229. The UMDKv2 SVP cartridge enables its SVP for this serial |
| Build host | A C99 compiler, ssp16as and m68k-elf GCC (section 7) |

## 3 General Description

### 3.1 SSP

At reset the SSP copies its program from the ROM into its internal program RAM. It then runs only from that RAM. The ROM supplies data: the patch records and three tables.

For each command the SSP reads the mailbox and clears the frame buffer. It then draws the 32 patches in the order the mailbox gives.

| Step | Work |
|---|---|
| Vertices | Each of the 25 vertices of a patch becomes a window x and a window row |
| Culling | A quad whose normal points away from the viewer is not drawn |
| Lighting | The colour value of a quad is 24 + 100 max(0, n . l), from 24 to 124 |
| Dither | A table gives the 4 pixels of a word for each colour value and dither row |
| Fill | Each quad is filled as two triangles |
| Spans | One DRAM write covers 4 pixels of a row span |

The SSP writes each span through its PM4 port in overwrite mode. In this mode the DRAM keeps every 4-bit pixel that the written word holds as 0. The first and last word of a span are masked, so the pixels beside the span stay as they were.

Every edge starts at its top vertex and steps one row at a time. Two triangles that share an edge therefore place it at the same x on every row.

### 3.2 68000

For each frame the 68000 writes 46 words to the mailbox in the SVP DRAM.

| Words | Content |
|---|---|
| 0 to 7 | The 2 x 3 projection and the window offsets |
| 8 to 10 | The light direction in model space |
| 11 to 13 | The direction toward the viewer in model space |
| 14 to 45 | The 32 patches, sorted from the farthest to the nearest by the depth of their centroids |

The SSP draws the next frame into one buffer. Meanwhile the 68000 copies the other buffer to video RAM by DMA. The DMA reads the SVP's cell-arranged window at 0x390000, which delivers the pixels in pattern order.

One frame is 20 KB. The copy takes two vertical blank periods, so a frame is shown for two vertical blanks or more.

<p align="center"><img src="docs/img/fig2_angles.png" width="768" alt="The teapot at scene frames 0, 128, 256 and 384"></p>
<p align="center"><sub><b>Figure 2.</b> Scene frames 0, 128, 256 and 384. Pictures written by the reference model tref, which equals the SSP program bit for bit.</sub></p>

### 3.3 Memory Map

| Space | Address | Content |
|---|---|---|
| SSP program memory | 0x0000 to 0x01E6 | Program, in internal RAM |
| SSP program memory | 0x03F8 to 0x03FF | Span masks, in internal RAM |
| SSP program memory | 0x0400 | Start-up and loader, in ROM |
| SSP program memory | 0x6800 to 0x69FF | Dither table QW, in ROM |
| SSP program memory | 0x6C00 to 0x6FFF | Image of the program, in ROM |
| SSP program memory | 0x7000 to 0x70FF | Reciprocal table, RECIP[n] = 32768 / n, in ROM |
| SSP program memory | 0x7100 to 0x88BF | Patch index and patch records, in ROM |
| SVP DRAM | 0x180000 to 0x184FFF | Frame area, 160 rows of 128 words. 68000 address 0x300000 |
| SVP DRAM | 0x187000 to 0x18702D | Mailbox, 46 words. 68000 address 0x30E000 |
| VRAM | 0x0000 and 0x5000 | Pattern sets of the two frame buffers, 640 patterns each |
| VRAM | 0xA000 | Plane B name table, blank |
| VRAM | 0xC000 and 0xE000 | Plane A name tables of the two frame buffers |
| VRAM | 0xC800 | Sprite table |
| VRAM | 0xD000 | 5 x 7 font for the readout |

Buffer 0 starts at word offset 0 of each frame-area row. Buffer 1 starts at word offset 64.

## 4 Fixed-Point Arithmetic

| Quantity | Format |
|---|---|
| Model points and normals | Q14. The model radius of 1 is 16384 |
| Window x, edge x and edge steps | 9.7 fixed point, in pixels |
| Projection coefficients | Rotation row x 88 x 256 |
| Products | The SSP multiplier gives P = 2 X Y. A sum of products stays in the 32-bit accumulator |
| Window coordinate | The high word of the accumulator |

The projection maps the model radius to 88 pixels. The window centre is pixel (128, 80).

## 5 Measured Results

| Platform | Measurement | Value |
|---|---|---|
| ssp16sim | Frames equal to the reference model | 512 of 512 |
| ssp16sim | Cycles a frame | 458,121 at most, 443,738 mean |
| UMDKv2 SVP cartridge | Frame buffers equal to the reference model | 3 of 4 reads |
| UMDKv2 SVP cartridge | Frame rate shown on screen | Untested |

The read that did not match met a buffer while the SSP was drawing it.

## 6 Checks

1. `make check` runs ssp16sim on the cartridge image for each frame in `CHECK_FRAMES`.
2. For each frame, the reference model tref renders the same mailbox.
3. The two 128 KB DRAM images are compared word for word.
4. The summary goes to `gen/check.log`.

`make check CHECK_FRAMES="$(seq 0 511)"` checks all 512 frames of one turn.

## 7 Building

1. Build the assembler: `git clone https://github.com/mikewolak/ssp16as.git ../ssp16as && make -C ../ssp16as`.
2. Run `make SSP16AS=../ssp16as/ssp16as`. It builds the host tools and `gen/teapot.bin`.
3. Run `make check` for the checks of section 6.
4. Run `make shots CORE=/path/to/genesis_plus_gx_libretro.dylib` to capture frames in Genesis Plus GX.
5. Run `make STEPS=n` to set the grid lines of a patch side. The default is 4.
6. Run `make clean` to remove `gen/`.

| Tool | Origin | Needed for |
|---|---|---|
| ssp16as, SSP1601 assembler | Mike Wolak, EPROM Foundry Inc., <https://github.com/mikewolak/ssp16as>, MIT | Build and checks |
| m68k-elf-gcc and GNU Binutils | GNU project, GPL-3.0 with the GCC runtime exception | Build and checks |
| C99 compiler with libm | Any. Tested with Apple clang 21.0.0 | Host tools |
| Genesis Plus GX libretro core | Charles MacDonald and Eke-Eke, SVP emulation by Grazvydas Ignotas, non-commercial licence | `make shots` only |

## 8 Host Tools

| Tool | Function |
|---|---|
| `mkmodel` | Tessellates the teapot and orients its normals outward. Writes the ROM tables, the patch centroids for the 68000 and the program include |
| `mkrom` | Pads the image and writes the ROM end and the header checksum |
| `tref` | Bit-exact reference model of the SSP program. Writes mailboxes, DRAM images and pictures |
| `ssp16sim` | SSP1601 instruction-set simulator with internal RAM, PM4 and overwrite mode |
| `lrshot` | Headless libretro front end. Saves the screen, the SVP DRAM and the 68000 work RAM at chosen frames |

Each tool accepts `--help` and `--version`.

## 9 Provenance and Licences

| Component | Origin | Licence |
|---|---|---|
| `cart/`, `tools/`, `Makefile`, `docs/` | Mike Wolak, EPROM Foundry Inc., project svp-teapot | GPL-3.0 (`LICENSE`) |
| 68000 display code, `ssp16sim.c`, `lrshot.c`, `mkrom.c`, `cli.c` | Mike Wolak, EPROM Foundry Inc., earlier SVP cartridge programs | GPL-3.0 |
| `tools/models.c` mesh builder and teapot tessellation | Mike Wolak, EPROM Foundry Inc., motifwire program | GPL-3.0 |
| `tools/teapot.h` | Utah teapot data set, Martin Newell, University of Utah, 1975 | Distributed without restriction |
| `tools/include/libretro.h` | The RetroArch team, libretro API | MIT (notice in the file) |
| svpdoc.txt, referenced in comments | Grazvydas Ignotas, in Genesis Plus GX `core/cart_hw/svp/` | As Genesis Plus GX |
| Figure 1 | Cartridge DRAM read back with the UMDKv2 loader | GPL-3.0 (this repository) |
| Figure 2 | Pictures written by tref | GPL-3.0 (this repository) |
