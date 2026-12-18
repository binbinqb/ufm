/*
 * 	miaofng@2010-00-00 initial version
 * 	miaofng@2020-06-07 RGB565->RGB
 *
 */
#ifndef __COLOR_H_
#define __COLOR_H_

#include "ulp/sys.h"
#include "byteorder.h"

/*alpha b g r*/
#define RGB(r, g, b) (((r) << 16) | ((g) << 8) | ((b) << 0))
#define RGB_R(c)  (((c) >> 16) & 0xFF)
#define RGB_G(c)  (((c) >>  8) & 0xFF)
#define RGB_B(c)  (((c) >>  0) & 0xFF)

//#define RGB565(r, g, b)	((r >> 3) | ((g >> 2) << 5) | ((b >> 3) << 11))
#define RGB565(r, g, b) SWAP16( \
	(((r) & 0x1f) << 11) | \
	(((g) & 0x3f) <<  5) | \
	(((b) & 0x1f) <<  0) \
)

#define RGB565_R(c)  (((SWAP16(c)) >> 11) & 0x1F)
#define RGB565_G(c)  (((SWAP16(c)) >>  5) & 0x3F)
#define RGB565_B(c)  (((SWAP16(c)) >>  0) & 0x1F)

#define RGB565_ENCODE(c) RGB565(RGB_R(c), RGB_G(c), RGB_B(c))
#define RGB565_DECODE(c) RGB(RGB565_R(c), RGB565_G(c), RGB565_B(c))

#define WH RGB(0xff, 0xff, 0xff)
#define BK RGB(0x00, 0x00, 0x00)
#define RD RGB(0xff, 0x00, 0x00)
#define GN RGB(0x00, 0xff, 0x00)
#define BU RGB(0x00, 0x00, 0xff)
#define YE RGB(0xff, 0xff, 0x00)
#define VT RGB(0xff, 0x00, 0xff)
#define CY RGB(0x00, 0xff, 0xff)
#define DK RGB(0x80, 0x80, 0x80)
#define GY RGB(0xc0, 0xc0, 0xc0)

typedef union {
	struct {
		uint32_t b : 8; //lsb
		uint32_t g : 8;
		uint32_t r : 8;
	};

	struct {
		uint32_t l : 8;  //range: 0-255
		uint32_t s : 8;  //range: 0-255
		uint32_t h : 12; //range: 0-360
	};

	uint32_t word;
} color_t;

typedef struct {
	float h; //range: 0-1.0
	float s; //range: 0-1.0
	float l; //range: 0-1.0
} color_hsl_t;

static inline void hsl2float(const color_t *hsl, color_hsl_t *hsf)
{
	hsf->h = hsl->h / 360.0;
	hsf->s = hsl->s / 256.0;
	hsf->l = hsl->l / 256.0;
}

static inline char *rgb_dump(const color_t *c)
{
	sprintf(sys_line, "{'r': %d, 'g': %d, 'b': %d}",
		c->r,
		c->g,
		c->b
	);
	return sys_line;
}

static inline char *hsl_dump(const color_t *c)
{
	sprintf(sys_line, "{'h': %d, 's': %d, 'l': %d}",
		c->h,
		c->s,
		c->l
	);
	return sys_line;
}

//brightness := 0..255
static inline color_t rgb_adjust_brightness(const color_t *rgb, int y)
{
	color_t result;
	y = y > 255 ? 255 : y;
	result.r = (rgb->r * y) >> 8;
	result.g = (rgb->g * y) >> 8;
	result.b = (rgb->b * y) >> 8;
	return result;
}

static inline color_t rgb2hsl(const color_t *rgb)
{
	int r, g, b;
	int h, s, l;
	int min, max;

	r = rgb->r;
	g = rgb->g;
	b = rgb->b;

	min = r < g ? r : g;
	max = r > g ? r : g;
	min = min < b ? min : b;
	max = max > b ? max : b;

	int delta = max - min;
	l = (min + max) >> 1;
	if(delta == 0) {
		//gray, no chroma
		h = 0;
		s = 0;
	}
	else {
		if(l < 128) s = (delta << 8) / (min + max);
		else s = (delta << 8) / (512 - min - max);

		//hue range: 0-360
		if(max == r) h = 60 * (g - b) / delta + ((g >= b) ? 0 : 360);
		if(max == g) h = 60 * (b - r) / delta + 120;
		if(max == b) h = 60 * (r - g) / delta + 240;
	}

	color_t result = {
		.l = l,
		.s = s,
		.h = h,
	};

	return result;
}

static inline color_t raw2rgb(int raw_r, int raw_g, int raw_b, int cmax)
{
	color_t result;
	unsigned r = (raw_r << 8) / cmax;
	unsigned g = (raw_g << 8) / cmax;
	unsigned b = (raw_b << 8) / cmax;
	result.r = (r > 255) ? 255 : r;
	result.g = (g > 255) ? 255 : g;
	result.b = (b > 255) ? 255 : b;
	return result;
}

typedef struct {
	uint32_t r_gain : 16;
	uint32_t b_gain : 16;
} wcal_t;

static inline char* wcal_dump(const wcal_t *w)
{
	sprintf(sys_line, "{'r_gain': %.3f, 'b_gain': %.3f}",
		w->r_gain / 1024.0,
		w->b_gain / 1024.0
	);
	return sys_line;
}

static inline void wcal(color_t *c, const wcal_t *w)
{
	if(w->r_gain && w->b_gain) {
		unsigned r = (c->r * w->r_gain) >> 10;
		unsigned b = (c->b * w->b_gain) >> 10;
		c->r = (r > 255) ? 255 : r;
		c->b = (b > 255) ? 255 : b;
	}
}

static inline int wcal_calcu_factor(unsigned raw_r, unsigned raw_g, unsigned raw_b, wcal_t *coef)
{
	int ecode = -1;
	sys_verify((raw_r > 50) && (raw_r < 32768));
	sys_verify((raw_g > 50) && (raw_g < 32768));
	sys_verify((raw_b > 50) && (raw_b < 32768));

	coef->r_gain = (uint16_t)((raw_g << 10) / raw_r);
	coef->b_gain = (uint16_t)((raw_g << 10) / raw_b);

	ecode = 0;
error:
	return ecode;
}
#endif /*__COLOR_H_*/
