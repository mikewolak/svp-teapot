/*
 * main.c -- 68000 side of the SVP teapot cartridge.  Project svp-teapot, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Commands k = 2, 3, ... to the SSP through XST (0xA15000): one frame each.  Before command k the view of the scene
 * frame for k (cart/scene.c, 8 words) is written to the mailbox in the SVP DRAM (0x30E000); while the SSP renders
 * frame k + 1 into one buffer, the 68000 copies frame k from the other by DMA.
 *
 * Display: H32 (256 x 224).  Window 256 x 160 pixels at screen rows 32..191 (cells 0..31, 4..23) on plane A, palette
 * line 1; colour 0 shows the backdrop (palette line 0, colour 0, black).  Plane B shows the blank pattern everywhere.
 * VRAM: pattern sets of 640 patterns (20 KB) at 0x0000 (frame parity 0) and 0x5000 (parity 1); name tables (32 x 32)
 * 0xC000 / 0xE000 by parity, plane B 0xA000; sprite table 0xC800, H scroll table 0xCC00, font 0xD000, blank pattern
 * 0x780 (VRAM 0xF000).
 *
 * The SSP's frame buffers are linear rows of 128 DRAM words (svpdoc.txt "cell arrange 1"), buffer b at word offset
 * 64 b, two column groups of 128 pixels (32 words) each: read at 0x390000 + band * 0x2000 + (2 b + g) * 0x800, a
 * 32-row band of column group g gives 64 patterns, column-major in 4-pattern columns.  Chunk i = 2 band + g goes to
 * pattern 128 band + 64 g of the set: pattern = 128 (r >> 2) + 64 (c >> 4) + 4 (c & 15) + (r & 3) for window cell
 * row r, column c.  DMA from the SVP is one word late (svpdoc.txt section 4): the source is the intended address + 2;
 * the first word of each transfer is written again by the CPU, read through the same window.
 *
 * Pacing: a frame is shown for exactly `period` vertical blanks (2 at the start: 30 frames a second, the least).
 * Each frame period starts with the next command; in its first two blank windows the previous frame (20 KB, ten 2 KB
 * transfers, five a window) is copied, and the name table is switched after the second.  The blank window is
 * lengthened by the H-interrupt (crt0.s hint): when armed, the display is switched off after the last window line
 * (191), so lines 192..261 are blank.  For the first 120 frames the period stays 2.  After them, an answer after the
 * end of a period doubles the period (2, 4) and counts a late answer (the frame after a late one, which starts late,
 * makes no decision); 5 s of vertical blanks without a late answer halve it again.  The scene frame advances by
 * `period` a frame (the scene has one frame a vertical blank), so the teapot turns at a constant speed.
 *
 * Measurement: the time from each command to its answer in scan lines (now_lines); the largest of the last second is
 * shown as "SSP ddd L" (262 lines = one vertical blank period, 16.7 ms) with its scene frame as "AT dddd", the late
 * answers as "LATE ddd".
 *
 * Text: sprites from a 5 x 7 font in 21 patterns at VRAM 0xD000 (pattern 0x680), colour 1 of palette line 3, at most
 * 16 on a line (the H32 limit): "FPS dd.d" (8 sprites) at x 188..251, y 4; "SSP ddd L" at y 12; "LATE ddd" and
 * "AT dddd" at y 22.  Vertical blanks are counted by the V-interrupt (crt0.s vint); at each SSP answer the frame count
 * rises, and once at least one second of blanks (60 NTSC, 50 PAL: status bit 0) has passed, fps = rate * frames /
 * blanks, rounded to one decimal; the sprite table is rewritten while the beam is on
 * lines 48..149, below the text and outside the DMA windows.
 */
#include <stdint.h>
#include "scene.h"

#define VDP_DATA   (*(volatile uint16_t *)0xC00000)
#define VDP_CTRL   (*(volatile uint16_t *)0xC00004)
#define VDP_CTRL32 (*(volatile uint32_t *)0xC00004)
#define SVP_XST    (*(volatile uint16_t *)0xA15000)
#define SVP_STAT   (*(volatile uint16_t *)0xA15004)
#define SVP_MBOX   ((volatile uint16_t *)0x30E000)
#define SVP_CELL1  0x390000u
#define VCOUNT     (*(volatile uint8_t *)0xC00008)

#define NTA0 0xC000u
#define NTA1 0xE000u
#define NTB  0xA000u
#define SET_BYTES 0x5000u                   /* 640 patterns */
#define BLANK_PAT 0x780u
#define CHUNK_BYTES 0x800u                  /* one band of one column group: 64 patterns */
#define MIN_PERIOD 2u                       /* the copy of a frame takes two blank windows */
#define MAX_PERIOD 4u
#define WARM_FRAMES 120u                    /* frames without pacing decisions at the start */
#define RETRY_VBLANKS 300u                  /* 5 s at 60 Hz without a late answer: period halved */

static volatile uint32_t dma_cmd;           /* the DMA-starting command word is written from RAM */
volatile uint32_t vbl_total;               /* vertical blanks, counted by the V-interrupt (crt0.s vint) */
volatile uint16_t dma_armed, blank_flag;   /* crt0.s hint: display off after the last window line when armed */
volatile uint16_t fps_shown;                 /* last value shown: fps * 10 */
volatile uint16_t cam_k, cam_row;           /* frame being copied or shown: command, scene frame */
volatile uint16_t period, misses;           /* vertical blanks a frame; frames the SSP answered late */
volatile uint16_t ssp_lines_shown, ssp_lines_max;   /* worst command-to-answer time of the last second, in lines */
volatile uint16_t ssp_row_shown, ssp_row_max;       /* scene frame of that frame */

#define FONT_BASE 0xD000u
#define FONT_PAT  (FONT_BASE >> 5)
#define SAT       0xC800u
#define FPS_X     188u
#define FPS_Y     4u
#define SPR_ATTR  0xE000u                   /* priority, palette line 3 */
enum { G_DOT = 10, G_F, G_P, G_S, G_SP, G_M, G_A, G_N, G_D, G_E, G_L, G_T, NGLYPH };
static const uint8_t font5x7[NGLYPH][7] = {
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F},
    {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E}, {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E},
    {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}, {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}, {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10},
    {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}, {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, {0,0,0,0,0,0,0},
    {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}, {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, {0x11,0x11,0x19,0x15,0x13,0x11,0x11},
    {0x1E,0x11,0x11,0x11,0x11,0x11,0x1E}, {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, {0x10,0x10,0x10,0x10,0x10,0x10,0x1F},
    {0x1F,0x04,0x04,0x04,0x04,0x04,0x04} };

static void vdp_reg(unsigned r, unsigned v) { VDP_CTRL = (uint16_t)(0x8000u | (r << 8) | (v & 0xFFu)); }

static void vram_addr(uint32_t a) { VDP_CTRL32 = 0x40000000u | ((a & 0x3FFFu) << 16) | (a >> 14); }
static void cram_addr(uint32_t a) { VDP_CTRL32 = 0xC0000000u | ((a & 0x3FFFu) << 16) | (a >> 14); }

static void font_init(void)
{
    unsigned g, r;
    vram_addr(FONT_BASE);
    for (g = 0; g < NGLYPH; g++)
        for (r = 0; r < 8u; r++) {
            unsigned bits = r ? font5x7[g][r - 1u] : 0u, w0 = 0, w1 = 0, p;
            for (p = 1; p <= 5u; p++)                  /* pixel p shows font column p - 1; pixels 0, 6, 7 blank */
                if (bits & (0x10u >> (p - 1u))) {
                    if (p < 4u) w0 |= 1u << (12u - 4u * p); else w1 |= 1u << (12u - 4u * (p - 4u));
                }
            VDP_DATA = (uint16_t)w0;
            VDP_DATA = (uint16_t)w1;
        }
}

/* sprites first .. first + n - 1: glyphs g[] left to right from (x, y), 1 x 1 cell each, linked in order; the last
 * links to link_end */
static void text_sprites(unsigned first, unsigned n, unsigned x, unsigned y, const uint8_t *g, unsigned link_end)
{
    unsigned i;
    for (i = 0; i < n; i++) {
        vram_addr(SAT + 8u * (first + i));
        VDP_DATA = (uint16_t)(128u + y);
        VDP_DATA = (uint16_t)(i + 1u < n ? first + i + 1u : link_end);
        VDP_DATA = (uint16_t)(SPR_ATTR | (FONT_PAT + g[i]));
        VDP_DATA = (uint16_t)(128u + x + 8u * i);
    }
}

#define FPS_SPR 0u
#define SSP_SPR 8u                          /* "SSP ddd L" at x 8, y 28 */
#define LATE_SPR 17u                        /* "LATE ddd" at x 8, y 40 */
#define AT_SPR  25u                         /* "AT dddd" at x 8, y 52: scene frame of the worst frame */

static void fps_text(unsigned fps10)                /* "FPS dd.d", right-aligned, fixed width */
{
    uint8_t g[8];
    if (fps10 > 999u) fps10 = 999u;
    g[0] = G_F; g[1] = G_P; g[2] = G_S; g[3] = G_SP;
    g[4] = fps10 >= 100u ? (uint8_t)(fps10 / 100u) : G_SP;
    g[5] = (uint8_t)(fps10 / 10u % 10u); g[6] = G_DOT; g[7] = (uint8_t)(fps10 % 10u);
    text_sprites(FPS_SPR, 8u, FPS_X, FPS_Y, g, SSP_SPR);
    fps_shown = (uint16_t)fps10;
}

static void put3(uint8_t *g, unsigned v)            /* 3 digits, leading blanks */
{
    if (v > 999u) v = 999u;
    g[0] = v >= 100u ? (uint8_t)(v / 100u) : G_SP;
    g[1] = v >= 10u ? (uint8_t)(v / 10u % 10u) : G_SP;
    g[2] = (uint8_t)(v % 10u);
}

static void ssp_text(unsigned lines, unsigned late, unsigned row)   /* "SSP ddd L", "LATE ddd", "AT dddd" */
{
    uint8_t g[9];
    g[0] = G_S; g[1] = G_S; g[2] = G_P; g[3] = G_SP; put3(g + 4, lines); g[7] = G_SP; g[8] = G_L;
    text_sprites(SSP_SPR, 9u, 8u, 12u, g, LATE_SPR);
    g[0] = G_L; g[1] = G_A; g[2] = G_T; g[3] = G_E; g[4] = G_SP; put3(g + 5, late);
    text_sprites(LATE_SPR, 8u, 8u, 22u, g, AT_SPR);
    if (row > 9999u) row = 9999u;
    g[0] = G_A; g[1] = G_T; g[2] = G_SP;
    g[3] = row >= 1000u ? (uint8_t)(row / 1000u) : G_SP;
    g[4] = row >= 100u ? (uint8_t)(row / 100u % 10u) : G_SP;
    g[5] = row >= 10u ? (uint8_t)(row / 10u % 10u) : G_SP;
    g[6] = (uint8_t)(row % 10u);
    text_sprites(AT_SPR, 7u, 88u, 22u, g, 0u);
    ssp_lines_shown = (uint16_t)lines;
    ssp_row_shown = (uint16_t)row;
}

static void dma_svp_to_vram(uint32_t src, uint32_t dst, uint32_t bytes)
{
    uint32_t words = bytes >> 1, s = (src + 2u) >> 1;
    vdp_reg(0x13, words & 0xFFu);
    vdp_reg(0x14, (words >> 8) & 0xFFu);
    vdp_reg(0x15, s & 0xFFu);
    vdp_reg(0x16, (s >> 8) & 0xFFu);
    vdp_reg(0x17, (s >> 16) & 0x7Fu);
    dma_cmd = 0x40000080u | ((dst & 0x3FFFu) << 16) | (dst >> 14);
    VDP_CTRL32 = dma_cmd;
    vram_addr(dst);                         /* the first word again, by the CPU */
    VDP_DATA = *(volatile uint16_t *)src;
}

/* name table: the window (cells 8..23 x 8..19) shows the pattern set at base, palette line pal; elsewhere blank;
 * pal = 0: blank everywhere */
static void name_table(uint32_t nt, unsigned base, unsigned pal)
{
    unsigned row, col;
    vram_addr(nt);
    for (row = 0; row < 32u; row++)
        for (col = 0; col < 32u; col++) {
            unsigned p = BLANK_PAT;
            if (pal && row >= 4u && row < 24u) {
                unsigned r = row - 4u, c = col;
                p = (pal << 13) | (base + (r >> 2) * 128u + (c >> 4) * 64u + (c & 15u) * 4u + (r & 3u));
            }
            VDP_DATA = (uint16_t)p;
        }
}

static void svp_command(uint16_t k) { SVP_XST = k; }
static void svp_wait(void) { while (!(SVP_STAT & 1u)) ; }

/* Time in scan lines: 262 per vertical blank counted by crt0.s vint (line 224, V counter 0xE0) plus the lines since
 * that blank from the V counter (NTSC, 224 lines: 0x00-0xEA, then 0xE5-0xFF).  The values 0xE5-0xEA occur twice
 * (lines 229-234 and 256-261); they are taken as the second occurrence, an error of up to 6 lines. */
static uint32_t now_lines(void)
{
    uint32_t vb;
    unsigned v1, v2, off;
    do { v1 = VCOUNT; vb = vbl_total; v2 = VCOUNT; } while (v1 != v2);
    if (v1 < 0xE0u) off = v1 + 38u;
    else if (v1 < 0xE5u) off = v1 - 0xE0u;
    else off = v1 - 0xE5u + 11u;
    return vb * 262u + off;
}

/* SSP answer of the command issued at t_cmd: recorded at the first poll that sees it (0xA15004 bit 0, cleared by the
 * read).  The 68000 does not poll while a DMA transfer holds it (at most one 2 KB transfer, about 12 lines). */
static uint32_t t_cmd, t_ans;
static int answered;
static void poll_svp(void) { if (!answered && (SVP_STAT & 1u)) { answered = 1; t_ans = now_lines(); } }

static void mailbox(unsigned f)            /* trapezoids of scene frame f to the SVP DRAM */
{
    int16_t mb[MBOX_WORDS];
    unsigned i;
    scene_frame(f, mb);
    for (i = 0; i < MBOX_WORDS; i++) SVP_MBOX[i] = (uint16_t)mb[i];
}

/* The main program writes the VDP only with interrupts masked (the H-interrupt handler writes the control port). */
#define REG1_ON   0x74u                      /* display on, V-interrupt on, DMA on, mode 5 */

static void ints_off(void) { __asm__ volatile ("move.w #0x2700, %%sr" ::: "memory"); }
static void ints_on(void)  { __asm__ volatile ("move.w #0x2000, %%sr" ::: "memory"); }

int main(void)
{
    static const uint8_t regs[] = { 0x14, 0x34, NTA0 >> 10, 0x00, NTB >> 13, SAT >> 9, 0x00, 0x00, 0x00, 0x00,
                                    0x00, 0x00, 0x00, 0xCC00u >> 10, 0x00, 0x02, 0x00, 0x00, 0x00 };
    unsigned i, frames = 0, rate, fps_pending = 0, fps_val = 0, pidx, warm = 0, clean = 0, late, after_late = 0;
    uint32_t vbl_base;
    uint16_t k;
    (void)VDP_CTRL;
    ints_off();
    for (i = 0; i < sizeof regs; i++) vdp_reg(i, regs[i]);
    vdp_reg(1, 0x14);                       /* display off while VRAM is set up */
    vram_addr(0);
    for (i = 0; i < 0x8000u; i++) VDP_DATA = 0;
    cram_addr(0);
    for (i = 0; i < 64u; i++) VDP_DATA = scene_cram[i];
    font_init();
    fps_text(0);
    ssp_text(0, 0, 0);
    name_table(NTA0, 0u, 1u);
    name_table(NTA1, SET_BYTES >> 5, 1u);
    name_table(NTB, 0u, 0u);
    VDP_CTRL32 = 0x40000010u; VDP_DATA = 0; VDP_DATA = 0;   /* VSRAM 0 */
    rate = (VDP_CTRL & 1u) ? 50u : 60u;
    vdp_reg(1, REG1_ON);
    ints_on();

    /* commands 2, 3, ...: frames of the scene, scene frames 0, period, 2 period, ... */
    period = MIN_PERIOD;
    k = 2; pidx = 0;
    mailbox(pidx);
    svp_command(k);
    svp_wait();
    vbl_base = vbl_total;
    for (;;) {
        unsigned b = k & 1u, w, band, p = period;
        uint16_t kn = (uint16_t)(k == 0xFFFFu ? 2u : k + 1u);
        unsigned pn = pidx + p;
        uint32_t lines;
        if (pn >= NFRAMES) pn -= NFRAMES;
        cam_k = k; cam_row = (uint16_t)pidx;
        mailbox(pn);
        answered = 0;
        svp_command(kn);                     /* the SSP renders kn into the other buffer */
        t_cmd = now_lines();
        for (w = 0; w < p; w++) {
            blank_flag = 0; dma_armed = 1;
            while (!blank_flag) {           /* display off after line 191 (crt0.s hint) */
                poll_svp();
                if (fps_pending && VCOUNT >= 48u && VCOUNT < 150u) {   /* readout below its own lines, outside DMA */
                    ints_off();
                    fps_text(fps_val); ssp_text(ssp_lines_max, misses, ssp_row_max); ssp_lines_max = 0; fps_pending = 0;
                    ints_on();
                }
            }
            ints_off();
            dma_armed = 0;
            if (w < 2u) {                    /* frame k to VRAM in two blank windows, shown after the second */
                for (band = 5u * w; band < 5u * w + 5u; band++) {
                    dma_svp_to_vram(SVP_CELL1 + (band >> 1) * 0x2000u + (2u * b + (band & 1u)) * CHUNK_BYTES,
                                    b * SET_BYTES + band * CHUNK_BYTES, CHUNK_BYTES);
                    poll_svp();
                }
                if (w == 1u) vdp_reg(2, (b ? NTA1 : NTA0) >> 10);
            }
            vdp_reg(1, REG1_ON);
            ints_on();
        }
        poll_svp();
        late = !answered;
        while (!answered) poll_svp();
        lines = t_ans - t_cmd;
        if (lines > ssp_lines_max) { ssp_lines_max = (uint16_t)(lines > 999u ? 999u : lines); ssp_row_max = (uint16_t)pn; }
        if (warm < WARM_FRAMES) warm++;      /* first frames: no pacing decision */
        else if (after_late) after_late = 0; /* the frame after a late one starts late: no decision */
        else if (late) {                     /* answered after the period: double it */
            misses++;
            after_late = 1;
            if (period < MAX_PERIOD) period = (uint16_t)(period * 2u);
            clean = 0;
        } else {
            clean += p;
            if (period > MIN_PERIOD && clean >= RETRY_VBLANKS) {   /* no late answer for 5 s: try the shorter period */
                period = (uint16_t)(period / 2u);
                clean = 0;
            }
        }
        frames++;
        if (vbl_total - vbl_base >= rate) {
            uint32_t el = vbl_total - vbl_base;
            fps_val = (unsigned)((frames * rate * 10u + el / 2u) / el); fps_pending = 1;
            frames = 0; vbl_base = vbl_total;
        }
        k = kn; pidx = pn;
    }
}
