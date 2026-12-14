/*
 * scene.h -- the view of the SVP teapot cartridge: the teapot turning about its vertical axis, seen from above at a
 * fixed tilt, as the 2 x 3 projection the SSP applies (cart/iram.s).  Compiled into the 68000 program (cart/main.c)
 * and into the reference model (tools/tref.c), with the same integer arithmetic on both.
 * Project svp-teapot, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#ifndef SCENE_H
#define SCENE_H

#include <stdint.h>

#define WIN_W       256            /* window, pixels */
#define WIN_H       160
#define MBOX_WORDS  46             /* view 8, light 3, view direction 3, patch order 32 */
#define NFRAMES     512            /* scene period in frames: one turn */

extern const int16_t scene_sin[256];   /* round(16384 sin(2 pi i / 256)), Q14 */
extern const uint16_t scene_cram[64];  /* CRAM image: line 0 backdrop black, line 1 entry 15 grey levels 1..7 (entries 1..8), line 3 text */

/* Mailbox of scene frame f (0..NFRAMES - 1). */
void scene_frame(unsigned f, int16_t mb[MBOX_WORDS]);

#endif
