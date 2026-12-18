/*
 *
 * miaofng@2021-06-08 initial version
 *
 */

#include "ulp/sys.h"
#include "common/geometry.h"
#include <string.h>
#include <ctype.h>

void rect_from_2point(rect_t *result, const point_t *p0, const point_t *p1)
{
	result->x = (p0->x < p1->x) ? p0->x : p1->x;
	result->y = (p0->y < p1->y) ? p0->y : p1->y;
	result->w = (p0->x < p1->x) ? (p1->x - p0->x) : (p0->x - p1->x);
	result->h = (p0->y < p1->y) ? (p1->y - p0->y) : (p0->y - p1->y);
}

void rect_align_expand(rect_t *r, int base)
{
	point_t p0, p1;
	rect_tl(&p0, r);
	rect_br(&p1, r);
	p0.x -= p0.x % base;
	p0.y -= p0.y % base;
	p1.x += p1.x % base;
	p1.y += p1.y % base;
	rect_from_2point(r, &p0, &p1);
}

int rect_in_rect(const rect_t *r, const rect_t *region)
{
	int yes = 1;
	yes &= r->x >= region->x;
	yes &= r->y >= region->y;
	yes &= r->x + r->w <= region->x + region->w;
	yes &= r->y + r->h <= region->y + region->h;
	return yes;
}

void rect_align(rect_t *r, const rect_t *region, int align)
{
	//default = middle-center
	int x = region->x + (region->w >> 1) - (r->w >> 1);
	int y = region->y + (region->h >> 1) - (r->h >> 1);

	x = (align & ALIGN_L) ? region->x : x;
	y = (align & ALIGN_T) ? region->y : y;

	x = (align & ALIGN_R) ? (region->x + region->w - r->w) : x;
	y = (align & ALIGN_B) ? (region->y + region->h - r->h) : y;

	r->x = x;
	r->y = y;
}

/*return the cross_section or NULL*/
rect_t *rect_and(rect_t *r, const rect_t *region)
{
	point_t ptl0, pbr0;
	point_t ptl1, pbr1;
	rect_tl(&ptl0, region);
	rect_br(&pbr0, region);
	rect_tl(&ptl1, r);
	rect_br(&pbr1, r);

	int x0 = (ptl0.x > ptl1.x) ? ptl0.x : ptl1.x;
	int y0 = (ptl0.y > ptl1.y) ? ptl0.y : ptl1.y;
	int x1 = (pbr0.x < pbr1.x) ? pbr0.x : pbr1.x;
	int y1 = (pbr0.y < pbr1.y) ? pbr0.y : pbr1.y;

	r->x = x0;
	r->y = y0;
	r->w = x1 - x0;
	r->h = y1 - y0;

	rect_t *result = NULL;
	if((r->w > 0) && (r->h > 0)) {
		result = r;
	}
	return r;
}
