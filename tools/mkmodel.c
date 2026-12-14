/*
 * mkmodel.c -- table generator of the SVP teapot cartridge.
 * Project svp-teapot, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Table mode writes two files:
 *   model.inc   SSP program-memory tables for cart/demo.s: RECIP (256 words at RECIP_BASE, RECIP[n] =
 *               min(32767, round(32768 / n)), RECIP[0] = 0), then the model at MODEL_BASE as polylines: a point count
 *               N (1..), N points of 3 words (x, y, z in Q14, model radius 1 = 16384), ..., and a count 0 at the end
 *   addr.inc    the equates RECIP, MODEL and IRAM_IMG
 * The model is the Utah teapot (tools/models.c, TEAPOT_STEPS grid lines a patch side), its edges chained into
 * polylines: each walk starts at a vertex with an odd number of unused edges when there is one and follows unused
 * edges until none is left at its end, so every edge is drawn once.
 * IRAM mode converts the raw assembly of cart/iram.s (big-endian words from program word 0) into iram.inc: the
 * equate IRAM_WORDS and the words as dw lines, at most 1024 (the IRAM size).
 */
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cli.h"
#include "wire.h"
#include "meshbuild.h"

#define RECIP_BASE 0x7000u
#define MODEL_BASE 0x7100u
#define MODEL_END  0x10000u        /* SSP program memory ends at word 0xFFFF */
#define IRAM_IMG   0x6C00u
#define IRAM_MAX   1024u

static int verbose;

static void help(void)
{
    printf("Usage: %s [OPTION]... -m MODEL.INC -e ADDR.INC\n", cli_prog);
    printf("  or:  %s [OPTION]... -r IRAM.RAW -i IRAM.INC\n", cli_prog);
    printf("Generate the reciprocal table and the teapot polylines of the SVP teapot\n");
    printf("cartridge with their address equates; or convert the raw IRAM program into an\n");
    printf("include file for the cartridge ROM.\n\n");
    printf("Table mode (both required):\n");
    printf("  -m FILE        SSP ROM tables (RECIP, model), ssp16as source\n");
    printf("  -e FILE        equates of the table and IRAM image addresses, ssp16as source\n\n");
    printf("IRAM mode (both required):\n");
    printf("  -r FILE        raw IRAM program (ssp16as -f raw, from word 0)\n");
    printf("  -i FILE        IRAM image as IRAM_WORDS and dw lines, ssp16as source\n\n");
    printf("Messages:\n");
    printf("  -v             print each step on standard error\n");
    printf("  -h, --help     display this help and exit\n");
    printf("  -V, --version  output version information and exit\n\n");
    printf("Standard output receives one result line; diagnostics go to standard error.\n\n");
    printf("Exit status:\n");
    printf("  0  success\n  1  invalid command line\n  2  a file cannot be read or written\n");
    printf("  3  the IRAM program is larger than 1024 words, or the model does not fit\n");
    printf("  4  out of memory\n\n");
    printf("Report bugs to: mike@epromfoundry.com\n");
}

static FILE *open_out(const char *name)
{
    FILE *f = fopen(name, "w");
    if (!f) cli_error(2, "%s: %s", name, strerror(errno));
    if (verbose) fprintf(stderr, "%s: writing %s\n", cli_prog, name);
    return f;
}

static void close_out(FILE *f, const char *name)
{
    if (ferror(f) || fclose(f)) cli_error(2, "%s: write error", name);
}

static void dw_block(FILE *f, unsigned n, const uint16_t *w)
{
    unsigned i;
    for (i = 0; i < n; i++)
        fprintf(f, "%s0x%04X%s", (i & 15) ? ", " : "        dw ", w[i], ((i & 15) == 15 || i + 1 == n) ? "\n" : "");
}

static uint16_t q14(double v)
{
    long q = lround(v * 16384.0);
    if (q > 16384) q = 16384;
    if (q < -16384) q = -16384;
    return (uint16_t)(int16_t)q;
}

static void write_tables(const char *name)
{
    struct mb b;
    struct wire_mesh m;
    uint16_t recip[256], *w;
    int *deg, *used, *adj, *aoff, i, k;
    unsigned nw = 0, cap, lines = 0, points = 0, left;
    FILE *f;

    mb_init(&b, 1);
    if (build_teapot(&b) || mb_finish(&b, &m, "teapot")) cli_error(4, "out of memory building the teapot");
    /* adjacency lists */
    deg = calloc((size_t)m.nv, sizeof *deg);
    aoff = calloc((size_t)m.nv + 1, sizeof *aoff);
    adj = malloc(2 * (size_t)m.ne * sizeof *adj);
    used = calloc((size_t)m.ne, sizeof *used);
    cap = (unsigned)(MODEL_END - MODEL_BASE);
    w = malloc(cap * sizeof *w);
    if (!deg || !aoff || !adj || !used || !w) cli_error(4, "out of memory");
    for (i = 0; i < m.ne; i++) { deg[m.e[2 * i]]++; deg[m.e[2 * i + 1]]++; }
    for (i = 0; i < m.nv; i++) aoff[i + 1] = aoff[i] + deg[i];
    {
        int *fill = calloc((size_t)m.nv, sizeof *fill);
        if (!fill) cli_error(4, "out of memory");
        for (i = 0; i < m.ne; i++)
            for (k = 0; k < 2; k++) {
                int v = m.e[2 * i + k];
                adj[aoff[v] + fill[v]++] = i;
            }
        free(fill);
    }
    /* walks: deg[] now counts the unused edges of each vertex */
    left = (unsigned)m.ne;
    while (left) {
        int v = -1, cnt_at;
        for (i = 0; i < m.nv && v < 0; i++) if (deg[i] & 1) v = i;
        for (i = 0; i < m.nv && v < 0; i++) if (deg[i]) v = i;
        if (nw + 4 > cap) cli_error(3, "the model does not fit below word 0x%04X", (unsigned)MODEL_END);
        cnt_at = (int)nw++;
        w[cnt_at] = 0;
        for (;;) {
            int e = -1;
            if (nw + 3 > cap) cli_error(3, "the model does not fit below word 0x%04X", (unsigned)MODEL_END);
            for (k = 0; k < 3; k++) w[nw++] = q14(m.v[3 * v + k]);
            w[cnt_at]++;
            points++;
            for (k = aoff[v]; k < aoff[v + 1] && e < 0; k++) if (!used[adj[k]]) e = adj[k];
            if (e < 0) break;
            used[e] = 1;
            deg[m.e[2 * e]]--;
            deg[m.e[2 * e + 1]]--;
            left--;
            v = m.e[2 * e] == v ? m.e[2 * e + 1] : m.e[2 * e];
        }
        lines++;
    }
    if (nw + 1 > cap) cli_error(3, "the model does not fit below word 0x%04X", (unsigned)MODEL_END);
    w[nw++] = 0;

    recip[0] = 0;
    for (i = 1; i < 256; i++) recip[i] = (uint16_t)(i == 1 ? 32767 : lround(32768.0 / i));
    f = open_out(name);
    fprintf(f, "; model.inc -- generated by mkmodel (tools/mkmodel.c, tools/models.c, tools/teapot.h); do not edit.\n");
    fprintf(f, "; RECIP[n] = min(32767, round(32768 / n)), RECIP[0] = 0.\n");
    fprintf(f, "        org 0x%04X\n", RECIP_BASE);
    dw_block(f, 256, recip);
    fprintf(f, "; Utah teapot, %d vertices, %d edges as %u polylines of %u points: count, then x, y, z (Q14).\n",
            m.nv, m.ne, lines, points);
    fprintf(f, "        org 0x%04X\n", MODEL_BASE);
    dw_block(f, nw, w);
    close_out(f, name);
    printf("%s: %d vertices, %d edges, %u polylines, %u points, %u words at 0x%04X\n", name, m.nv, m.ne, lines,
           points, nw, (unsigned)MODEL_BASE);
    free(deg); free(aoff); free(adj); free(used); free(w);
    wire_mesh_free(&m);
}

static void write_addr(const char *name)
{
    FILE *f = open_out(name);
    fprintf(f, "; addr.inc -- generated by mkmodel (tools/mkmodel.c); do not edit.\n");
    fprintf(f, "RECIP    equ 0x%04X\nMODEL    equ 0x%04X\nIRAM_IMG equ 0x%04X\n", RECIP_BASE, MODEL_BASE, IRAM_IMG);
    close_out(f, name);
}

static void write_iram(const char *raw, const char *name)
{
    static unsigned char b[2 * IRAM_MAX + 2];
    static uint16_t w[IRAM_MAX];
    size_t n, i;
    FILE *f = fopen(raw, "rb");
    if (!f) cli_error(2, "%s: %s", raw, strerror(errno));
    n = fread(b, 1, sizeof b, f);
    fclose(f);
    if (n > 2 * IRAM_MAX) cli_error(3, "%s: more than %u words", raw, (unsigned)IRAM_MAX);
    if (n < 2 || (n & 1)) cli_error(2, "%s: not a raw word image", raw);
    n /= 2;
    for (i = 0; i < n; i++) w[i] = (uint16_t)(b[2 * i] << 8 | b[2 * i + 1]);
    f = open_out(name);
    fprintf(f, "; iram.inc -- generated by mkmodel (tools/mkmodel.c) from the raw assembly of cart/iram.s; do not edit.\n");
    fprintf(f, "IRAM_WORDS equ %u\n", (unsigned)n);
    dw_block(f, (unsigned)n, w);
    close_out(f, name);
    printf("%s: %u of %u IRAM words\n", name, (unsigned)n, (unsigned)IRAM_MAX);
}

int main(int argc, char **argv)
{
    const char *mo = NULL, *e = NULL, *r = NULL, *i = NULL;
    int ch;
    cli_begin(argc, argv, "mkmodel", help, NULL);
    opterr = 0;
    while ((ch = getopt(argc, argv, ":m:e:r:i:vhV")) != -1) {
        switch (ch) {
        case 'm': mo = optarg; break;
        case 'e': e = optarg; break;
        case 'r': r = optarg; break;
        case 'i': i = optarg; break;
        case 'v': verbose = 1; break;
        case 'h': cli_help(); break;
        case 'V': cli_version(); break;
        case ':': cli_bad_option(optopt, 1); break;
        default: cli_bad_option(optopt, 0); break;
        }
    }
    if (optind < argc) cli_usage("extra operand '%s'", argv[optind]);
    if ((r || i) && (mo || e)) cli_usage("options -r and -i are mutually exclusive with -m and -e");
    if (r || i) {
        if (!r || !i) cli_usage("options -r and -i are required together");
        write_iram(r, i);
        return 0;
    }
    if (!mo || !e) cli_usage("options -m and -e are required");
    write_tables(mo);
    write_addr(e);
    return 0;
}
