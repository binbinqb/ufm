/*
 * 	miaofng@2010-00-00 initial version
 * 	miaofng@2020-06-07 RGB565->RGB
 *
 */
#ifndef __FONT_H_
#define __FONT_H_

#include <stdint.h>

typedef struct {
	uint8_t w, h;
	uint8_t start; //asc code of start char
	uint8_t nchar; //nr of chars in pattern
	const uint8_t *pattern;
} font_t;

const void *font_getchar(const font_t *font, char c);

extern const font_t *const font_list[];
extern int font_list_size;

extern const font_t font_asc16x08;
extern const font_t font_asc20x10;
extern const font_t font_asc24x12;
extern const font_t font_asc28x14;
extern const font_t font_asc32x16;

#endif /*__FONT_H_*/
