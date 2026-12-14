/*
 * models.c -- the mesh builder and the Utah teapot model of the host tool mkmodel: vertices welded when their
 * positions are equal after rounding to 1/65,536 of a unit, each undirected edge kept once (open-addressing hash on
 * the index pair), zero-length edges dropped (the poles of the teapot's lid and bottom patches); the model centred
 * on its bounding box and scaled to radius 1, y up.  Project svp-teapot, Mike Wolak, EPROM Foundry Inc.  C99.
 */
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wire.h"
#include "meshbuild.h"
#include "teapot.h"

/* ------------------------------------------------------------------------------------------------ mesh builder */

static uint64_t mix64(uint64_t x)
{
	x ^= x >> 33;
	x *= 0xff51afd7ed558ccdULL;
	x ^= x >> 33;
	x *= 0xc4ceb9fe1a85ec53ULL;
	x ^= x >> 33;
	return x;
}

void mb_init(struct mb *b, int weld)
{
	memset(b, 0, sizeof(*b));
	b->weld = weld;
}

void mb_free(struct mb *b)
{
	free(b->v);
	free(b->q);
	free(b->e);
	free(b->vh);
	free(b->eh);
	memset(b, 0, sizeof(*b));
}

static unsigned vhash(const int64_t *q)
{
	return (unsigned)mix64((uint64_t)q[0] * 0x9E3779B97F4A7C15ULL ^ (uint64_t)q[1] * 0xC2B2AE3D27D4EB4FULL ^
			       (uint64_t)q[2]);
}

static int mb_vgrow(struct mb *b)
{
	if (b->nv < b->cv)
		return 0;
	int nc = b->cv ? 2 * b->cv : 1024;
	double *v = realloc(b->v, sizeof(double) * 3 * (size_t)nc);
	if (!v)
		return -1;
	b->v = v;
	if (b->weld) {
		int64_t *q = realloc(b->q, sizeof(int64_t) * 3 * (size_t)nc);
		if (!q)
			return -1;
		b->q = q;
		/* the hash holds at most half its slots */
		unsigned n = 1;
		while (n < 2u * (unsigned)nc)
			n <<= 1;
		int *vh = calloc(n, sizeof(int));
		if (!vh)
			return -1;
		for (int i = 0; i < b->nv; i++) {
			unsigned h = vhash(&b->q[3 * i]) & (n - 1);
			while (vh[h])
				h = (h + 1) & (n - 1);
			vh[h] = i + 1;
		}
		free(b->vh);
		b->vh = vh;
		b->vhn = n;
	}
	b->cv = nc;
	return 0;
}

/* the index of the vertex at (x, y, z): an existing one when welding and the rounded positions are equal */
int mb_vertex(struct mb *b, double x, double y, double z)
{
	int64_t q[3];
	unsigned h = 0;

	if (b->oom)
		return -1;
	if (b->weld) {
		q[0] = (int64_t)llround(x * 65536.0);
		q[1] = (int64_t)llround(y * 65536.0);
		q[2] = (int64_t)llround(z * 65536.0);
		if (b->vhn) {
			h = vhash(q) & (b->vhn - 1);
			while (b->vh[h]) {
				const int64_t *p = &b->q[3 * (b->vh[h] - 1)];
				if (p[0] == q[0] && p[1] == q[1] && p[2] == q[2])
					return b->vh[h] - 1;
				h = (h + 1) & (b->vhn - 1);
			}
		}
	}
	if (mb_vgrow(b)) {
		b->oom = 1;
		return -1;
	}
	int i = b->nv++;
	b->v[3 * i] = x;
	b->v[3 * i + 1] = y;
	b->v[3 * i + 2] = z;
	if (b->weld) {
		memcpy(&b->q[3 * i], q, sizeof(q));
		h = vhash(q) & (b->vhn - 1);
		while (b->vh[h])
			h = (h + 1) & (b->vhn - 1);
		b->vh[h] = i + 1;
	}
	return i;
}

static int mb_egrow(struct mb *b)
{
	if (b->ne < b->ce)
		return 0;
	int nc = b->ce ? 2 * b->ce : 2048;
	int *e = realloc(b->e, sizeof(int) * 2 * (size_t)nc);
	if (!e)
		return -1;
	b->e = e;
	unsigned n = 1;
	while (n < 2u * (unsigned)nc)
		n <<= 1;
	uint64_t *eh = calloc(n, sizeof(uint64_t));
	if (!eh)
		return -1;
	for (int i = 0; i < b->ne; i++) {
		uint64_t k = ((uint64_t)(uint32_t)b->e[2 * i] << 32 | (uint32_t)b->e[2 * i + 1]) + 1;
		unsigned h = (unsigned)mix64(k) & (n - 1);
		while (eh[h])
			h = (h + 1) & (n - 1);
		eh[h] = k;
	}
	free(b->eh);
	b->eh = eh;
	b->ehn = n;
	b->ce = nc;
	return 0;
}

/* the edge a-b once, whatever its direction; a == b and negative indices are ignored */
void mb_edge(struct mb *b, int a, int c)
{
	if (b->oom || a < 0 || c < 0 || a == c)
		return;
	if (a > c) {
		int t = a;
		a = c;
		c = t;
	}
	uint64_t k = ((uint64_t)(uint32_t)a << 32 | (uint32_t)c) + 1;
	if (b->ehn) {
		unsigned h = (unsigned)mix64(k) & (b->ehn - 1);
		while (b->eh[h]) {
			if (b->eh[h] == k)
				return;
			h = (h + 1) & (b->ehn - 1);
		}
	}
	if (mb_egrow(b)) {
		b->oom = 1;
		return;
	}
	unsigned h = (unsigned)mix64(k) & (b->ehn - 1);
	while (b->eh[h])
		h = (h + 1) & (b->ehn - 1);
	b->eh[h] = k;
	b->e[2 * b->ne] = a;
	b->e[2 * b->ne + 1] = c;
	b->ne++;
}

/* centre on the bounding box, scale to radius 1, hand the arrays to m */
int mb_finish(struct mb *b, struct wire_mesh *m, const char *name)
{
	double lo[3] = { 1e300, 1e300, 1e300 }, hi[3] = { -1e300, -1e300, -1e300 }, c[3], r2 = 0.0;

	if (b->oom || b->ne == 0) {
		mb_free(b);
		return -1;
	}
	for (int i = 0; i < b->nv; i++)
		for (int k = 0; k < 3; k++) {
			if (b->v[3 * i + k] < lo[k])
				lo[k] = b->v[3 * i + k];
			if (b->v[3 * i + k] > hi[k])
				hi[k] = b->v[3 * i + k];
		}
	for (int k = 0; k < 3; k++)
		c[k] = 0.5 * (lo[k] + hi[k]);
	for (int i = 0; i < b->nv; i++) {
		double d = 0.0;
		for (int k = 0; k < 3; k++) {
			b->v[3 * i + k] -= c[k];
			d += b->v[3 * i + k] * b->v[3 * i + k];
		}
		if (d > r2)
			r2 = d;
	}
	double s = r2 > 0.0 ? 1.0 / sqrt(r2) : 1.0;
	for (int i = 0; i < 3 * b->nv; i++)
		b->v[i] *= s;
	memset(m, 0, sizeof(*m));
	snprintf(m->name, sizeof(m->name), "%s", name);
	m->nv = b->nv;
	m->ne = b->ne;
	m->v = b->v;
	m->e = b->e;
	b->v = NULL;
	b->e = NULL;
	mb_free(b);
	return 0;
}

void wire_mesh_free(struct wire_mesh *m)
{
	free(m->v);
	free(m->e);
	memset(m, 0, sizeof(*m));
}

/* ------------------------------------------------------------------------------------------------ teapot */

#ifndef TEAPOT_STEPS
#define TEAPOT_STEPS 4		/* grid lines per patch side */
#endif

static void bern3(double t, double *w)
{
	double s = 1.0 - t;
	w[0] = s * s * s;
	w[1] = 3.0 * t * s * s;
	w[2] = 3.0 * t * t * s;
	w[3] = t * t * t;
}

/* point (u, v) of patch p, y up, in the units of the data set */
void teapot_eval(int p, double u, double v, double *q)
{
	double wu[4], wv[4], z[3] = { 0.0, 0.0, 0.0 };

	bern3(v, wv);
	bern3(u, wu);
	for (int r = 0; r < 4; r++)
		for (int c = 0; c < 4; c++) {
			const float *cp = teapot_point[teapot_patch[p][4 * r + c] - 1];
			double w = wv[r] * wu[c];
			z[0] += w * cp[0];
			z[1] += w * cp[1];
			z[2] += w * cp[2];
		}
	/* z up to y up */
	q[0] = z[0];
	q[1] = z[2];
	q[2] = -z[1];
}

int build_teapot(struct mb *b)
{
	int idx[(TEAPOT_STEPS + 1) * (TEAPOT_STEPS + 1)];
	const int n = TEAPOT_STEPS;

	for (int p = 0; p < TEAPOT_PATCHES; p++) {
		for (int j = 0; j <= n; j++) {
			double wv[4];
			bern3((double)j / n, wv);
			for (int i = 0; i <= n; i++) {
				double wu[4], q[3] = { 0.0, 0.0, 0.0 };
				bern3((double)i / n, wu);
				for (int r = 0; r < 4; r++)
					for (int c = 0; c < 4; c++) {
						const float *cp = teapot_point[teapot_patch[p][4 * r + c] - 1];
						double w = wv[r] * wu[c];
						q[0] += w * cp[0];
						q[1] += w * cp[1];
						q[2] += w * cp[2];
					}
				/* z up to y up */
				idx[j * (n + 1) + i] = mb_vertex(b, q[0], q[2], -q[1]);
			}
		}
		for (int j = 0; j <= n; j++)
			for (int i = 0; i <= n; i++) {
				if (i < n)
					mb_edge(b, idx[j * (n + 1) + i], idx[j * (n + 1) + i + 1]);
				if (j < n)
					mb_edge(b, idx[j * (n + 1) + i], idx[(j + 1) * (n + 1) + i]);
			}
	}
	return 0;
}

/* ------------------------------------------------------------------------------------------------ geodesic sphere */

#define GEO_LEVEL 4		/* 20 x 4^4 = 5,120 triangles, 7,680 edges */
