/*
 *
 * miaofng@2021-06-08 initial version
 *
 */

#include "ulp/sys.h"
#include "common/font.h"
#include <string.h>
#include <ctype.h>

const font_t *const font_list[] = {
#if CONFIG_FONT_ASC16X08 == 1
	&font_asc16x08,
#endif
#if CONFIG_FONT_ASC20X10 == 1
	&font_asc20x10,
#endif
#if CONFIG_FONT_ASC24X12 == 1
	&font_asc24x12,
#endif
#if CONFIG_FONT_ASC28X14 == 1
	&font_asc28x14,
#endif
#if CONFIG_FONT_ASC32X16 == 1
	&font_asc32x16,
#endif
};

int font_list_size = sizeof(font_list) / sizeof(font_list[0]);

const void *font_getchar(const font_t *font, char c)
{
	int bytes_per_char = (font->w * font->h) >> 3;
	return font->pattern + (c - ' ') * bytes_per_char;
}
