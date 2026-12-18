/**
 *  2022-07-20 miaofng initial version
 */

#include <intrinsics.h>
#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "linux/hashtable.h"
#include "linux/jhash.h"
#include "ulp/74hct595.h"
#include "ulp/spi.h"
#include "ulp/can.h"
#include "ulp/nvm.h"
#include "ulp/os.h"
#include "shell/cmd.h"
#include "shell/shell.h"
#include "common/bitops.h"
#include "ulp/eeprom.h"
#include "ulp/i2c.h"
#include "ulp/pwm.h"
#include "hvt.h"
#include "hvctrl.h"
#include "ulp/can.h"
#include "ch32f20x_gpio.h"
#include "ch32f20x_exti.h"
#include "ch32f20x_misc.h"
#include "ch32f20x_can.h"
#include <string.h>
#include "ulp/adc.h"

//const pwm_bus_t  *bsp_pwm = &pwm43;
static volatile int bsp_vcmp_pulsed;
static hc595_t bsp_rly_hc595;
static uint8_t bsp_rly_image[4];

static const can_bus_t *uut_can = &can2;

const adc_t *bsp_adc = &adc0;

GPIO_DECLARE_WITH_ALIAS(GPIO_AIN, PA00, AIN00, VOHM+)
GPIO_DECLARE_WITH_ALIAS(GPIO_AIN, PA01, AIN01, VOHM-)

static const adc_ch_t bsp_adc_ch_list[] = {
	{.ainx = AIN00, .gain=1.000, .name = "VOHM+"},
	{.ainx = AIN01, .gain=1.000, .name = "VOHM-"},

	{.ainx = AIN_1V2,  .gain=1.00, .name = "1V2"},
};

static const adc_cfg_t bsp_adc_cfg = {
	.vref = 2.500,
	.ibuf = 1,
	.gain = 1,
	.nr_of_ch = sizeof(bsp_adc_ch_list) / sizeof(bsp_adc_ch_list[0]),
	.ch_list = bsp_adc_ch_list,
};

GPIO_DECLARE(GPIO_PP0, PC14, LED_R)
GPIO_DECLARE(GPIO_PP0, PC15, LED_G)

GPIO_DECLARE(GPIO_AFPP, PA09, UART1_TX)
GPIO_DECLARE(GPIO_IPU , PA10, UART1_RX)

GPIO_DECLARE_WITH_ALIAS(GPIO_AFPP, PA02, UART2_TX, DMM_TX)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU , PA03, UART2_RX, DMM_RX)

GPIO_DECLARE_WITH_ALIAS(GPIO_AFPP, PB10, UART3_TX, IRT_TX)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU , PB11, UART3_RX, IRT_RX)

GPIO_DECLARE(GPIO_AFPP, PC02, UART7_TX)
GPIO_DECLARE(GPIO_IPU , PC03, UART7_RX)

GPIO_DECLARE(GPIO_AFPP, PA12, CAN1_TX)
GPIO_DECLARE(GPIO_AFIN, PA11, CAN1_RX)

GPIO_DECLARE(GPIO_AFPP, PB13, CAN2_TX)
GPIO_DECLARE(GPIO_AFIN, PB12, CAN2_RX)

//lv ctrl
#if CONFIG_BOARD_ERP == 3809
GPIO_DECLARE_INV(GPIO_PP0, PC05, LV_NRST)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PC04, LV_CTRL, LV_BOOT);
GPIO_DECLARE_INV(GPIO_IPU, PB05, LV_GOOD)
#else
GPIO_DECLARE(GPIO_PP0, PB04, LV_CTRL);
GPIO_DECLARE_INV(GPIO_IPU, PB05, LV_GOOD)
#endif

//irt i/f
GPIO_DECLARE(GPIO_PP0, PE15, IRT_EN)

/*FRONT_PANEL_I/F
J147.1    GND
J147.2    LED_EXT_B       PE1
J147.3    VDD_+3V3
J147.4    BOOT0           PB8
J147.5    LED_EXT_R       PE0
J147.6    GND
*/
GPIO_DECLARE(GPIO_IPD, PB08, BOOT0)
GPIO_DECLARE(GPIO_PP0, PE01, LED_EXT_B)
GPIO_DECLARE(GPIO_PP0, PE00, LED_EXT_R)

//dmm trig/vmcomp, default = high level
GPIO_DECLARE_INV(GPIO_PP0, PE13, DMM_TRIG)
GPIO_DECLARE_INV(GPIO_QPU, PE14, DMM_VMCP)

//hv relay ctrl
#if CONFIG_BOARD_ERP == 3809
GPIO_DECLARE(GPIO_PP1, DUMMY0, RLY_NRST) //hw error, floated
#else
GPIO_DECLARE(GPIO_PP1 , PC04, RLY_NRST)
#endif
GPIO_DECLARE(GPIO_AFPP, PA05, RLY_SCLK)
GPIO_DECLARE(GPIO_AFPP, PA07, RLY_MOSI)
GPIO_DECLARE(GPIO_PP1 , PA06, RLY_NOEN)
GPIO_DECLARE(GPIO_PP0 , PA04, RLY_CSEL)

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
		gpio_set_fast(LED_EXT_R, yes);
		break;
	case LED_EXT_G:
		gpio_set_fast(LED_EXT_B, yes);
		break;

	default:
		break;
	}
}

#define KEY_UPDAE_MS 10
#define KEY_DEBOUNCE_MS 100

static struct {
	uint32_t debounce_ms : 10; //range: 0-1024mS, for debounce purpose
	uint32_t pressed : 1;
	time_t pressed_time; //1st time pressed
} bsp_key;

static int bsp_key_status_update(void)
{
	int yes = gpio_get_fast(BOOT0);
	if(yes) {
		if(bsp_key.debounce_ms < KEY_DEBOUNCE_MS) bsp_key.debounce_ms += KEY_UPDAE_MS;
		else { //pressed now?
			if(!bsp_key.pressed) {
				bsp_key.pressed_time = time_get(0);
				bsp_key.pressed = 1;
			}
		}
	}
	else {
		if(bsp_key.debounce_ms > KEY_UPDAE_MS) bsp_key.debounce_ms -= KEY_UPDAE_MS;
		else { //released now?
			if(bsp_key.pressed) {
				bsp_key.pressed = 0;
				bsp_key.pressed_time = 0;
			}
		}
	}

	return KEY_UPDAE_MS;
}

/*return 0 in case of not pressed,
else return mS in pressed state*/
int bsp_key_is_pressed(void)
{
	int ms = bsp_key.pressed ? time_expired(bsp_key.pressed_time) : 0;
	return ms;
}

void bsp_ehv_allow(int yes)
{
	gpio_set_fast(IRT_EN, yes ? 1 : 0);
}

/*vcmp pulse width is about 2uS*/
void EXTI15_10_IRQHandler(void)
{
	EXTI_ClearITPendingBit(EXTI_Line14); //PE14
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

void bsp_rly_execute(void)
{
	hc595_write_and_latch(
		&bsp_rly_hc595,
		bsp_rly_image,
		sizeof(bsp_rly_image)
	);
	hc595_out_enable(&bsp_rly_hc595, 1);
}

void bsp_rly_switch(int line, int yes)
{
	if(line < IRC_HVRLY_NR) {
		int idx_hvx = (line << 1) + 0;
		int idx_hvy = (line << 1) + 1;
		if(yes) {
			bit_set(idx_hvy, bsp_rly_image);
			bit_clr(idx_hvx, bsp_rly_image);
		}
		else {
			bit_set(idx_hvx, bsp_rly_image);
			bit_clr(idx_hvy, bsp_rly_image);
		}
	}
}

void bsp_rly_reset_all(void)
{
	memset(bsp_rly_image, 0x00, sizeof(bsp_rly_image));
}

void bsp_rly_block_all(void)
{
	for(int line = 0; line < IRC_HVRLY_NR; line ++) {
		int idx_hvx = (line << 1) + 0;
		bit_clr(idx_hvx, bsp_rly_image);
	}
}

void bsp_rly_cut_all(void)
{
	for(int line = 0; line < IRC_HVRLY_NR; line ++) {
		int idx_hvy = (line << 1) + 1;
		bit_clr(idx_hvy, bsp_rly_image);
	}
}

//connect all hv lines to slot matrix
void bsp_rly_pass_all(void)
{
	for(int line = 0; line < IRC_HVRLY_NR; line ++) {
		bsp_rly_switch(line, 0);
	}
}

#if CONFIG_BOARD_ERP == 3809
//exit lv mcu from reset state
static int bsp_lv_start(void)
{
	gpio_set("LV_BOOT", 0);
	gpio_set("LV_NRST", 1);
}
#endif

void bsp_init(void)
{
	bsp_rly_hc595.spi = &spi1;
	bsp_rly_hc595.gpio_stcp = GPIO_HANDLE(RLY_CSEL);
	bsp_rly_hc595.gpio_noen = GPIO_HANDLE(RLY_NOEN);
	bsp_rly_hc595.gpio_nrst = GPIO_NONE; //GPIO_HANDLE(RLY_NRST);
	//gpio_hc595_init(&bsp_rly_hc595, &bsp_rly_image, sizeof(bsp_rly_image));
	hc595_init(&bsp_rly_hc595);

	//uut_can
	can_cfg_t cfg = CAN_CFG_DEF;
	cfg.baud = CAN_BAUD;
	uut_can->init(&cfg);
	can_cmd = uut_can;

	adc_cmd = bsp_adc;
	bsp_adc->init(&bsp_adc_cfg);

#if CONFIG_BOARD_ERP == 3809
	/*add delay to avoid lv&main mcu power sequence issue(
	if main mcu power-on later than lv, lv mcu will goes
	to isp state*/
	sys_alarm(100, bsp_lv_start);
#endif
	sys_alarm(KEY_UPDAE_MS, bsp_key_status_update);
}

void bsp_update(void)
{
}

//dump slot relay status
static void bsp_rly_dump(void)
{
	uint8_t *image = bsp_rly_image;
	for(int line = 0; line < IRC_HVRLY_NR; line ++) {
		int idx_hvx = (line << 1) + 0;
		int idx_hvy = (line << 1) + 1;
		int hvx = bit_get(idx_hvx, image);
		int hvy = bit_get(idx_hvy, image);
		if(hvx | hvy) {
			printf("hvrly#%02d: hvx = %c, hvy = %c\n",
				CMD_SHIFT(line),
				hvx ? 'y':'n',
				hvy ? 'y':'n'
			);
		}
	}
}

#include "shell/cmd.h"
static int cmd_bsp_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"bsp dump             dump ehv relay status\n"
		"bsp trig 3 [5]       trig the dmm 3 times interval 5mS\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_DUMP,
		CMD_TRIG,
	};

	static const char *cmd_list[] = {"dump", "trig"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_DUMP:
		bsp_rly_dump();
		return 0;
	case CMD_TRIG:
		sys_verify(argc > 2);
		{
			int n, mS = 5;
			sys_verify(!xtoi(argv[2], &n));
			sys_verify(n > 0);
			if(argc > 3) {
				sys_verify(!xtoi(argv[3], &mS));
				sys_verify(mS >= 0);
			}
			for(int i = 0; i < n; i ++) {
				bsp_dmm_trig(mS);
			}
		}
		break;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_bsp = {"bsp", cmd_bsp_func, "bsp debug cmds"};
DECLARE_SHELL_CMD(cmd_bsp)
