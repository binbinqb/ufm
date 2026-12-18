/*
 *  oled(128*64) driver
 * 	miaofng@2021-06-07 initial version
 */

#include "ulp/sys.h"
#include "ulp/lcd.h"
#include "ulp/i2c.h"
#include "common/bitops.h"
#include <string.h>

typedef struct {
	const i2c_bus_t *i2c;
	void *gram;
} lcd_priv_t;

#define WriteCmd(cmd) lcd->chip->wreg(lcd, 0x00, cmd)
#define WriteDat(dat) lcd->chip->wreg(lcd, 0x40, dat)

static int ioctl(lcd_t *lcd, int cmd, int arg)
{
	int ecode = 0;
	const lcd_priv_t *priv = (const lcd_priv_t *) lcd->priv;

	switch(cmd) {
	case LCD_IOCTL_DISPLAY:
		if(arg) {
			WriteCmd(0X8D);  //设置电荷泵
			WriteCmd(0X14);  //开启电荷泵
			WriteCmd(0XAF);  //OLED唤醒
		}
		else {
			WriteCmd(0X8D);  //设置电荷泵
			WriteCmd(0X10);  //关闭电荷泵
			WriteCmd(0XAE);  //OLED休眠
		}
		break;
#if 0
	//note: obsoleted, app should call i2c to change speed directly!
	case LCD_IOCTL_BUS_SPEED:
		{
			const i2c_bus_t* i2c = (const i2c_bus_t*) lcd->bus;
			int bps = arg > 0 ? arg : (I2C_KBPS * 1000);
			i2c->init(bps);
		}
		break;
#endif
	default:
		ecode = -1;
	}
	return ecode;
}

static int _reset(lcd_t *lcd)
{
	//DelayMs(100); //这里的延时很重要
	WriteCmd(0xAE); //display off
	WriteCmd(0x20);	//Set Memory Addressing Mode
	WriteCmd(0x10);	//00,Horizontal Addressing Mode;01,Vertical Addressing Mode;10,Page Addressing Mode (RESET);11,Invalid
	WriteCmd(0xb0);	//Set Page Start Address for Page Addressing Mode,0-7
	WriteCmd(0xc8);	//Set COM Output Scan Direction
	WriteCmd(0x00); //---set low column address
	WriteCmd(0x10); //---set high column address
	WriteCmd(0x40); //--set start line address
	WriteCmd(0x81); //--set contrast control register
	WriteCmd(0xff); //亮度调节 0x00~0xff
	WriteCmd(0xa1); //--set segment re-map 0 to 127
	WriteCmd(0xa6); //--set normal display
	WriteCmd(0xa8); //--set multiplex ratio(1 to 64)
	WriteCmd(0x3F); //
	WriteCmd(0xa4); //0xa4,Output follows RAM content;0xa5,Output ignores RAM content
	WriteCmd(0xd3); //-set display offset
	WriteCmd(0x00); //-not offset
	WriteCmd(0xd5); //--set display clock divide ratio/oscillator frequency
	WriteCmd(0xf0); //--set divide ratio
	WriteCmd(0xd9); //--set pre-charge period
	WriteCmd(0x22); //
	WriteCmd(0xda); //--set com pins hardware configuration
	WriteCmd(0x12);
	WriteCmd(0xdb); //--set vcomh
	WriteCmd(0x20); //0x20,0.77xVcc
#if 1
	WriteCmd(0x8d); //--set DC-DC enable
	WriteCmd(0x14); //
	WriteCmd(0xaf); //--turn on oled panel
#endif
	return 0;
}

/*gram organization:
page0 col0
page0 col1
page0 colx
page1 col0
page1 col1
...
*/
static void set_pixel(lcd_t *lcd, int x, int y, int color)
{
	const lcd_priv_t *priv = (const lcd_priv_t *) lcd->priv;
	uint8_t *gram = priv->gram;
	int col = x;
	int row = y;
	int page = row >> 3;
	int mask = 1 << (row & 0x07);

	int idx = page * lcd->xres + col;
	gram[idx] &= ~mask;
	gram[idx] |= color ? mask : 0x00;
}

static void draw(lcd_t *lcd, const rect_t *pr)
{
	const lcd_priv_t *priv = (const lcd_priv_t *) lcd->priv;
	rect_t r = {.x = 0, .y = 0, .w = lcd->xres, .h = lcd->yres};
	if(pr != NULL) memcpy(&r, pr, sizeof(r));
	rect_align_expand(&r, 8);

	uint8_t *gram = priv->gram;
	point_t pt0, pt1;
	rect_tl(&pt0, &r);
	rect_br(&pt1, &r);

	int col_start = pt0.x;
	for(int row = pt0.y; row < pt1.y; row += 8) { //8 rows = 1 page
		int page = row >> 3;
		WriteCmd(0xb0 + page); //page(row) addr
		WriteCmd(0x00 + ((col_start >> 0) & 0x0F)); //col addr - low
		WriteCmd(0x10 + ((col_start >> 4) & 0x0F)); //col addr - high
		for(int col = pt0.x; col < pt1.x; col ++) {
			sys_update();
			WriteDat(gram[page * lcd->xres + col]);
		}
	}
}

static void wreg_i2c(lcd_t *lcd, int reg, int val)
{
	#define I2C_KBPS 400
	#define I2C_CHIP 0x78

	const lcd_priv_t *priv = (const lcd_priv_t *) lcd->priv;
	priv->i2c->wbuf(I2C_CHIP, reg, 1, &val, 1);
}

static int reset_i2c(lcd_t *lcd)
{
	int ecode = -1;
	const lcd_priv_t *priv = (const lcd_priv_t *) lcd->priv;
	if(!priv_i2c->poll(I2C_CHIP)) ecode = _reset(lcd);
	return ecode;
}

static lcd_t* lcd_init_ssd1306(const i2c_bus_t *i2c)
{
	static const lcd_chip_t oled = {
		.type = LCD_TYPE_PIXEL,
		.xres = 128,
		.yres = 64,

		.wreg  = wreg_i2c,
		.reset = reset_i2c,
		.ioctl = ioctl,
		.pixel = {
			.redraw   = draw,
			.set_pixel = set_pixel,
		}
	};

	int gram_bytes = (oled->xres + 7) * oled->yres / 8;
	lcd_t *lcd = lcd_init_common(&oled, sizeof(lcd_priv_t) + gram_bytes);
	lcd_priv_t *priv = (lcd_priv_t *) lcd->priv;
	priv->i2c  = i2c;
	priv->gram = (uint8_t *) priv + sizeof(lcd_priv_t);

	//do hardware init
	i2c->init(I2C_KBPS * 1000);
	lcd_reset(lcd);
	return lcd;
}

static lcd_t* lcd_init_sh1106(const i2c_bus_t *i2c)
{
	static const lcd_chip_t oled = {
		.type = LCD_TYPE_PIXEL,
		.xres = 132,
		.yres = 64,

		.wreg  = wreg_i2c,
		.reset = reset_i2c,
		.ioctl = ioctl,
		.pixel = {
			.redraw   = draw,
			.setpixel = set_pixel,
		}
	};

	int gram_bytes = (oled->xres + 7) * oled->yres / 8;
	lcd_t *lcd = lcd_init_common(&oled, sizeof(lcd_priv_t) + gram_bytes);
	lcd_priv_t *priv = (lcd_priv_t *) lcd->priv;
	priv->i2c  = i2c;
	priv->gram = (uint8_t *) priv + sizeof(lcd_priv_t);

	//do hardware init
	i2c->init(I2C_KBPS * 1000);
	lcd_reset(lcd);
	return lcd;
}
