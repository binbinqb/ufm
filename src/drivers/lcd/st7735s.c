/*
 *  oled(128*64) driver
 * 	miaofng@2021-06-07 initial version
 */

#include "ulp/sys.h"
#include "ulp/lcd.h"
#include "ulp/spi.h"
#include "ulp/gpio.h"
#include <string.h>

#define _xofs 26
#define _yofs 1

typedef struct {
	const spi_bus_t *spi;
	int gpio_rs;    //data/cmd select(1 => display data or para)
	int gpio_cs;    //chip select(low active)
	int gpio_res;   //reset(low active)
	int gpio_bl;    //backlight(1 => turn on)
} lcd_priv_t;

#define WriteCmd(cmd) lcd->chip->wreg(lcd, 1, (cmd))
#define WriteDat(dat) lcd->chip->wreg(lcd, 0, (dat))
#define WriteD16(dat) do { \
	WriteDat((dat) >> 8); \
	WriteDat((dat) >> 0); \
} while(0)

static int ioctl(lcd_t*lcd, int cmd, int arg)
{
	int ecode = 0;
	switch(cmd) {
	case LCD_IOCTL_DISPLAY:
		if(arg) {
		}
		else {
		}
		break;
	default:
		ecode = -1;
	}
	return ecode;
}

static int reset(lcd_t*lcd)
{
	const lcd_priv_t *priv = (const lcd_priv_t *) lcd->priv;
	//reset
	if(priv->gpio_res != GPIO_NONE) {
		gpio_set_h(priv->gpio_res, 0);
		sys_mdelay(100);
		gpio_set_h(priv->gpio_res, 1);
		sys_mdelay(100);
	}

	if(priv->gpio_bl != GPIO_NONE) {
		gpio_set_h(priv->gpio_bl, 1);
		sys_mdelay(100);
	}

	WriteCmd(0x11);   //Sleep out
	sys_mdelay(120);  //Delay 120ms

	if(0) {
		int data[8];
		gpio_set_h(priv->gpio_cs, 0);
		gpio_set_h(priv->gpio_rs, 0);
		//WriteCmd(0x0F); //read self-diag result(should be 0x0F)
		priv->spi->send(0x0F);
		for(int i = 0; i < 4; i ++) {
			gpio_set_h(priv->gpio_rs, 1);
			data[i] = priv->spi->send(0xFF);
		}
		gpio_set_h(priv->gpio_cs, 1);

		WriteCmd(0x0F); //read self-diag result(should be 0x0F)
		for(int i = 0; i < 4; i ++) {
			data[i+4] = WriteDat(0xFF);
		}

		printf("result:\n");
		for(int i = 0; i < 8; i ++) {
			printf("data[%d] = 0x%08X\n", i, data[i]);
		}
	}

	WriteCmd(0xB1); //Normal mode
	WriteDat(0x05);
	WriteDat(0x3C);
	WriteDat(0x3C);

	WriteCmd(0xB2); //Idle mode
	WriteDat(0x05);
	WriteDat(0x3C);
	WriteDat(0x3C);

	WriteCmd(0xB3); //Partial mode
	WriteDat(0x05);
	WriteDat(0x3C);
	WriteDat(0x3C);
	WriteDat(0x05);
	WriteDat(0x3C);
	WriteDat(0x3C);

	WriteCmd(0xB4); //Dot inversion
	WriteDat(0x03);

	WriteCmd(0xC0); //AVDD GVDD
	WriteDat(0xAB);
	WriteDat(0x0B);
	WriteDat(0x04);

	WriteCmd(0xC1); //VGH VGL
	WriteDat(0xC5); //C0

	WriteCmd(0xC2); //Normal Mode
	WriteDat(0x0D);
	WriteDat(0x00);

	WriteCmd(0xC3); //Idle
	WriteDat(0x8D);
	WriteDat(0x6A);

	WriteCmd(0xC4); //Partial+Full
	WriteDat(0x8D);
	WriteDat(0xEE);

	WriteCmd(0xC5); //VCOM
	WriteDat(0x0F);

	WriteCmd(0xE0); //positive gamma
	WriteDat(0x07);
	WriteDat(0x0E);
	WriteDat(0x08);
	WriteDat(0x07);
	WriteDat(0x10);
	WriteDat(0x07);
	WriteDat(0x02);
	WriteDat(0x07);
	WriteDat(0x09);
	WriteDat(0x0F);
	WriteDat(0x25);
	WriteDat(0x36);
	WriteDat(0x00);
	WriteDat(0x08);
	WriteDat(0x04);
	WriteDat(0x10);

	WriteCmd(0xE1); //negative gamma
	WriteDat(0x0A);
	WriteDat(0x0D);
	WriteDat(0x08);
	WriteDat(0x07);
	WriteDat(0x0F);
	WriteDat(0x07);
	WriteDat(0x02);
	WriteDat(0x07);
	WriteDat(0x09);
	WriteDat(0x0F);
	WriteDat(0x25);
	WriteDat(0x35);
	WriteDat(0x00);
	WriteDat(0x09);
	WriteDat(0x04);
	WriteDat(0x10);

	WriteCmd(0xFC);
	WriteDat(0x80);

	WriteCmd(0x3A);
	WriteDat(0x05);

	WriteCmd(0x36);

#if CONFIG_LCD_ROT_000 == 1
	WriteDat(0x08);
#endif
#if CONFIG_LCD_ROT_090 == 1
	WriteDat(0x88);
#endif
#if CONFIG_LCD_ROT_270 == 1
	WriteDat(0x48);
#endif
#if CONFIG_LCD_ROT_180 == 1
	WriteDat(0xC8);
#endif

	WriteCmd(0x21); //Display inversion
	//WriteCmd(0x29); //Display On(for debug purpose)

	//lcd_clear
	//lcd_fill(lcd, NULL, 0xffff);
	//lcd_fill(lcd, 10, 10, 30, 3);
	//lcd_fill(lcd, 10, 10, 3, 30);
	WriteCmd(0x29); //Display On
	return 0;
}

void set_address(lcd_t *lcd, int x, int y, int w, int h)
{
	int x1, x2, y1, y2;
#if (CONFIG_LCD_ROT_000 == 1) || (CONFIG_LCD_ROT_180 == 1)
	x1 = _xofs + x;
	x2 = _xofs + x + w - 1;
	y1 = _yofs + y;
	y2 = _yofs + y + h - 1;

	WriteCmd(0x2a);
	WriteD16(x1);
	WriteD16(x2);
	WriteCmd(0x2b);
	WriteD16(y1);
	WriteD16(y2);
#else
	x1 = _xofs + y;
	x2 = _xofs + y + h - 1;
	y1 = _yofs + x;
	y2 = _yofs + x + w - 1;
	WriteCmd(0x2a);
	WriteD16(x1);
	WriteD16(x2);
	WriteCmd(0x2b);
	WriteD16(y1);
	WriteD16(y2);
#endif

	WriteCmd(0x2c);
}

void fill(lcd_t *lcd, int x, int y, int w, int h, int color)
{
	const lcd_priv_t *priv = (const lcd_priv_t *) lcd->priv;
	int npixels = w * h;
	set_address(lcd, x, y, w, h);
	gpio_set_h(priv->gpio_cs, 0);
	if(0) {
		for(int row = 0; row < h; row ++) {
			for(int col = 0; col < w; col ++) {
				/*note: RGB565 has already been swapped*/
				priv->spi->send(color >> 0);
				priv->spi->send(color >> 8);
			}
		}
	}
	else {
		//use dma to transfer
		//color = swab16(color);
		priv->spi->ioctl(SPI_IOCTL_BITS, 16);
		priv->spi->wbuf(&color, NULL, 0 - (npixels << 1));
		while(priv->spi->poll() > 0);
		priv->spi->ioctl(SPI_IOCTL_BITS, 8);
	}
	gpio_set_h(priv->gpio_cs, 1);
}

void imgblt(lcd_t *lcd, int x, int y, int w, int h, const void *src)
{
	const lcd_priv_t *priv = (const lcd_priv_t *) lcd->priv;
	int npixels = w * h;
	set_address(lcd, x, y, w, h);

	//use dma to transfer
	gpio_set_h(priv->gpio_cs, 0);
	priv->spi->ioctl(SPI_IOCTL_BITS, 16);
	priv->spi->wbuf(src, NULL, npixels << 1);
	while(priv->spi->poll() > 0);
	priv->spi->ioctl(SPI_IOCTL_BITS, 8);
	gpio_set_h(priv->gpio_cs, 1);
}

/* except sclk/mosi@spi, implicit gpio includes:
	${gpio_prefix}RS       -- data/cmd register select(1 => display data or para)
	${gpio_prefix}CS#      -- chip select(low active)
	${gpio_prefix}RES#     -- reset(low active)
	${gpio_prefix}BL       -- backlight(1 => turn on)
*/

static int wreg(lcd_t*lcd, int is_cmd, int val)
{
	const lcd_priv_t *priv = (const lcd_priv_t *) lcd->priv;
	gpio_set_h(priv->gpio_cs, 1);
	if(is_cmd) gpio_set_h(priv->gpio_rs, 0);
	gpio_set_h(priv->gpio_cs, 0);
	int data = priv->spi->send(val);
	gpio_set_h(priv->gpio_cs, 1);
	if(is_cmd) gpio_set_h(priv->gpio_rs, 1);
	return data;
}

int color2gram(int color)
{
	color = RGB565_ENCODE(color);
	color = swab16(color);
	return color;
}

lcd_t* lcd_init_st7735s(const spi_bus_t *spi, const char *gpio_prefix)
{
	gpio_prefix = (gpio_prefix == NULL) ? "LCD" : gpio_prefix;
	static const lcd_chip_t tft = {
		.type  = LCD_TYPE_TFT,

#if (CONFIG_LCD_ROT_000 == 1) || (CONFIG_LCD_ROT_180 == 1)
		.xres = 80,
		.yres = 160,
#else
		.xres = 160,
		.yres = 80,
#endif

		.wreg  = wreg,
		.reset = reset,
		.ioctl = ioctl,
		.tft = {
			.color2gram = color2gram,
			.fill   = fill,
			.imgblt = imgblt,
		}
	};

	lcd_t *lcd = lcd_init_common(&tft, sizeof(lcd_priv_t));
	lcd_priv_t *priv = (void *) lcd->priv;
	priv->spi = spi;
	priv->gpio_rs  = gpio_handle("%s_RS"  , gpio_prefix);
	priv->gpio_cs  = gpio_handle("%s_CS#" , gpio_prefix);
	priv->gpio_res = gpio_handle("%s_RES#", gpio_prefix);
	priv->gpio_bl  = gpio_handle("%s_BL"  , gpio_prefix);

	static const spi_cfg_t cfg = {
		.cpol = 0, //1: idle = high
		.cpha = 0, //1: 2nd clk edge data is valid
		.bits = 8,
		.bseq = 1, //1: msb 1st
		.freq = 20000000,
	};

	spi->init(&cfg);
	lcd_reset(lcd);
	return lcd;
}
