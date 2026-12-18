/* lcd class driver header file
*  feature:
*	- gram is located inside lcd dev, so read_modify_write op is a common case
*	- support multidisplay configuration
*	- two or more identical lcd dev in a system is not allowed
*	- hardware/software scrolling is not supported yet
*	- dynamic display rotation is not supported yet
*	- only little endian is supported
*
* history:
*	miaofng@2010 initial version
*	miaofng@2021-06-05 port to ulp8 platform
*/
#ifndef __LCD_H_
#define __LCD_H_

#include "common/color.h"
#include "common/geometry.h"
#include "common/font.h"
#include "ulp/i2c.h"
#include "ulp/spi.h"

typedef struct lcd_s lcd_t;

typedef enum {
	LCD_TYPE_TXT,
	LCD_TYPE_TFT,
	LCD_TYPE_PIXEL,
} lcd_type_t;

typedef struct {
	void (*puts)(lcd_t*, int x, int y, const char *);
} lcd_txt_t;

typedef struct {
	int (*color2gram)(int color); //color to gram word conversion
	void (*fill)(lcd_t *, int x, int y, int w, int h, int color);
	void (*imgblt)(lcd_t*, int x, int y, int w, int h, const void *);
} lcd_tft_t;

//normal used by oled
typedef struct {
	void (*set_pixel)(lcd_t*, int x, int y, int color);
	void (*redraw)(lcd_t*, const rect_t *);
} lcd_pixel_t;

typedef struct lcd_chip_s {
	int (*wreg)(lcd_t*, int reg, int val);
	int (*reset)(lcd_t*);
	int (*ioctl)(lcd_t*, int cmd, int arg);

	lcd_type_t type;
	uint16_t xres, yres;
	union {
		lcd_txt_t txt;
		lcd_tft_t tft;
		lcd_pixel_t pixel;
	};
} lcd_chip_t;

struct lcd_s {
	//to be filled by lcd_operation.init()
	uint16_t xres, yres; //unit: npixel
	//uint8_t w, h; //unit: nchar
	const lcd_chip_t *chip;
	const void *priv; //driver specific para

	//simple gui options
	union {
		struct {
			uint8_t color : 1; //display module = color support?
			uint8_t angle : 2; //LCD_ROT_XXX
			uint8_t aucls : 1; //auto clear whole screen before display new info
			uint8_t :4;

			uint8_t penwidth : 4; //current line width, range: 1-15
			uint8_t align : 4; //current alignment
		};
		uint16_t word;
	};

	const font_t *font; //current font
	int fgcolor; //current fg color
	int bgcolor; //current bg color
};

enum {
	LCD_ROT_000,
	LCD_ROT_090,
	LCD_ROT_180,
	LCD_ROT_270,
};

enum {
	LCD_IOCTL_DISPLAY, //display on/off ctrl
	LCD_IOCTL_WREG,
	LCD_IOCTL_RREG,
	LCD_IOCTL_FONT,
	LCD_IOCTL_TXTALIGN,
	LCD_IOCTL_ROTATE,

	LCD_IOCTL_FGCOLOR,
	LCD_IOCTL_BGCOLOR,
	LCD_IOCTL_PEN_WIDTH,
};

//api - common
int lcd_ioctl(lcd_t *lcd, int cmd, int arg);
int lcd_reset(lcd_t *lcd);

//api - pixel based coordinate
void lcd_get_screen(lcd_t *lcd, rect_t *result);
void lcd_imgblt(lcd_t *lcd, int px, int py, int pw, int ph, const void *);
void lcd_setpixel(lcd_t *lcd, int px, int py, int color); //with fgcolor & line_width
void lcd_line(lcd_t *lcd, int px0, int py0, int px1, int py1); //with fgcolor & line_width
void lcd_rect(lcd_t *lcd, const rect_t *pr); //with fgcolor & line_width
void lcd_fill(lcd_t *lcd, const rect_t *pr, int color);
void lcd_bitblt(lcd_t *lcd, const rect_t *pr, const void *bits);
void lcd_puts(lcd_t *lcd, int px, int py, const char *str); //with fg&bgcolor
void lcd_printf(lcd_t *lcd, int px, int py, const char *fmt, ...);
void lcd_puts_in_rect(lcd_t *lcd, const rect_t *pr, const char *str); //with fg&bgcolor + align

//drv helper
lcd_t* lcd_init_common(const lcd_chip_t *chip, int priv_bytes);

//init
lcd_t* lcd_init_sh1106(const i2c_bus_t*bus);
lcd_t* lcd_init_ssd1306(const i2c_bus_t*bus);
lcd_t* lcd_init_st7735s(const spi_bus_t *spi, const char *gpio_prefix);

#endif /*__LCD_H_*/
