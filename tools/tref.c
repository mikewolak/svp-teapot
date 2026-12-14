/*
 * tref.c -- bit-exact reference model of the SSP program of the SVP teapot cartridge (cart/iram.s), and the writer
 * of its mailbox (cart/scene.c, the 68000's view).
 * Project svp-teapot, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * The model follows cart/iram.s step for step: the model stream and RECIP are read from the cartridge image (SSP
 * program words, big-endian), sums in the 32-bit accumulator, 16-bit words modulo 2^16, x >> 7 as hi(2 x 0x0100),
 * PM4 writes in overwrite mode (nibbles 0 not written).
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cli.h"
#include "../cart/scene.h"

#define DRAM_WORDS 0x10000u
#define MBOX_BASE  0x7000u
#define FB_STRIDE  128u
#define RECIP_BASE 0x7000u
#define MODEL_BASE 0x7100u

static uint16_t dram[DRAM_WORDS], prog[0x10000];

static void help(void)
{
    printf("Usage: %s [OPTION]... IMAGE\n", cli_prog);
    printf("Write the mailbox of a scene frame into an SVP DRAM image, render a command\n");
    printf("from the mailbox as the SSP program of the cartridge IMAGE does, or write a\n");
    printf("frame buffer as a picture.\n\n");
    printf("Files:\n");
    printf("  -i FILE        load the 128 KB SVP DRAM image first (default all zero)\n");
    printf("  -o FILE        write the 128 KB SVP DRAM image at the end\n");
    printf("  -p FILE        write buffer B (option -b) as a 256 x 160 PPM picture\n\n");
    printf("Steps, in this order:\n");
    printf("  -w F           write the mailbox of scene frame F (0..%u)\n", (unsigned)NFRAMES - 1u);
    printf("  -k K           render command K (1..65535) into buffer K & 1\n");
    printf("  -b B           buffer of the picture, 0 or 1 (default 0)\n\n");
    printf("Messages:\n");
    printf("  -q             no result line\n");
    printf("  -h, --help     display this help and exit\n");
    printf("  -V, --version  output version information and exit\n\n");
    printf("Standard output receives one result line per step; diagnostics go to standard\n");
    printf("error.\n\n");
    printf("Exit status:\n");
    printf("  0  success\n  1  invalid command line\n  2  a file cannot be read or written\n");
    printf("  3  a window point outside 0..255 x 0..159\n\n");
    printf("Report bugs to: mike@epromfoundry.com\n");
}

static uint16_t hi(int32_t v) { return (uint16_t)((uint32_t)v >> 16); }
static uint16_t shr7(uint16_t x) { return hi((int32_t)(int16_t)x * 0x100 * 2); }

static void ow_write(uint16_t a, uint16_t d)
{
    unsigned s;
    for (s = 0; s < 16u; s += 4u)
        if (d & (0xFu << s)) dram[a] = (uint16_t)((dram[a] & ~(0xFu << s)) | (d & (0xFu << s)));
}

static unsigned render(unsigned k)
{
    int16_t m[MBOX_WORDS];
    uint16_t bufoff = (uint16_t)((k & 1u) << 6), stream = MODEL_BASE, nx, ny, px = 0, py = 0;
    unsigned i, j, pixels = 0;
    for (i = 0; i < MBOX_WORDS; i++) m[i] = (int16_t)dram[MBOX_BASE + i];
    for (j = 0; j < WIN_H; j++)
        for (i = 0; i < 64u; i++) dram[FB_STRIDE * j + bufoff + i] = 0;
    for (;;) {
        int16_t pn = (int16_t)(prog[stream++] - 1u);
        int first = 1;
        if (pn < 0) break;
        pn++;
        while (pn-- > 0) {
            int16_t v[3];
            uint32_t ax, ay;
            for (i = 0; i < 3u; i++) v[i] = (int16_t)prog[stream++];
            ax = (uint32_t)(2 * v[0] * m[0]) + (uint32_t)(2 * v[1] * m[1]) + (uint32_t)(2 * v[2] * m[2]) +
                 ((uint32_t)(uint16_t)m[3] << 16);
            ay = (uint32_t)(2 * v[0] * m[4]) + (uint32_t)(2 * v[1] * m[5]) + (uint32_t)(2 * v[2] * m[6]) +
                 ((uint32_t)(uint16_t)m[7] << 16);
            nx = (uint16_t)(ax >> 16);
            ny = (uint16_t)(ay >> 16);
            if (nx >= (unsigned)WIN_W * 128u || ny >= (unsigned)WIN_H * 128u)
                cli_error(3, "window point (0x%04X, 0x%04X) outside the window", (unsigned)nx, (unsigned)ny);
            if (!first) {
                int16_t adx = (int16_t)(shr7(nx) - shr7(px)), ady = (int16_t)(shr7(ny) - shr7(py)), n;
                uint16_t r, sx, sy, xx = px, yy = py;
                if (adx < 0) adx = (int16_t)-adx;
                if (ady < 0) ady = (int16_t)-ady;
                n = (int16_t)(adx - ady) < 0 ? ady : adx;
                r = prog[(uint16_t)(n + RECIP_BASE)];
                sx = hi((int32_t)(int16_t)(uint16_t)(nx - px) * (int16_t)r * 2);
                sy = hi((int32_t)(int16_t)(uint16_t)(ny - py) * (int16_t)r * 2);
                for (;;) {
                    uint16_t t = shr7(xx);
                    uint16_t a = (uint16_t)((yy & 0xFF80u) + (t >> 2) + bufoff);
                    ow_write(a, (uint16_t)(0xF000u >> (4u * (t & 3u))));
                    pixels++;
                    if (--n < 0) break;
                    xx = (uint16_t)(xx + sx);
                    yy = (uint16_t)(yy + sy);
                }
            }
            px = nx; py = ny; first = 0;
        }
    }
    return pixels;
}

static void load(const char *name, uint16_t *w, size_t words, int exact)
{
    static unsigned char raw[0x20000];
    size_t n, i;
    FILE *f = fopen(name, "rb");
    if (!f) cli_error(2, "%s: %s", name, strerror(errno));
    n = fread(raw, 1, 2 * words, f);
    fclose(f);
    if (exact && n != 2 * words) cli_error(2, "%s: not a 131072-byte DRAM image", name);
    for (i = 0; i < n / 2; i++) w[i] = (uint16_t)(raw[2 * i] << 8 | raw[2 * i + 1]);
}

static void save(const char *name)
{
    size_t i;
    FILE *f = fopen(name, "wb");
    if (!f) cli_error(2, "%s: %s", name, strerror(errno));
    for (i = 0; i < DRAM_WORDS; i++) { fputc(dram[i] >> 8, f); fputc(dram[i] & 0xFF, f); }
    if (ferror(f) || fclose(f)) cli_error(2, "%s: write error", name);
}

static void picture(const char *name, unsigned b)
{
    unsigned x, y;
    FILE *f = fopen(name, "wb");
    if (!f) cli_error(2, "%s: %s", name, strerror(errno));
    fprintf(f, "P6\n%d %d\n255\n", WIN_W, WIN_H);
    for (y = 0; y < (unsigned)WIN_H; y++)
        for (x = 0; x < (unsigned)WIN_W; x++) {
            unsigned i = (dram[FB_STRIDE * y + 64u * b + x / 4u] >> (12u - 4u * (x & 3u))) & 15u;
            uint16_t c = i ? scene_cram[16u + i] : scene_cram[0];
            fputc(((c >> 1) & 7) * 255 / 7, f);
            fputc(((c >> 5) & 7) * 255 / 7, f);
            fputc(((c >> 9) & 7) * 255 / 7, f);
        }
    if (ferror(f) || fclose(f)) cli_error(2, "%s: write error", name);
}

int main(int argc, char **argv)
{
    const char *in = NULL, *out = NULL, *ppm = NULL;
    long frame = -1, k = -1, b = 0;
    int c, quiet = 0;
    unsigned i;
    cli_begin(argc, argv, "tref", help, NULL);
    opterr = 0;
    while ((c = getopt(argc, argv, ":i:o:p:w:k:b:qhV")) != -1) {
        switch (c) {
        case 'i': in = optarg; break;
        case 'o': out = optarg; break;
        case 'p': ppm = optarg; break;
        case 'w': if (!cli_number(optarg, &frame) || frame < 0 || frame >= NFRAMES)
                      cli_usage("invalid scene frame '%s'", optarg);
                  break;
        case 'k': if (!cli_number(optarg, &k) || k < 1 || k > 0xFFFF) cli_usage("invalid command '%s'", optarg);
                  break;
        case 'b': if (!cli_number(optarg, &b) || b < 0 || b > 1) cli_usage("invalid buffer '%s'", optarg);
                  break;
        case 'q': quiet = 1; break;
        case 'h': cli_help(); break;
        case 'V': cli_version(); break;
        case ':': cli_bad_option(optopt, 1); break;
        default: cli_bad_option(optopt, 0); break;
        }
    }
    if (argc - optind < 1) cli_usage("missing operand");
    if (argc - optind > 1) cli_usage("extra operand '%s'", argv[optind + 1]);
    if (!out && !ppm) cli_usage("option -o or -p is required");
    load(argv[optind], prog, 0x10000, 0);
    if (in) load(in, dram, DRAM_WORDS, 1);
    if (frame >= 0) {
        int16_t mb[MBOX_WORDS];
        scene_frame((unsigned)frame, mb);
        for (i = 0; i < MBOX_WORDS; i++) dram[MBOX_BASE + i] = (uint16_t)mb[i];
        if (!quiet) printf("frame %ld: view written\n", frame);
    }
    if (k >= 0) {
        unsigned n = render((unsigned)k);
        if (!quiet) printf("command %ld: %u pixel writes\n", k, n);
    }
    if (out) save(out);
    if (ppm) picture(ppm, (unsigned)b);
    return 0;
}
