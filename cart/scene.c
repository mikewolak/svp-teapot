/*
 * scene.c -- the view of the SVP teapot cartridge (cart/scene.h).
 * Project svp-teapot, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * The model (radius 1, y up) turns by a = f / 2 (256 a turn) about y, then tilts by TILT about x toward the viewer;
 * rows r0, r1, r2 of the rotation give screen x, up and the direction toward the viewer:
 *   r0 = (c, 0, s),  r1 = (st s, ct, -st c),  r2 = (-ct s, st, ct c)
 * the view is orthographic, x right and y down on the screen, 88 pixels to the model radius, centred at (128, 80) of the
 * 256 x 160 window.
 * With c = cos a, s = sin a, ct = cos TILT, st = sin TILT (Q14 table values) the rotated point's screen rows are
 *   x' = c x + s z,  y' = -(st s x + ct y - st c z)
 * and the SSP computes hi(2 v M) per term (cart/iram.s), so M = row x 88 x 256 (model Q14 to 9.7 pixels).  Every
 * product of two Q14 values is divided by 16384 with truncation toward zero, on the 68000 and on the host alike.
 * Mailbox words 8..10: the light direction in model space, Lm = LE0 r0 + LE1 r1 + LE2 r2 (LE fixed in eye space, from
 * the upper left front); 11..13: r2, the direction toward the viewer in model space; 14..45: the patches from the
 * farthest to the nearest by r2 . centroid (insertion sort, ties in patch order).
 */
#include "scene.h"
#include "patches.h"

#define K      (88 * 256)          /* 22528 */
#define TILT   24u                 /* 256 a turn: 33.75 degrees */
#define LE0    (-7373)             /* light in eye space, Q14: (-0.45, 0.65, 0.61) */
#define LE1    10650
#define LE2    9994

#define RGB(r, g, b) (uint16_t)((b) << 9 | (g) << 5 | (r) << 1)
#define GREY(k) RGB(k, k, k)
const uint16_t scene_cram[64] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, GREY(1), GREY(2), GREY(3), GREY(4), GREY(5), GREY(6), GREY(7), GREY(7), 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, RGB(7, 7, 7), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };

const int16_t scene_sin[256] = {
    0, 402, 804, 1205, 1606, 2006, 2404, 2801, 3196, 3590, 3981, 4370,
    4756, 5139, 5520, 5897, 6270, 6639, 7005, 7366, 7723, 8076, 8423, 8765,
    9102, 9434, 9760, 10080, 10394, 10702, 11003, 11297, 11585, 11866, 12140, 12406,
    12665, 12916, 13160, 13395, 13623, 13842, 14053, 14256, 14449, 14635, 14811, 14978,
    15137, 15286, 15426, 15557, 15679, 15791, 15893, 15986, 16069, 16143, 16207, 16261,
    16305, 16340, 16364, 16379, 16384, 16379, 16364, 16340, 16305, 16261, 16207, 16143,
    16069, 15986, 15893, 15791, 15679, 15557, 15426, 15286, 15137, 14978, 14811, 14635,
    14449, 14256, 14053, 13842, 13623, 13395, 13160, 12916, 12665, 12406, 12140, 11866,
    11585, 11297, 11003, 10702, 10394, 10080, 9760, 9434, 9102, 8765, 8423, 8076,
    7723, 7366, 7005, 6639, 6270, 5897, 5520, 5139, 4756, 4370, 3981, 3590,
    3196, 2801, 2404, 2006, 1606, 1205, 804, 402, 0, -402, -804, -1205,
    -1606, -2006, -2404, -2801, -3196, -3590, -3981, -4370, -4756, -5139, -5520, -5897,
    -6270, -6639, -7005, -7366, -7723, -8076, -8423, -8765, -9102, -9434, -9760, -10080,
    -10394, -10702, -11003, -11297, -11585, -11866, -12140, -12406, -12665, -12916, -13160, -13395,
    -13623, -13842, -14053, -14256, -14449, -14635, -14811, -14978, -15137, -15286, -15426, -15557,
    -15679, -15791, -15893, -15986, -16069, -16143, -16207, -16261, -16305, -16340, -16364, -16379,
    -16384, -16379, -16364, -16340, -16305, -16261, -16207, -16143, -16069, -15986, -15893, -15791,
    -15679, -15557, -15426, -15286, -15137, -14978, -14811, -14635, -14449, -14256, -14053, -13842,
    -13623, -13395, -13160, -12916, -12665, -12406, -12140, -11866, -11585, -11297, -11003, -10702,
    -10394, -10080, -9760, -9434, -9102, -8765, -8423, -8076, -7723, -7366, -7005, -6639,
    -6270, -5897, -5520, -5139, -4756, -4370, -3981, -3590, -3196, -2801, -2404, -2006,
    -1606, -1205, -804, -402
};

static int16_t qm(int32_t a, int32_t b) { return (int16_t)(a * b / 16384); }

void scene_frame(unsigned f, int16_t mb[MBOX_WORDS])
{
    unsigned a = (f >> 1) & 255u;
    int32_t c = scene_sin[(a + 64u) & 255u], s = scene_sin[a];
    int32_t ct = scene_sin[(TILT + 64u) & 255u], st = scene_sin[TILT];
    mb[0] = qm(c, K);
    mb[1] = 0;
    mb[2] = qm(s, K);
    mb[3] = 128 * 128;
    mb[4] = (int16_t)-qm(qm(st, s), K);
    mb[5] = (int16_t)-qm(ct, K);
    mb[6] = qm(qm(st, c), K);
    mb[7] = 80 * 128;
    {
        int32_t r0[3], r1[3], r2[3], depth[NPATCH];
        unsigned i, j, k;
        r0[0] = c; r0[1] = 0; r0[2] = s;
        r1[0] = qm(st, s); r1[1] = ct; r1[2] = -qm(st, c);
        r2[0] = -qm(ct, s); r2[1] = st; r2[2] = qm(ct, c);
        for (k = 0; k < 3u; k++) {
            mb[8u + k] = (int16_t)(qm(LE0, r0[k]) + qm(LE1, r1[k]) + qm(LE2, r2[k]));
            mb[11u + k] = (int16_t)r2[k];
        }
        for (i = 0; i < NPATCH; i++) {
            int32_t d = qm(r2[0], patch_centroid[i][0]) + qm(r2[1], patch_centroid[i][1]) + qm(r2[2], patch_centroid[i][2]);
            for (j = i; j > 0u && depth[j - 1u] > d; j--) { depth[j] = depth[j - 1u]; mb[14u + j] = mb[13u + j]; }
            depth[j] = d;
            mb[14u + j] = (int16_t)i;
        }
    }
}
