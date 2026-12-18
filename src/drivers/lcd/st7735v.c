/*
 *  oled(128*64) driver
 * 	miaofng@2021-06-07 initial version
 */

#include "ulp/sys.h"
#include "ulp/lcd.h"
#include "ulp/spi.h"
#include "ulp/gpio.h"
#include <string.h>

typedef struct {
	const spi_bus_t *spi;
	int gpio_rs;    //data/cmd select(1 => display data or para)
	int gpio_cs;    //chip select(low active)
	int gpio_res;   //reset(low active)
	int gpio_bl;    //backlight(1 => turn on)
} st7735_priv_t;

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

static int _reset(lcd_t*lcd)
{
	const st7735_priv_t *priv = (const st7735_priv_t *) lcd->priv;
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
		WriteCmd(0x0F);
		int data = WriteDat(0xFF);
		printf("data = 0x%02X\n", data);
	}

    WriteCmd(0x21); //Display inversion

    WriteCmd(0xB1); //Normal mode
    WriteDat(0x05);
    WriteDat(0x3A);
    WriteDat(0x3A);

    WriteCmd(0xB2); //Idle mode
    WriteDat(0x05);
    WriteDat(0x3A);
    WriteDat(0x3A);

    WriteCmd(0xB3); //Partial mode
    WriteDat(0x05);
    WriteDat(0x3A);
    WriteDat(0x3A);
    WriteDat(0x05);
    WriteDat(0x3A);
    WriteDat(0x3A);

    WriteCmd(0xB4); //Dot inversion
    WriteDat(0x03);

    WriteCmd(0xC0);  //AVDD GVDD
    WriteDat(0x62);
    WriteDat(0x02);
    WriteDat(0x04);

    WriteCmd(0xC1); //VGH VGL
    WriteDat(0xC0); //C0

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
    WriteDat(0x0E);

    WriteCmd(0xE0); //positive gamma
    WriteDat(0x10);
    WriteDat(0x0E);
    WriteDat(0x02);
    WriteDat(0x03);
    WriteDat(0x0E);
    WriteDat(0x07);
    WriteDat(0x02);
    WriteDat(0x07);
    WriteDat(0x0A);
    WriteDat(0x12);
    WriteDat(0x27);
    WriteDat(0x37);
    WriteDat(0x00);
    WriteDat(0x0D);
    WriteDat(0x0E);
    WriteDat(0x10);


    WriteCmd(0xE1); //negative gamma
    WriteDat(0x10);
    WriteDat(0x0E);
    WriteDat(0x03);
    WriteDat(0x03);
    WriteDat(0x0F);
    WriteDat(0x06);
    WriteDat(0x02);
    WriteDat(0x08);
    WriteDat(0x0A);
    WriteDat(0x13);
    WriteDat(0x26);
    WriteDat(0x36);
    WriteDat(0x00);
    WriteDat(0x0D);
    WriteDat(0x0E);
    WriteDat(0x10);

    WriteCmd(0x3A);
    WriteDat(0x05);

    // WriteCmd(0x36);
    // WriteDat(0xC8);

    WriteCmd(0x36);
	WriteDat(0xC8);

	/*
    if(conf->direction==0)WriteDat(0xC8);
    else if(conf->direction==1)WriteDat(0x78);
    else if(conf->direction==2)WriteDat(0x08);
    else WriteDat(0xA8);
	*/

    WriteCmd(0x29);
	sys_mdelay(100);

	//lcd_clear
	lcd->chip->tft.imgblt(lcd, 0, 0, 100, 100, NULL);
	WriteCmd(0x29);
	return 0;
}

void set_address(lcd_t *lcd, int x, int y, int w, int h)
{
	int x1 = x;
	int x2 = x + w - 1;
	int y1 = y;
	int y2 = y + h - 1;

	//if(USE_HORIZONTAL==0) {
		WriteCmd(0x2a);//列地址设置
		WriteD16(x1 + 26);
		WriteD16(x2 + 26);
		WriteCmd(0x2b);//行地址设置
		WriteD16(y1 + 1);
		WriteD16(y2 + 1);
	/*}
	else if(USE_HORIZONTAL==1)
	{
		WriteCmd(0x2a);//列地址设置
		WriteDat(x1+26);
		WriteDat(x2+26);
		WriteCmd(0x2b);//行地址设置
		WriteDat(y1+1);
		WriteDat(y2+1);
		WriteCmd(0x2c);//储存器写
	}
	else if(USE_HORIZONTAL==2)
	{
		WriteCmd(0x2a);//列地址设置
		WriteDat(x1+1);
		WriteDat(x2+1);
		WriteCmd(0x2b);//行地址设置
		WriteDat(y1+26);
		WriteDat(y2+26);
		WriteCmd(0x2c);//储存器写
	}
	else
	{
		WriteCmd(0x2a);//列地址设置
		WriteDat(x1+1);
		WriteDat(x2+1);
		WriteCmd(0x2b);//行地址设置
		WriteDat(y1+26);
		WriteDat(y2+26);
		WriteCmd(0x2c);//储存器写
	}
	*/
	WriteCmd(0x2c);//储存器写
}

void imgblt(lcd_t *lcd, int x, int y, int w, int h, const void *src)
{
	int row, col;
	set_address(lcd, 100, 100, 50, 50);
	for(int row = 0; row < 52; row ++) {
		for(int col = 0; col < 52; col ++) {
			WriteD16(0xFFFF);
		}
	}
	//WriteCmd(0x2c);//储存器写
}

static int reset_spi(lcd_t*lcd)
{
	return _reset(lcd);
}

/* except sclk/mosi@spi, implicit gpio includes:
	${gpio_prefix}RS       -- data/cmd register select(1 => display data or para)
	${gpio_prefix}CS#      -- chip select(low active)
	${gpio_prefix}RES#     -- reset(low active)
	${gpio_prefix}BL       -- backlight(1 => turn on)
*/

static int wreg_spi(lcd_t*lcd, int is_cmd, int val)
{
	const st7735_priv_t *priv = (const st7735_priv_t *) lcd->priv;
	gpio_set_h(priv->gpio_rs, is_cmd ? 0 : 1);
	gpio_set_h(priv->gpio_cs, 0);
	int data = priv->spi->send(val);
	gpio_set_h(priv->gpio_cs, 1);
	gpio_set_h(priv->gpio_rs, 1);
	return data;
}

lcd_t* lcd_init_st7735s(const spi_bus_t *spi, const char *gpio_prefix)
{
	gpio_prefix = (gpio_prefix == NULL) ? "LCD" : gpio_prefix;
	static const lcd_chip_t tft = {
		.type = LCD_TYPE_TFT,
		.xres = 80,
		.yres = 160,

		.wreg  = wreg_spi,
		.reset = reset_spi,
		.ioctl = ioctl,
		.tft = {
			.imgblt = imgblt,
		}
	};

	lcd_t *lcd = lcd_init_common(&tft, sizeof(st7735_priv_t));
	st7735_priv_t *priv = (void *) lcd->priv;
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
		.freq = 16000000,
	};

	spi->init(&cfg);
	lcd_reset(lcd);
	return lcd;
}
