/*
 * 	miaofng@2010-00-00 initial version
 * 	miaofng@2020-06-07 RGB565->RGB
 *
 */
#ifndef __GEOMETRY_H_
#define __GEOMETRY_H_

enum {
	//h align
	ALIGN_C = 0,
	ALIGN_L = 1 << 0,
	ALIGN_R = 1 << 1,

	//v align
	ALIGN_M = 0,
	ALIGN_T = 1 << 2,
	ALIGN_B = 1 << 3,
};

typedef struct point_s {
	int x, y;
} point_t;

typedef struct rect_s {
	int x, y, w, h;
} rect_t;

static inline void rect_tl(point_t *result, const rect_t *r) {
	result->x = r->x;
	result->y = r->y;
}

static inline void rect_tr(point_t *result, const rect_t *r) {
	result->x = r->x + r->w;
	result->y = r->y;
}

static inline void rect_bl(point_t *result, const rect_t *r) {
	result->x = r->x;
	result->y = r->y + r->h;
}

static inline void rect_br(point_t *result, const rect_t *r) {
	result->x = r->x + r->w;
	result->y = r->y + r->h;
}

void rect_from_2point(rect_t *result, const point_t *p0, const point_t *p1);
void rect_align_expand(rect_t *r, int base); //expand the rect if necessary
int rect_in_rect(const rect_t *r, const rect_t *region); //inside or overlap

/*move the rect to new positon according to parameter align relative the region
rect may inside or outside the region, which doesn't matter
*/
void rect_align(rect_t *r, const rect_t *region, int align);

/*return the cross_section or NULL*/
rect_t *rect_and(rect_t *r, const rect_t *region);

#endif /*__GEOMETRY_H_*/
