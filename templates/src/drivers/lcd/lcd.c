/*
 *  oled(128*64) driver
 * 	miaofng@2021-06-07 initial version
 */

#include "ulp/sys.h"
#include "ulp/lcd.h"
#include <string.h>
#include "common/bitops.h"
#include "common/ulib.h"
#include <string.h>
#include <stdio.h>
#include <stdarg.h>

#define WITH_GRAM 1

#if WITH_GRAM == 1
static uint16_t lcd_gram[512];
#endif

int lcd_ioctl(lcd_t *lcd, int cmd, int arg)
{
	int ecode = 0;
	switch(cmd) {
	case LCD_IOCTL_FONT:
		if(arg) {
			lcd->font = (const font_t *) arg;
			//lcd->w = lcd->xres / lcd->font->w;
			//lcd->h = lcd->yres / lcd->font->h;
		}
		break;
	case LCD_IOCTL_TXTALIGN:
		lcd->align = arg & 0x0F;
		break;
	case LCD_IOCTL_FGCOLOR:
		lcd->fgcolor = arg;
		break;
	case LCD_IOCTL_BGCOLOR:
		lcd->bgcolor = arg;
		break;
	case LCD_IOCTL_PEN_WIDTH:
		lcd->penwidth = arg;
		break;
	default:
		ecode = lcd->chip->ioctl(lcd, cmd, arg);
	}
	return ecode;
}

int lcd_reset(lcd_t *lcd)
{
	const lcd_chip_t *chip = lcd->chip;
	int ecode = chip->reset(lcd);
	lcd_fill(lcd, NULL, lcd->bgcolor);
	return ecode;
}

void lcd_setpixel(lcd_t *lcd, int x, int y, int color)
{
	int r = lcd->penwidth;
	rect_t pixel = {
		.x = x - r,
		.y = y - r,
		.w = r + r,
		.h = r + r,
	};

	lcd_fill(lcd, &pixel, color);
}

void lcd_line(lcd_t *lcd, int x0, int y0, int x1, int y1)
{
	int delta_x = x1 - x0;
	int delta_y = y1 - y0;

	int delta0 = (delta_x > 0) ? delta_x : (- delta_x);
	int delta1 = (delta_y > 0) ? delta_y : (- delta_y);
	int delta = (delta1 > delta0) ? delta1 : delta0;
	for(int i = 0; i < delta; i ++) {
		lcd_setpixel(lcd,
			x0 + (delta_x / delta) * i,
			y0 + (delta_y / delta) * i,
			lcd->fgcolor
		);
	}
}

void lcd_rect(lcd_t *lcd, const rect_t *r)
{
}

void lcd_fill(lcd_t *lcd, const rect_t *pr, int color)
{
	const lcd_chip_t *chip = lcd->chip;
	rect_t r; lcd_get_screen(lcd, &r);
	if(pr != NULL) memcpy(&r, pr, sizeof(r));

	//inside lcd region?
	rect_t lcd_region;
	lcd_get_screen(lcd, &lcd_region);

	/*
	if(!rect_in_rect(&r, &lcd_region))
		return;
	*/
	if(rect_and(&r, &lcd_region) == NULL) {
		return;
	}

	switch(lcd->chip->type) {
	case LCD_TYPE_PIXEL: {
			lcd_pixel_t oled = chip->pixel;

			//fill gram
			int xofs = r.x;
			int yofs = r.y;
			for(int x = 0; x < r.w; x ++) {
				for(int y = 0; y < r.h; y ++) {
					oled.set_pixel(lcd, xofs + x, yofs + y, color);
				}
			}

			//turn off 1st to avoid show garbled pattern on screen
			oled.redraw(lcd, NULL);
		}
		break;

	default: {
			lcd_tft_t tft = chip->tft;
			tft.fill(lcd, r.x, r.y, r.w, r.h,
				tft.color2gram(color)
			);
		}
	}
}

/*note: bits sequece must from left to right
and top to bottom and in big endian format*/
void lcd_bitblt(lcd_t *lcd, const rect_t *pr, const void *bits)
{
	const lcd_chip_t *chip = lcd->chip;
	rect_t r; lcd_get_screen(lcd, &r);
	if(pr != NULL) memcpy(&r, pr, sizeof(r));

	//inside lcd region?
	rect_t lcd_region = {.x = 0, .y = 0, .w = lcd->xres, .h = lcd->yres};
	if(!rect_in_rect(&r, &lcd_region))
		return;

	//fill gram
	int idx = 0;
	int xofs = r.x;
	int yofs = r.y;

	if(chip->type == LCD_TYPE_PIXEL) {
		for(int x = 0; x < r.w; x ++) {
			for(int y = 0; y < r.h; y ++) {
				idx = y * r.w + x;
				int color = bit_get_be(idx, bits) ? lcd->fgcolor : lcd->bgcolor;
				chip->pixel.set_pixel(lcd, xofs + x, yofs + y, color);
			}
		}
		chip->pixel.redraw(lcd, NULL);
	}

	if(chip->type == LCD_TYPE_TFT) {
		for(int y = 0; y < r.h; y ++) {
			for(int x = 0; x < r.w; x ++) {
				idx = y * r.w + x;
				int color = bit_get_be(idx, bits) ? lcd->fgcolor : lcd->bgcolor;
#if WITH_GRAM == 1
				#if (CONFIG_LCD_ROT_000 == 1) || (CONFIG_LCD_ROT_180 == 1)
				lcd_gram[idx] = chip->tft.color2gram(color);
				#else
				lcd_gram[x * r.h + y] = chip->tft.color2gram(color);
				#endif
#else
				lcd_setpixel(
					lcd, xofs + x, yofs + y,
					bit_get_be(idx, bits) ? lcd->fgcolor : lcd->bgcolor
				);
#endif
			}
		}
#if WITH_GRAM == 1
		if(chip->type == LCD_TYPE_TFT)
			chip->tft.imgblt(lcd, r.x, r.y, r.w, r.h, lcd_gram);
#endif
	}
}

/*note: image format must identify with the lcd gram!*/
void lcd_imgblt(lcd_t *lcd, int px, int py, int pw, int ph, const void *image)
{
	const lcd_chip_t *chip = lcd->chip;
	sys_assert(chip->type == LCD_TYPE_TFT);
	chip->tft.imgblt(lcd, px, py, pw, ph, image);
}

void lcd_puts(lcd_t *lcd, int px, int py, const char *str)
{
	rect_t r = {
		.x = px,
		.y = py - lcd->font->h,
		.w = lcd->font->w,
		.h = lcd->font->h,
	};

	for(int i = 0; str[i] != 0; i ++) {
		const void *pattern = font_getchar(lcd->font, str[i]);
		lcd_bitblt(lcd, &r, pattern);
		r.x += r.w;
	}
}

void lcd_printf(lcd_t *lcd, int px, int py, const char *fmt, ...)
{
	va_list args;
	char str[32];
	va_start(args, fmt);
	vsnprintf(str, 32, fmt, args);
	va_end(args);
	lcd_puts(lcd, px, py, str);
}

void lcd_puts_in_rect(lcd_t *lcd, const rect_t *pr, const char *str)
{
	rect_t r, region;
	lcd_get_screen(lcd, &region);
	if(pr != NULL) memcpy(&region, pr, sizeof(r));

	int nchar = strlen(str);
	r.x = 0;
	r.y = 0;
	r.w = lcd->font->w * nchar;
	r.h = lcd->font->h;
	rect_align(&r, &region, lcd->align);
	lcd_puts(lcd, r.x, r.y, str);
}

void lcd_get_screen(lcd_t *lcd, rect_t *result)
{
	result->x = 0;
	result->y = 0;
	result->w = lcd->xres;
	result->h = lcd->yres;
}

lcd_t *lcd_init_common(const lcd_chip_t *chip, int priv_bytes)
{
	int bytes = sizeof(lcd_t) + priv_bytes;
	lcd_t *lcd = (lcd_t *) sys_malloc(bytes);
	sys_assert(lcd != NULL);
	memset(lcd, 0x00, bytes);
	lcd->chip = chip;
	lcd->priv = (uint8_t *) lcd + sizeof(lcd_t);
	lcd->xres = chip->xres;
	lcd->yres = chip->yres;

	//default parameters
	lcd_ioctl(lcd, LCD_IOCTL_FONT, (int) &font_asc20x10);
	lcd->penwidth = 1;
	lcd->fgcolor = lcd->chip->type == LCD_TYPE_PIXEL ? WH : BK;
	lcd->bgcolor = lcd->chip->type == LCD_TYPE_PIXEL ? BK : WH;
	return lcd;
}
