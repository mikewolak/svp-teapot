/*
 * meshbuild.h -- the mesh builder of tools/models.c (Mike Wolak, EPROM Foundry Inc.).  C99.
 *
 * mb_vertex() returns the index of a vertex; with welding on, positions equal after rounding to 1/65,536 of a unit
 * give one vertex.  mb_edge() keeps each undirected edge once and drops a == b and negative indices.  mb_finish()
 * centres on the bounding box, scales to radius 1 and hands the arrays to the mesh; it frees the builder.
 */
#ifndef MESHBUILD_H
#define MESHBUILD_H

#include <stdint.h>

#include "wire.h"

struct mb {
	double *v;
	int64_t *q;		/* welded vertices: the rounded position, 3 per vertex */
	int nv, cv;
	int *e;
	int ne, ce;
	int *vh;		/* vertex hash: index + 1, 0 empty */
	unsigned vhn;
	uint64_t *eh;		/* edge hash: key + 1, 0 empty */
	unsigned ehn;
	int weld;
	int oom;
};

void mb_init(struct mb *b, int weld);
void mb_free(struct mb *b);
int mb_vertex(struct mb *b, double x, double y, double z);
void mb_edge(struct mb *b, int a, int c);
int mb_finish(struct mb *b, struct wire_mesh *m, const char *name);
int build_teapot(struct mb *b);	/* the Utah teapot, TEAPOT_STEPS grid lines a patch side, y up */
void teapot_eval(int p, double u, double v, double *q);	/* point (u, v) of patch p, y up */
#define TEAPOT_NPATCH 32

#endif /* MESHBUILD_H */
