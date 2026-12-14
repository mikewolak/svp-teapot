/*
 * wire.h -- the edge model of the host tool mkmodel: a vertex array (double, x y z) and an edge array (vertex index
 * pairs, no duplicates, no zero-length edges), centred on its bounding box and scaled so that the vertex farthest
 * from the centre lies at distance 1.  Project svp-teapot, Mike Wolak, EPROM Foundry Inc.  C99.
 */
#ifndef WIRE_H
#define WIRE_H

struct wire_mesh {
	char name[64];
	int nv, ne;
	double *v;		/* nv x 3 */
	int *e;			/* ne x 2 */
};

void wire_mesh_free(struct wire_mesh *m);

#endif /* WIRE_H */
