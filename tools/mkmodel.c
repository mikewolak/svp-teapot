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

#define QW_BASE    0x6800u
#define RECIP_BASE 0x7000u
#define MODEL_BASE 0x7100u
#define MODEL_END  0x10000u        /* SSP program memory ends at word 0xFFFF */
#define IRAM_IMG   0x6C00u
#define IRAM_MAX   1024u

static int verbose;

static void help(void)
{
    printf("Usage: %s [OPTION]... -m MODEL.INC -e ADDR.INC -c PATCHES.H\n", cli_prog);
    printf("  or:  %s [OPTION]... -r IRAM.RAW -i IRAM.INC\n", cli_prog);
    printf("Generate the dither, reciprocal and patch tables of the SVP teapot\n");
    printf("cartridge with their address equates; or convert the raw IRAM program into an\n");
    printf("include file for the cartridge ROM.\n\n");
    printf("Table mode (all three required):\n");
    printf("  -m FILE        SSP ROM tables (QW, RECIP, PIDX, patch records), ssp16as source\n");
    printf("  -e FILE        equates of the table and IRAM image addresses, ssp16as source\n");
    printf("  -c FILE        68000 header: patch centroids\n\n");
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

#define NG    (TEAPOT_STEPS + 1)           /* grid points a patch side */
#define NPV   (NG * NG)                    /* vertices a patch */

static double grid[TEAPOT_NPATCH][NPV][3];
static int wid[TEAPOT_NPATCH][NPV];       /* welded vertex id */

struct quad { int p, v[4]; double n[3]; };
static struct quad quads[TEAPOT_NPATCH * TEAPOT_STEPS * TEAPOT_STEPS];
static int nquads;

/* patch orientation: patches sharing an edge must traverse it in opposite directions */
static void orient(int *flip, int *comp)
{
    int state[TEAPOT_NPATCH], queue[TEAPOT_NPATCH], qh = 0, qt = 0, a, b, i, k, j, l, conflicts = 0;
    for (a = 0; a < TEAPOT_NPATCH; a++) state[a] = -1;
    for (int s = 0; s < TEAPOT_NPATCH; s++) {
        if (state[s] >= 0) continue;
        state[s] = 0;
        queue[qt++] = s;
        while (qh < qt) {
            a = queue[qh++];
            comp[a] = s;
            for (i = 0; i < nquads; i++) {
                if (quads[i].p != a) continue;
                for (k = 0; k < 4; k++) {
                    int u0 = wid[a][quads[i].v[k]], u1 = wid[a][quads[i].v[(k + 1) & 3]];
                    if (u0 == u1) continue;
                    for (j = 0; j < nquads; j++) {
                        b = quads[j].p;
                        if (b == a) continue;
                        for (l = 0; l < 4; l++) {
                            int w0 = wid[b][quads[j].v[l]], w1 = wid[b][quads[j].v[(l + 1) & 3]];
                            int same = w0 == u0 && w1 == u1, opp = w0 == u1 && w1 == u0, want;
                            if (!same && !opp) continue;
                            want = same ? state[a] ^ 1 : state[a];
                            if (state[b] < 0) { state[b] = want; queue[qt++] = b; }
                            else if (state[b] != want) conflicts++;
                        }
                    }
                }
            }
        }
    }
    if (conflicts) cli_error(3, "the patches cannot be oriented consistently (%d conflicting edges)", conflicts);
    for (a = 0; a < TEAPOT_NPATCH; a++) flip[a] = state[a];
}

static void write_tables(const char *name, const char *hname)
{
    static uint16_t w[0x10000];
    double lo[3] = { 1e300, 1e300, 1e300 }, hi[3] = { -1e300, -1e300, -1e300 }, c[3], r2 = 0.0, s;
    int flip[TEAPOT_NPATCH], comp[TEAPOT_NPATCH], p, i, j, k, nv = 0;
    double cc[TEAPOT_NPATCH][3], cdiv[TEAPOT_NPATCH], cn[TEAPOT_NPATCH];
    unsigned nw = 0, pidx;
    uint16_t recip[256], qw[512];
    static const unsigned bayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
    FILE *f;

    /* grid points, centred on their bounding box and scaled to radius 1 */
    for (p = 0; p < TEAPOT_NPATCH; p++)
        for (j = 0; j < NG; j++)
            for (i = 0; i < NG; i++) {
                double *q = grid[p][j * NG + i];
                teapot_eval(p, (double)i / TEAPOT_STEPS, (double)j / TEAPOT_STEPS, q);
                for (k = 0; k < 3; k++) { if (q[k] < lo[k]) lo[k] = q[k]; if (q[k] > hi[k]) hi[k] = q[k]; }
            }
    for (k = 0; k < 3; k++) c[k] = 0.5 * (lo[k] + hi[k]);
    for (p = 0; p < TEAPOT_NPATCH; p++)
        for (i = 0; i < NPV; i++) {
            double d = 0.0;
            for (k = 0; k < 3; k++) { grid[p][i][k] -= c[k]; d += grid[p][i][k] * grid[p][i][k]; }
            if (d > r2) r2 = d;
        }
    s = 1.0 / sqrt(r2);
    for (p = 0; p < TEAPOT_NPATCH; p++)
        for (i = 0; i < NPV; i++)
            for (k = 0; k < 3; k++) grid[p][i][k] *= s;
    /* welded ids: positions equal after rounding to 1/65,536 */
    for (p = 0; p < TEAPOT_NPATCH; p++)
        for (i = 0; i < NPV; i++) {
            int found = -1;
            for (int q = 0; q <= p && found < 0; q++)
                for (j = 0; j < (q == p ? i : NPV) && found < 0; j++) {
                    int same = 1;
                    for (k = 0; k < 3; k++)
                        if (lround(grid[p][i][k] * 65536.0) != lround(grid[q][j][k] * 65536.0)) same = 0;
                    if (same) found = wid[q][j];
                }
            wid[p][i] = found >= 0 ? found : nv++;
        }
    /* quads (i, j), (i + 1, j), (i + 1, j + 1), (i, j + 1); normal (c - a) x (d - b); degenerate ones dropped */
    for (p = 0; p < TEAPOT_NPATCH; p++)
        for (j = 0; j < TEAPOT_STEPS; j++)
            for (i = 0; i < TEAPOT_STEPS; i++) {
                struct quad *q = &quads[nquads];
                double e0[3], e1[3], len;
                q->p = p;
                q->v[0] = j * NG + i; q->v[1] = j * NG + i + 1; q->v[2] = (j + 1) * NG + i + 1; q->v[3] = (j + 1) * NG + i;
                for (k = 0; k < 3; k++) {
                    e0[k] = grid[p][q->v[2]][k] - grid[p][q->v[0]][k];
                    e1[k] = grid[p][q->v[3]][k] - grid[p][q->v[1]][k];
                }
                q->n[0] = e0[1] * e1[2] - e0[2] * e1[1];
                q->n[1] = e0[2] * e1[0] - e0[0] * e1[2];
                q->n[2] = e0[0] * e1[1] - e0[1] * e1[0];
                len = sqrt(q->n[0] * q->n[0] + q->n[1] * q->n[1] + q->n[2] * q->n[2]);
                if (len < 1e-9) continue;
                for (k = 0; k < 3; k++) q->n[k] /= len;
                nquads++;
            }
    orient(flip, comp);
    /* outward, part by part (a part: patches joined by shared edges): the sum over its quads of n . (centroid - the
     * part's centroid) x area is positive (the divergence of x over a closed surface is 3 V) */
    for (p = 0; p < TEAPOT_NPATCH; p++) { cc[p][0] = cc[p][1] = cc[p][2] = 0.0; cdiv[p] = cn[p] = 0.0; }
    for (p = 0; p < TEAPOT_NPATCH; p++)
        for (i = 0; i < NPV; i++) { for (k = 0; k < 3; k++) cc[comp[p]][k] += grid[p][i][k]; cn[comp[p]] += 1.0; }
    for (p = 0; p < TEAPOT_NPATCH; p++) if (cn[p] > 0.0) for (k = 0; k < 3; k++) cc[p][k] /= cn[p];
    for (i = 0; i < nquads; i++) {
        struct quad *q = &quads[i];
        double cen[3] = { 0, 0, 0 }, sg = flip[q->p] ? -1.0 : 1.0, e0[3], e1[3], cr[3];
        for (k = 0; k < 3; k++) {
            for (j = 0; j < 4; j++) cen[k] += grid[q->p][q->v[j]][k] / 4.0;
            e0[k] = grid[q->p][q->v[2]][k] - grid[q->p][q->v[0]][k];
            e1[k] = grid[q->p][q->v[3]][k] - grid[q->p][q->v[1]][k];
        }
        cr[0] = e0[1] * e1[2] - e0[2] * e1[1]; cr[1] = e0[2] * e1[0] - e0[0] * e1[2]; cr[2] = e0[0] * e1[1] - e0[1] * e1[0];
        {
            const double *o = cc[comp[q->p]];
            cdiv[comp[q->p]] += sg * (cr[0] * (cen[0] - o[0]) + cr[1] * (cen[1] - o[1]) + cr[2] * (cen[2] - o[2]));
        }
    }
    for (i = 0; i < nquads; i++) {
        double sg = (flip[quads[i].p] ? -1.0 : 1.0) * (cdiv[comp[quads[i].p]] < 0.0 ? -1.0 : 1.0);
        for (k = 0; k < 3; k++) quads[i].n[k] *= sg;
    }

    /* ROM: QW, RECIP, PIDX, the patch records */
    for (j = 0; j < 4; j++)
        for (i = 0; i < 128; i++) {
            unsigned word = 0;
            for (k = 0; k < 4; k++) {
                unsigned g = ((unsigned)i + bayer[4 * j + k]) >> 4;
                word |= (g > 15u ? 15u : g) << (12u - 4u * (unsigned)k);
            }
            qw[128 * j + i] = (uint16_t)word;
        }
    recip[0] = 0;
    for (i = 1; i < 256; i++) recip[i] = (uint16_t)(i == 1 ? 32767 : lround(32768.0 / i));
    pidx = 0;
    nw = TEAPOT_NPATCH;
    for (p = 0; p < TEAPOT_NPATCH; p++) {
        int nq = 0, at;
        w[pidx + (unsigned)p] = (uint16_t)(MODEL_BASE + nw);
        w[nw++] = NPV;
        for (i = 0; i < NPV; i++)
            for (k = 0; k < 3; k++) w[nw++] = q14(grid[p][i][k]);
        at = (int)nw++;
        for (i = 0; i < nquads; i++) {
            if (quads[i].p != p) continue;
            for (k = 0; k < 3; k++) w[nw++] = q14(quads[i].n[k]);
            for (k = 0; k < 4; k++) w[nw++] = (uint16_t)quads[i].v[k];
            nq++;
        }
        w[at] = (uint16_t)nq;
    }
    if (MODEL_BASE + nw > MODEL_END) cli_error(3, "the model does not fit below word 0x%04X", (unsigned)MODEL_END);

    f = open_out(name);
    fprintf(f, "; model.inc -- generated by mkmodel (tools/mkmodel.c, tools/models.c, tools/teapot.h); do not edit.\n");
    fprintf(f, "; QW[128 r + v]: the 4 pixels of a word in dither row r for colour value v; RECIP[n] = min(32767,\n");
    fprintf(f, "; round(32768 / n)), RECIP[0] = 0; PIDX: the record address of each patch; records: NV, NV points (x, y, z,\n");
    fprintf(f, "; Q14), NQ, NQ quads (normal x, y, z Q14, vertex indices a, b, c, d).\n");
    fprintf(f, "        org 0x%04X\n", QW_BASE);
    dw_block(f, 512, qw);
    fprintf(f, "        org 0x%04X\n", RECIP_BASE);
    dw_block(f, 256, recip);
    fprintf(f, "        org 0x%04X\n", MODEL_BASE);
    dw_block(f, nw, w);
    close_out(f, name);

    f = open_out(hname);
    fprintf(f, "/* patches.h -- generated by mkmodel (tools/mkmodel.c); do not edit.  Centroids of the teapot's patches, Q14. */\n");
    fprintf(f, "#define NPATCH %d\nstatic const int16_t patch_centroid[NPATCH][3] = {\n", TEAPOT_NPATCH);
    for (p = 0; p < TEAPOT_NPATCH; p++) {
        double cen[3] = { 0, 0, 0 };
        for (i = 0; i < NPV; i++)
            for (k = 0; k < 3; k++) cen[k] += grid[p][i][k] / NPV;
        fprintf(f, "    { %d, %d, %d },\n", (int16_t)q14(cen[0]), (int16_t)q14(cen[1]), (int16_t)q14(cen[2]));
    }
    fprintf(f, "};\n");
    close_out(f, hname);
    printf("%s: %d patches, %d vertices a patch, %d quads, %u words at 0x%04X; %s written\n", name, TEAPOT_NPATCH, NPV,
           nquads, nw, (unsigned)MODEL_BASE, hname);
}

static void write_addr(const char *name)
{
    FILE *f = open_out(name);
    fprintf(f, "; addr.inc -- generated by mkmodel (tools/mkmodel.c); do not edit.\n");
    fprintf(f, "QW       equ 0x%04X\nRECIP    equ 0x%04X\nPIDX     equ 0x%04X\nIRAM_IMG equ 0x%04X\n", QW_BASE,
            RECIP_BASE, MODEL_BASE, IRAM_IMG);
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
    const char *mo = NULL, *e = NULL, *hc = NULL, *r = NULL, *i = NULL;
    int ch;
    cli_begin(argc, argv, "mkmodel", help, NULL);
    opterr = 0;
    while ((ch = getopt(argc, argv, ":m:e:c:r:i:vhV")) != -1) {
        switch (ch) {
        case 'm': mo = optarg; break;
        case 'e': e = optarg; break;
        case 'c': hc = optarg; break;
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
    if ((r || i) && (mo || e || hc)) cli_usage("options -r and -i are mutually exclusive with -m, -e and -c");
    if (r || i) {
        if (!r || !i) cli_usage("options -r and -i are required together");
        write_iram(r, i);
        return 0;
    }
    if (!mo || !e || !hc) cli_usage("options -m, -e and -c are required");
    write_tables(mo, hc);
    write_addr(e);
    return 0;
}
