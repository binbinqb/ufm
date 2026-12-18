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
#include "ulp/adc.h"
#include "pdplc.h"

const can_bus_t *bsp_can = &can1;
const adc_t *bsp_adc = &adc0;

#define NR_OF_PWM (sizeof(bsp_pwm_list)/sizeof(bsp_pwm_list[0]))
#define bsp_pwm_vbat bsp_pwm_list[0]
const pwm_bus_t *bsp_pwm_list[] = {
	&pwm44, /*vbat*/
	&pwm43, /*eload1*/
	&pwm42, /*eload2*/
	&pwm41, /*eload3*/
};

float bsp_vbat_vset = -1.0;
int bsp_vbat_duty;
int bsp_ridx = 0;

GPIO_DECLARE(GPIO_AFPP, PA09, UART1_TX)
GPIO_DECLARE(GPIO_IPU , PA10, UART1_RX)

//GPIO_DECLARE(GPIO_PP1, P, BUCK_OFF)
GPIO_DECLARE(GPIO_PP0, PE08, EN_VLL)
GPIO_DECLARE(GPIO_PP0, PE10, EN_VBAT)
GPIO_DECLARE(GPIO_PP0, PE09, EN_QBAT)
GPIO_DECLARE(GPIO_PP0, PE07, EN_RBAT)

GPIO_DECLARE(GPIO_PP0, PC11, ELD1_R1K)
GPIO_DECLARE(GPIO_PP1, PC12, ELD1_OFF)
GPIO_DECLARE(GPIO_PP0, PA15, ELD2_R1K)
GPIO_DECLARE(GPIO_PP1, PC10, ELD2_OFF)
GPIO_DECLARE(GPIO_PP0, PB05, ELD3_R1K)
GPIO_DECLARE(GPIO_PP1, PE00, ELD3_OFF)

GPIO_DECLARE_WITH_ALIAS(GPIO_AFPP, PB06, TIM4_1, ELD3_PWM)
GPIO_DECLARE_WITH_ALIAS(GPIO_AFPP, PB07, TIM4_2, ELD2_PWM)
GPIO_DECLARE_WITH_ALIAS(GPIO_AFPP, PB08, TIM4_3, ELD1_PWM)
GPIO_DECLARE_WITH_ALIAS(GPIO_AFPP, PB09, TIM4_4, VBAT_PWM)

GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PB04, USB1E, K00)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PB03, USB2E, K01)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PD07, USB3E, K02)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PD06, USB1 , K03)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PD05, USB2 , K04)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PD04, USB3 , K05)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PD03, USB2C, K06)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PD02, USB3C, K07)

GPIO_DECLARE_WITH_ALIAS(GPIO_AIN, PA00, AIN00, ILD1) //0-10A
GPIO_DECLARE_WITH_ALIAS(GPIO_AIN, PA01, AIN01, VBUCK)
GPIO_DECLARE_WITH_ALIAS(GPIO_AIN, PA02, AIN02, VRTD)
GPIO_DECLARE_WITH_ALIAS(GPIO_AIN, PA03, AIN03, VLD3)
GPIO_DECLARE_WITH_ALIAS(GPIO_AIN, PA04, AIN04, VLD2)
GPIO_DECLARE_WITH_ALIAS(GPIO_AIN, PA05, AIN05, VLD1)
GPIO_DECLARE_WITH_ALIAS(GPIO_AIN, PA06, AIN06, VIDX)
GPIO_DECLARE_WITH_ALIAS(GPIO_AIN, PA07, AIN07, IBAT) //0-10A

GPIO_DECLARE_WITH_ALIAS(GPIO_AIN, PC04, AIN14, VBAT)
GPIO_DECLARE_WITH_ALIAS(GPIO_AIN, PC05, AIN15, I0BAT) //0-150mA
GPIO_DECLARE_WITH_ALIAS(GPIO_AIN, PB00, AIN08, IQBAT) //0-1.5mA
GPIO_DECLARE_WITH_ALIAS(GPIO_AIN, PB01, AIN09, IRBAT) //0-2.5mA
GPIO_DECLARE_WITH_ALIAS(GPIO_AIN, PC02, AIN12, ILD3)
GPIO_DECLARE_WITH_ALIAS(GPIO_AIN, PC03, AIN13, ILD2)

static const adc_ch_t bsp_adc_ch_list[] = {
	{.ainx = AIN00, .gain=4.000, .name = "ILD1"}, //i = vadc / 50 / 5mR = vadc * 4
	{.ainx = AIN13, .gain=4.000, .name = "ILD2"},
	{.ainx = AIN12, .gain=4.000, .name = "ILD3"},
	{.ainx = AIN05, .gain=11.00, .name = "VLD1"}, //v = vadc * 1.1M / 0.1M
	{.ainx = AIN04, .gain=11.00, .name = "VLD2"},
	{.ainx = AIN03, .gain=11.00, .name = "VLD3"},
	{.ainx = AIN14, .gain=11.00, .name = "VBAT"}, //10K+1K
	{.ainx = AIN07, .gain=4.000, .name = "IBAT"}, //5mR * 50@G

	{.ainx = AIN06, .gain=1.000, .name = "VIDX"},
	{.ainx = AIN02, .gain=1.000, .name = "VRTD"},
	{.ainx = AIN01, .gain=11.00, .name = "VBUCK"}, //10K+1K
	{.ainx = AIN09, .gain=0.001, .name = "IRBAT"}, //i = vadc / 1K
	{.ainx = AIN15, .gain=0.060, .name = "I0BAT"}, //i = vadc / 50 / (1R/3) = vadc * 0.06
	{.ainx = AIN08, .gain=6.06e-4, .name = "IQBAT"}, //i = vadc / 50 / 33R = vadc * 0.0060606..

	{.ainx = AIN_1V2,  .gain=1.00, .name = "1V2"},
};

static const adc_cfg_t bsp_adc_cfg = {
	.vref = 2.500,
	.ibuf = 1,
	.gain = 1,
	.nr_of_ch = sizeof(bsp_adc_ch_list) / sizeof(bsp_adc_ch_list[0]),
	.ch_list = bsp_adc_ch_list,
};

//idx := 0/1/2
int bsp_load_set_curr(int idx, float i)
{
	static const int gpio_list_eldx_off[] = {
		GPIO_HANDLE(ELD1_OFF),
		GPIO_HANDLE(ELD2_OFF),
		GPIO_HANDLE(ELD3_OFF),
	};

	int duty = (int)(i * 1000 / BSP_ELD_IMAX);
	bsp_pwm_list[idx + 1]->set(duty);
	gpio_set_h(gpio_list_eldx_off[idx], (duty > 0) ? 0 : 1);
	return 0;
}

/*mode := "uuu" or "ucu" or "euu" or ...
u => usb
c => c+ or c-
e => external
x => disconnect
- => ignore, keep old settings
seq := "123"
*/
int bsp_load_set_input(const char *mode)
{
	if(mode[0] != '-') {
		gpio_set_fast(USB1 , (tolower(mode[0]) == 'u') ? 1 : 0);
		gpio_set_fast(USB1E, (tolower(mode[0]) == 'e') ? 1 : 0);
	}

	if(mode[1] != '-') {
		gpio_set_fast(USB2 , (tolower(mode[1]) == 'u') ? 1 : 0);
		gpio_set_fast(USB2C, (tolower(mode[1]) == 'c') ? 1 : 0);
		gpio_set_fast(USB2E, (tolower(mode[1]) == 'e') ? 1 : 0);
	}

	if(mode[2] != '-') {
		gpio_set_fast(USB3 , (tolower(mode[2]) == 'u') ? 1 : 0);
		gpio_set_fast(USB3C, (tolower(mode[2]) == 'c') ? 1 : 0);
		gpio_set_fast(USB3E, (tolower(mode[2]) == 'e') ? 1 : 0);
	}

	return 0;
}

int bsp_vbat_set_mode(uut_power_mode_t mode)
{
	int ecode = -1;
	gpio_set_fast(EN_VBAT, 0);
	gpio_set_fast(EN_QBAT, 0);
	gpio_set_fast(EN_RBAT, 0);
	gpio_set_fast(EN_VLL , 0);
	switch(mode) {
	case UUT_PMOD_RUN:
		gpio_set_fast(EN_VBAT, 1);
		break;
	case UUT_PMOD_IQZ:
	case UUT_PMOD_IDL:
		gpio_set_fast(EN_QBAT, 1);
		break;
	case UUT_PMOD_REV:
		gpio_set_fast(EN_RBAT, 1);
		break;
	case UUT_PMOD_OFF:
		break;
	default:
		sys_verify(1 == 0);
	}

	ecode = 0;
error:
	return ecode;
}

int bsp_vbat_set_volt(float v)
{
	bsp_vbat_duty = (int)(v * 1000 / BSP_BAT_VMAX);
	bsp_vbat_duty = (bsp_vbat_duty < 0) ? 0 : bsp_vbat_duty;
	bsp_pwm_vbat->set(bsp_vbat_duty);
	//gpio_set_fast(VBAT_OFF, (bsp_vbat_duty > 0) ? 0 : 1);
	bsp_vbat_vset = v;
	return 0;
}

int bsp_vll_set_volt(float v)
{
	int yes = (v > 1e-3) ? 1 : 0;
	gpio_set_fast(EN_VLL, yes);
	return 0;
}

float bsp_vll_get_volt(void)
{
	float vll = 0.0f;
	int yes = gpio_get_fast(EN_VLL);
	if(yes) vll = bsp_adc->read("VBAT");
	return vll;
}

//return slot 1-16 or 0 in case not identified
int bsp_get_slot(void)
{
	static const int ohm_list[] = {
		/*idx=0, 0v227*/   1000,
		/*idx=1, 0v451*/   2200,
		/*idx=2, 0v620*/   3300,
		/*idx=3, 0v799*/   4700,
		/*idx=4, 1v012*/   6800,
		/*idx=5, 1v126*/   8200,
		/*idx=6, 1v250*/  10000,
		/*idx=7, 1v364*/  12000,
		/*idx=8, 1v500*/  15000,
		/*idx=9, 1v607*/  18000,
		/*idx=a, 1v719*/  22000,
		/*idx=b, 1v824*/  27000,
		/*idx=c, 1v919*/  33000,
		/*idx=d, 2v061*/  47000,
		/*idx=e, 2v179*/  68000,
		/*idx=f, 2v273*/ 100000,
	};

	float vidx = bsp_adc->read("VIDX");
	int ridx = bsp_ridx = (int) (vidx / (2.5 - vidx) * 10e3);
	int slot = -1;

	#define ohm_list_sz (sizeof(ohm_list)/sizeof(ohm_list[0]))
	for(int i = 0; i < ohm_list_sz; i ++) {
		if(ridx < ohm_list[i]) {
			//which one matches best? i-1 or i
			if(i == 0) slot = 0;
			else {
				int dl = ridx - ohm_list[i - 1];
				int dr = ohm_list[i] - ridx;
				slot = (dl > dr) ? i : (i - 1);
			}
			break;
		}
	}

	sys_verify(slot >= 0);
	{
		int delta = ridx - ohm_list[slot];
		if(delta < 0) delta = - delta;
		if(delta > (ohm_list[slot] >> 3)) { //error should < 1/8 = 0.125 = 12.5%
			slot = -1;
		}
	}

error:
	return (slot + 1);
}

int bsp_cfg_can(void)
{
	can_filter_t filter_list[] = {
		{.cid = CAN_CMD_ESTP, .msk = 0x7F0},
		{.cid = CAN_CMD_MODE, .msk = 0x7F0},
		{.cid = CAN_CMD_CNSL, .msk = 0x7F0},
		{.cid = CAN_ACK_PING, .msk = 0x700},
	};

	return bsp_can->filt(filter_list,
		sizeof(filter_list)/sizeof(filter_list[0])
	);
}

void bsp_init(void)
{
	led_combine(
		(1 << LED_EXT_R) |
		(1 << LED_EXT_G) |
		(1 << LED_EXT_Y)
	);

	adc_cmd = bsp_adc;
	bsp_adc->init(&bsp_adc_cfg);
	const pwm_cfg_t pwm_cfg = {.hz = 100000, .fs = 999};
	for(int i = 0; i < NR_OF_PWM; i ++) {
		bsp_pwm_list[i]->init(&pwm_cfg);
		bsp_pwm_list[i]->set(500);
	}

	bsp_vbat_set_volt(13.5);
}

void bsp_update(void)
{
}
