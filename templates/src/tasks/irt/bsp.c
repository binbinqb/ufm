/**
 *  bsp.c
 *  for new irc board core mcu
 *  2021-06-24 miaofng initial version
 */

#include <intrinsics.h>
#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "shell/cmd.h"
#include "ulp/nvm.h"
#include "stm32f1xx.h"
#include "irc.h"
#include <string.h>

#include "ulp/can.h"
#include "ulp/i2c.h"
#include "ulp/lcd.h"
#include "ulp/uart.h"
#include "ulp/console.h"
#include "stm32f1xx_ll_exti.h"

static lcd_t *bsp_lcd = NULL;
static time_t bsp_slot_lost_timer[IRT_SLOT_MAX];
irt_echo_t bsp_slot_echo[IRT_SLOT_MAX];
int bsp_slot_lost; //card no echo @ping
int bsp_slot_fail; //ecode != 0 in echo
int bsp_slot_diag; //diag == 1 in echo
static volatile int bsp_vcmp_pulsed;

//dump
irt_dump_t bsp_dump;
uint8_t bsp_dump_image[IRT_SLOT_ROWS*IRT_SLOT_COLS/8];

//led
GPIO_DECLARE(GPIO_PP0, PA00, LED_R)
GPIO_DECLARE(GPIO_PP0, PA01, LED_G)

//hv/lv/is ctrl&good
GPIO_DECLARE(GPIO_PP0, PC14, HV_CTRL)
GPIO_DECLARE(GPIO_IPD, PC15, HV_GOOD)
GPIO_DECLARE(GPIO_PP0, PB00, LV_CTRL)
GPIO_DECLARE(GPIO_IPD, PB01, LV_GOOD)
GPIO_DECLARE(GPIO_PP0, PB08, IS_CTRL)
GPIO_DECLARE(GPIO_IPD, PB09, IS_GOOD)

//dmm trig/vmcomp, default = high level
GPIO_DECLARE_INV(GPIO_PP0, PB03, DMM_TRIG)
GPIO_DECLARE_INV(GPIO_QPU, PB04, DMM_VMCP)

//uart1-3
GPIO_DECLARE(GPIO_AFPP, PA09, UART1_TXD)
GPIO_DECLARE(GPIO_AFIN, PA10, UART1_RXD)
GPIO_DECLARE(GPIO_AFPP, PA02, UART2_TXD) //@hv/lv/is
GPIO_DECLARE(GPIO_AFIN, PA03, UART2_RXD)
//GPIO_DECLARE(GPIO_AFPP, PB10, UART3_TXD) //@485
//GPIO_DECLARE(GPIO_AFIN, PB11, UART3_RXD)

GPIO_DECLARE(GPIO_PP0, PA08, LE_DE)
GPIO_DECLARE(GPIO_PP1, PB10, LE_TX) //@485
GPIO_DECLARE(GPIO_IPU, PB11, LE_RX)

//can bus
GPIO_DECLARE(GPIO_AFPP, PA12, CAN_TX)
GPIO_DECLARE(GPIO_AFIN, PA11, CAN_RX)

/*isp_y should at irc_is not main mcu!!!*/
#if CONFIG_BOARD_ERP == 3664
GPIO_DECLARE(GPIO_PP0, PC09, ISP_Y)
#endif

static const can_bus_t *bsp_can = &can1;
static uart_bus_t *bsp_uart_dps = &uart2;
//static uart_bus_t *bsp_uart_485 = &uart3;

/*vcmp pulse width is about 2uS*/
void EXTI4_IRQHandler(void)
{
	//uint32_t flag = LL_EXTI_ReadFlag_0_31(LL_EXTI_LINE_4);
	LL_EXTI_ClearFlag_0_31(LL_EXTI_LINE_4);
	bsp_vcmp_pulsed = 1;
}

int bsp_dmm_trig(int timeout_ms)
{
	int ecode = -1;

	/*note: vcmp pulse may comes before TRIG=0
	so we must reset it before TRIG=1*/
	bsp_vcmp_pulsed = 0;

	gpio_set_fast(DMM_TRIG, 1);
	//sys_mdelay(1);
	gpio_set_fast(DMM_TRIG, 0);

	if(timeout_ms > 0) {
		time_t deadline = time_get(timeout_ms);
		while(!bsp_vcmp_pulsed) {
			sys_update();
			sys_verify(time_left(deadline) > 0);
		}
	}

	ecode = 0;
error:
	return ecode;
}

int bsp_can_send(const can_msg_t *msg)
{
	int ecode = -1;
	time_t deadline = time_get(100);
	while(bsp_can->send(msg)) {
		if(time_left(deadline) < 0) {
			break;
		}
	}

	sys_verify(time_left(deadline) >= 0);
	ecode = 0;
error:
	if(ecode) sys_ecode = IRT_E_CAN;
	return ecode;
}


void bsp_can_isr_on_rx(const can_bus_t *can, can_msg_t *msg)
{
	switch(msg->id) {
	case CAN_ID_DUMP0:
		sys_verify(msg->dlc == sizeof(bsp_dump));
		memcpy(&bsp_dump, msg->data, sizeof(bsp_dump));
		break;
	case CAN_ID_DUMP1:
		memcpy(&bsp_dump_image[0], msg->data, msg->dlc);
		break;
	case CAN_ID_DUMP2:
		memcpy(&bsp_dump_image[8], msg->data, msg->dlc);
		break;
	default: {
		int slot = CAN_ID2SLOT(msg->id);
		sys_verify((slot >= 0) && (slot < IRT_SLOT_MAX));
		memcpy(&bsp_slot_echo[slot], msg->data, sizeof(irt_echo_t));
		if(bsp_slot_echo[slot].ecode) bsp_slot_fail |= (1 << slot);
		else bsp_slot_fail &= ~(1 << slot);

		//lost detection
		bsp_slot_lost &= ~(1 << slot);
		bsp_slot_lost_timer[slot] = time_get(IRT_LOST_MS);
	}
	break;
	}

error:
	return;
}

void bsp_init(void)
{
	bsp_rut_init();
	bsp_lcd = oled_ssd1306.init(&i2cs);
	//lcd_ioctl(bsp_lcd, LCD_IOCTL_BUS_SPEED, 200000);

	uart_cfg_t uart_cfg = UART_CFG_DEF;
	uart_cfg.baud = BAUD_115200;
	bsp_uart_dps->init(&uart_cfg);

	can_cmd = bsp_can;
	can_cfg_t can_cfg = CAN_CFG_DEF;
	can_cfg.baud = 500000;
	bsp_can->init(&can_cfg);
	bsp_can->ioctl(CAN_IOCTL_ISR_RX0, bsp_can_isr_on_rx);
	NVIC_EnableIRQ(EXTI4_IRQn); //VCMP

	memset(bsp_slot_echo, 0x00, sizeof(bsp_slot_echo));
	bsp_slot_lost = -1;
	bsp_slot_fail = 0;
	for(int slot = 0; slot < IRT_SLOT_MAX; slot ++) {
		bsp_slot_lost_timer[slot] = time_get(IRT_LOST_MS);
	}
}

void bsp_update(void)
{
	//lost???
	bsp_rut_update();
	for(int slot = 0; slot < IRT_SLOT_MAX; slot ++) {
		if(bsp_slot_lost_timer[slot]) {
			if(time_left(bsp_slot_lost_timer[slot]) < 0) {
				bsp_slot_lost_timer[slot] = 0;
				bsp_slot_lost |= 1 << slot;
			}
		}
	}

	if(bsp_uart_dps->poll() > 0) {
		if(!shell_is_muted(NULL))
			printf("\n$");

		while(bsp_uart_dps->poll() > 0) {
			int c = bsp_uart_dps->recv();
			console_putchar(c);
			if(c == '\n') {
				if(!shell_is_muted(NULL)) {
					printf("$");
				}
			}
		}
	}
}

int bsp_dps_init(void)
{
	printf("================LV================\n");
	uart_puts(bsp_uart_dps, "lv*RST\n");
	sys_mdelay(100);
	printf("================HV================\n");
	uart_puts(bsp_uart_dps, "hv*RST\n");
	sys_mdelay(100);
	printf("================IS================\n");
	uart_puts(bsp_uart_dps, "is*RST\n");
	sys_mdelay(100);
	return 0;
}

void bsp_oled_show_logo(void)
{
	rect_t region0, region1, region2;

	lcd_reset(bsp_lcd);
	lcd_get_screen(bsp_lcd, &region0);
	lcd_get_screen(bsp_lcd, &region1);
	lcd_get_screen(bsp_lcd, &region2);
	int yres = region0.h;
	region0.h = yres / 2; //region for line0
	region1.h = yres / 4; //region for line1
	region1.y = yres / 2;
	region2.h = yres / 4;
	region2.y = region1.y + region1.h;

	lcd_ioctl(bsp_lcd, LCD_IOCTL_FONT, (int) &font_asc24x12);
	lcd_puts_in_rect(bsp_lcd, &region0, "PET512AA");
	lcd_ioctl(bsp_lcd, LCD_IOCTL_FONT, (int) &font_asc16x08);
	char str[16];
	sprintf(str, "%04d", CONFIG_BOARD_ERP);
	lcd_puts_in_rect(bsp_lcd, &region1, str);
	lcd_puts_in_rect(bsp_lcd, &region2, "www.ulicar.com");
}

void bsp_oled_show_error(int ecode, const char *emsg)
{
	/*note: @font_asc16x08
	128*64 will show at most 16 char each line
	*/
	#define LINE_SIZE (16+1)
	rect_t region0, region1, region2, region3;
	char line[LINE_SIZE];

#if 0
	lcd_reset(bsp_lcd);
	lcd_get_screen(bsp_lcd, &region0);
	lcd_get_screen(bsp_lcd, &region1);
	region0.h >>= 1; //region for line0
	region1.y = region0.h; //region for line1
	region1.h = region0.h;
	lcd_ioctl(bsp_lcd, LCD_IOCTL_FONT, (int) &font_asc24x12);
	//snprintf(line, LINE_SIZE, "Err: %d", sys_ecode);
	snprintf(line, LINE_SIZE, "Err: %d", ecode);
	lcd_puts_in_rect(bsp_lcd, &region0, line);

	snprintf(line, LINE_SIZE, "E_%s", emsg);
	lcd_ioctl(bsp_lcd, LCD_IOCTL_FONT, (int) &font_asc16x08);
	lcd_puts_in_rect(bsp_lcd, &region1, line);
#else
	lcd_reset(bsp_lcd);
	lcd_get_screen(bsp_lcd, &region0);
	lcd_get_screen(bsp_lcd, &region1);
	lcd_get_screen(bsp_lcd, &region2);
	lcd_get_screen(bsp_lcd, &region3);

	int yres = region0.h;
	region0.h = yres / 3;
	region1.h = yres / 3;
	region2.h = yres / 3;
	region3.h = yres / 3;

	region1.y = region0.y + region0.h;
	region2.y = region1.y + region1.h;
	region3.y = region2.y + region2.h;

	//line0
	snprintf(line, LINE_SIZE, "ERROR :(");
	lcd_puts_in_rect(bsp_lcd, &region0, line);

	//line1
	snprintf(line, LINE_SIZE, "%d", ecode);
	lcd_puts_in_rect(bsp_lcd, &region1, line);

	//line2
	snprintf(line, LINE_SIZE, "E_%s", emsg);
	lcd_puts_in_rect(bsp_lcd, &region2, line);
#endif
}

//@callback@cmd_not_available
int cmd_na_func(int argc, char *argv[])
{
	int matched = 0;
	matched |= !strncmp(argv[0], "hv", 2);
	matched |= !strncmp(argv[0], "lv", 2);
	matched |= !strncmp(argv[0], "is", 2);
	if(matched) {
		//unsupported cmd? redirect to aux mcu
		//cmd_error(CMD_ERR_NCMD);
		for(int i = 0; i < argc; i ++) {
			uart_puts(bsp_uart_dps, argv[i]);
			bsp_uart_dps->send(' ');
		}
		bsp_uart_dps->send('\r');
		bsp_uart_dps->send('\n');
	}
	else {
		cmd_error(CMD_ERR_NCMD);
	}
	return 0;
}
