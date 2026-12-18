/**
 *  \file test.c
 *  \brief Brief description
 */

#include <intrinsics.h>
#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "shell/cmd.h"
#include "ulp/nvm.h"
#include "stm32f1xx.h"

static int test __nvm = 9999;

GPIO_DECLARE(GPIO_PP0, PA05, LED_G)

#if CONFIG_CONSOLE_UART2 == 1
GPIO_DECLARE(GPIO_AFPP, PA02, UART2_TX)
GPIO_DECLARE(GPIO_AFIN, PA03, UART2_RX)
#endif

#if CONFIG_I2C_PINMAP_GPIO == 1
GPIO_DECLARE(GPIO_OD1, PC00, I2CS_SCL) //CN7.38
GPIO_DECLARE(GPIO_OD1, PC01, I2CS_SDA) //CN7.36
#endif

#include "ulp/i2c.h"
#include "ulp/lcd.h"

lcd_t *lcd = NULL;

void main(void)
{
	sys_init();
	__enable_interrupt();
	printf("test = %d\n", test);

/* for udelay test
	GPIOC->BRR = 0x01;
	udelay(5); //370nS
	GPIOC->BSRR = 0x01;

	GPIOC->BRR = 0x01;
	udelay(10);
	GPIOC->BSRR = 0x01;

	GPIOC->BRR = 0x01;
	udelay(15);
	GPIOC->BSRR = 0x01;
*/

	lcd_t *lcd = oled_ssd1306.init(&i2cs);
	lcd_ioctl(lcd, LCD_IOCTL_BUS_SPEED, 200000);

#if 0
	lcd_reset(lcd);
	lcd_puts(lcd, 0, 0, "duoduo 1234567");
	lcd_puts(lcd, 0, 32, "is Pig!");
	lcd_setpixel(lcd, 32, 32);
	//lcd_line(lcd, 0, 0, 64, 32);
#endif

	rect_t region0, region1, region2;
	lcd_reset(lcd);
	lcd_get_screen(lcd, &region0);
	lcd_get_screen(lcd, &region1);
	region0.h >>= 1; //region for line0
	region1.y = region0.h; //region for line1
	region1.h = region0.h;
	lcd_ioctl(lcd, LCD_IOCTL_FONT, (int) &font_asc24x12);
	lcd_puts_in_rect(lcd, &region0, "Err: -05");
	lcd_ioctl(lcd, LCD_IOCTL_FONT, (int) &font_asc16x08);
	lcd_puts_in_rect(lcd, &region1, "DMM_HANDSHAKE");

	lcd_reset(lcd);
	lcd_get_screen(lcd, &region0);
	lcd_get_screen(lcd, &region1);
	lcd_get_screen(lcd, &region2);
	int yres = region0.h;
	region0.h = yres / 2; //region for line0
	region1.h = yres / 4; //region for line1
	region1.y = yres / 2;
	region2.h = yres / 4;
	region2.y = region1.y + region1.h;

	lcd_ioctl(lcd, LCD_IOCTL_FONT, (int) &font_asc24x12);
	lcd_puts_in_rect(lcd, &region0, "PET512AA");
	lcd_ioctl(lcd, LCD_IOCTL_FONT, (int) &font_asc16x08);
	char str[16];
	sprintf(str, "%04d", CONFIG_BOARD_ERP);
	lcd_puts_in_rect(lcd, &region1, str);
	lcd_puts_in_rect(lcd, &region2, "www.ulicar.com");

#if 0
	int x = 0;
	lcd_reset(lcd);
	for(int i = 0; i < font_list_size; i ++) {
		const font_t *font = font_list[i];
		lcd_ioctl(lcd, LCD_IOCTL_FONT, (int) font);
		lcd_puts(lcd, x, 0, "A");
		x += font->w << 1;
	}
#endif


	while(1) {
		sys_update();
	}
}

static int cmd_test_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"test nvm [5]             test nvm storage\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_NVM,
	};

	const char *cmd_list[] = {
		"nvm",
	};

	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;
	int val;

	switch(cmd) {
	case CMD_NVM:
		if(argc > 2) {
			sys_verify(sscanf(argv[2], "%d", &val) == 1);
			test = val;
		}
		printf("<%+d, nvm test\n", test);
		return 0;
	default:
		sys_verify(1 == 0);
		break;
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

const cmd_t cmd_test = {"test", cmd_test_func, "test cmds"};
DECLARE_SHELL_CMD(cmd_test)
