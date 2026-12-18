/**
 *  2022-07-20 miaofng initial version
 */

#include <intrinsics.h>
#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "linux/hashtable.h"
#include "linux/jhash.h"
#include "ulp/pca955x.h"
#include "ulp/spi.h"
#include "ulp/can.h"
#include "ulp/nvm.h"
#include "ulp/os.h"
#include "shell/cmd.h"
#include "shell/shell.h"
#include "ls.h"
#include "common/bitops.h"
#include "ulp/eeprom.h"
#include "ulp/i2c.h"
#include "ulp/pwm.h"
#include "ch32f20x_gpio.h"
#include "ch32f20x_exti.h"
#include "ch32f20x_misc.h"
#include "ch32f20x_can.h"

#include "ulp/pca9545.h"
#include "ulp/ltr381.h"

static const uart_bus_t *ls_uart_scanner = &uart2;
static const pwm_bus_t *bsp_pwm = &pwm41;
static const spi_bus_t *bsp_spi = &spi1;
static int bsp_grbs[LS_N + 1];
static char bsp_grbs_changed = 0;

#define bsp_i2c (&i2c2)
static const pca9545_t bsp_pca0 = {
	.bus = bsp_i2c,
	.idx = 0,
};

static const pca9545_t bsp_pca1 = {
	.bus = bsp_i2c,
	.idx = 1,
};

//sys
GPIO_DECLARE(GPIO_PP0, PC14, LED_R)
GPIO_DECLARE(GPIO_PP0, PC15, LED_G)

GPIO_DECLARE(GPIO_AFPP, PA09, UART1_TX)
GPIO_DECLARE(GPIO_IPU , PA10, UART1_RX)

//barcode scanner i/f
GPIO_DECLARE_WITH_ALIAS(GPIO_AFPP, PA02, UART2_TX, SCAN_TXD)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU , PA03, UART2_RX, SCAN_RXD)

static int bsp_gpio_scan_trig_on_set(int gpio, int yes);
GPIO_DECLARE_INV_WITH_CB(GPIO_OD0, PB12, SCAN_TRIG, bsp_gpio_scan_trig_on_set)

//lighting led i/f
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PA08, HVEN, SAFE#)
GPIO_DECLARE(GPIO_AFPP, PB06, PWM41)

//ws2812 i/f
GPIO_DECLARE_WITH_ALIAS(GPIO_AFPP, PA07, SPI1_MOSI, WS2812_DI)

//sensor i/f
GPIO_DECLARE_WITH_ALIAS(GPIO_AFOD, PB10, I2C2_SCL, PCA_SCL)
GPIO_DECLARE_WITH_ALIAS(GPIO_AFOD, PB11, I2C2_SDA, PCA_SDA)
GPIO_DECLARE(GPIO_PP1, PB13, PCA_NRST)
GPIO_DECLARE(GPIO_IPU, PB14, PCA_NIRQ)

//Y10-17
//GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P17, Y10, RL)
//GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P16, Y11, GL)
//GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P15, Y12, YL)

static int bsp_gpio_scan_trig_on_clr(void)
{
	gpio_set_fast(SCAN_TRIG, 0);
	return 0;
}

static int bsp_gpio_scan_trig_on_set(int gpio, int yes)
{
	if(yes) sys_alarm(500, bsp_gpio_scan_trig_on_clr);
	else sys_alarm_cancel(bsp_gpio_scan_trig_on_clr);
	return 0;
}

static void bsp_lightning(int yes)
{
	int brightness = ls_disp_danger > 10 ? ls_disp_danger : 10;
	bsp_pwm->set(yes ? brightness : 0);
}

void led_hwSetStatus(led_t led, led_status_t status)
{
	int yes = (status == LED_ON) ? 1 : 0;
	switch(led) {
	case LED_SYS:
		gpio_set_fast(LED_G, yes);
		break;
	case LED_ERR:
		gpio_set_fast(LED_R, yes);
		break;
	case LED_EXT_R:
		bsp_lightning(yes);
		break;
	default:
		break;
	}
}

void __sys_init(void)
{
}

void bsp_gram_set(int idx, const color_t *rgb)
{
	int grb = WS2812_G(rgb->g) | WS2812_R(rgb->r) | WS2812_B(rgb->b);
	sys_assert(idx < LS_N);
	if(bsp_grbs[idx] != grb) {
		bsp_grbs[idx] = grb;
		bsp_grbs_changed = 10;
	}
}

int bsp_show(void)
{
	/*forced refresh over 10mS*10 = 100mS
	to avoid ws2812 hw display bug*/
	bsp_grbs_changed ++;

	if(bsp_grbs_changed >= 10) {
		bsp_grbs_changed = 0;
		ws2812_show(bsp_spi, bsp_grbs, sizeof(bsp_grbs)/sizeof(bsp_grbs[0]));
	}
	return 10;
}

/*ch := 0~7 or -1 to turn off all*/
int bsp_select(int ch)
{
	int ecode = -1;
	int ch_list = (ch >= 0) ? (1 << ch) : 0x00;

	gpio_set_fast(PCA_NRST, 0);
	gpio_set_fast(PCA_NRST, 1);
	sys_verify(!pca9545_set(&bsp_pca0, (ch_list >> 0) & 0x0F));
	sys_verify(!pca9545_set(&bsp_pca1, (ch_list >> 4) & 0x0F));
	ecode = 0;
error:
	return ecode;
}

int bsp_pca_poll(int *ch_list)
{
	int ecode = -1;
	int ch_list0, ch_list1;

	sys_verify(!pca9545_poll(&bsp_pca0, &ch_list0));
	sys_verify(!pca9545_poll(&bsp_pca1, &ch_list1));
	*ch_list = (ch_list1 << 4) | ch_list0;

	ecode = 0;
error:
	return ecode;
}

void bsp_scan(void)
{
	uart_flush(ls_uart_scanner);
	gpio_set_fast(SCAN_TRIG, 1);
}

void bsp_init(void)
{
	//>100khz waveform distorted to triangular wave
	bsp_i2c->init(100000);

	if(pca9545_set(&bsp_pca0, 0)) {
		sys_error("pca9545#0 is lost!\n");
	}

	if(pca9545_set(&bsp_pca1, 0)) {
		sys_error("pca9545#1 is lost!\n");
	}

	for(int i = 0; i < 8; ) {
		printf("ltr#%d init ..\n", i);
		if(bsp_select(i)) {
			sys_error("pca9545 not resp!\n", i);
		}
		else {
			if(ltr381_init(bsp_i2c)) {
				sys_error("ltr381#%d is lost!\n", i);
			}
			else {
				i ++;
			}
		}
	}

	bsp_select(0);

	//scanner i/f
	uart_cmd = ls_uart_scanner;
	uart_init(ls_uart_scanner, 115200, "");

	//danger indicator
	pwm_cfg_t pwm_cfg = {.hz = 10000, .fs = 1000};
	bsp_pwm->init(&pwm_cfg);

	//ws2812
	ws2812_init(bsp_spi);
	ws2812_debug = bsp_spi;
	sys_alarm(10, bsp_show);

	//GPIO_PinRemapConfig(GPIO_Remap1_CAN1, ENABLE);

	//CFB, for overcurrent/short circuit protection
	/*
	NVIC_InitTypeDef NVIC_InitStructure = {0};
	NVIC_InitStructure.NVIC_IRQChannel = EXTI15_10_IRQn;
	NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = SYS_PRIORITY_DEF;
	NVIC_InitStructure.NVIC_IRQChannelSubPriority = SYS_PRIORITY_DEF;
	NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
	NVIC_Init(&NVIC_InitStructure);
	*/
}

void bsp_update(void)
{
	int hven = gpio_get_fast(HVEN);
	if(hven) led_y(LED_EXT_R);
	else {
		if(cpd_status == STATUS_BUSY) led_f(LED_EXT_R);
		else led_n(LED_EXT_R);
	}
}

//for over-current/short circuit protection
/*
void EXTI15_10_IRQHandler(void)
{
	sys_alarm(0, iox_report_status);
	EXTI_ClearITPendingBit(EXTI_Line15);
}
*/
