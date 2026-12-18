/**
 *  2022-07-20 miaofng initial version
 *  2023-08-11 miaofng for new hvctrl v1.2 board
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
//#include "lvctrl.h"
#include <string.h>
#include "ulp/adc.h"
#include "ulp/pwm.h"
#include "hvt.h"

//hardware info
#define LV_VMAX(vdd) (vdd * 100/(220+100) / 470 * 12e3 + lv_vmin)
#define lv_vmin 1.25 //unit: V, limited by xl2009
static float lv_vmax = LV_VMAX(3.3);

//power configuration
static float lv_vset; //unit: V
static int lv_duty; //pwm duty, only for debug

//power status
static float lv_vout;
static float lv_v24v;

//for error detection purpose
static float lv_limit; //max delta voltage @ power good
static float delta_g __nvm = 0.05; //5%
static float delta_d __nvm = 0.5; //unit: V
static float delta_z __nvm = 0.5; //max voltage out when idle
static int protect_ms __nvm = 1000;
static time_t protect_timer = 0;

static struct lv_status_s {
	uint32_t ctrl      : 1; //for lv_ctrl input change detection
	uint32_t busy      : 1; //power is on/off
	uint32_t protected : 1;
} lv_status;

//LED
GPIO_DECLARE(GPIO_PP0, PC15, LED_G)
GPIO_DECLARE(GPIO_PP0, PA02, LED_R)

//HANDSHAKE
GPIO_DECLARE(GPIO_DIN, PA03, LV_CTRL)

GPIO_DECLARE(GPIO_AFPP, PB06, UART1_TX)
GPIO_DECLARE(GPIO_AFIN, PB07, UART1_RX)

//SCP
const pwm_bus_t *bsp_vpwm = &pwm31;
GPIO_DECLARE_AF1(GPIO_AFPP, PA06, LV_PWM) //TIM3_CH1
GPIO_DECLARE(GPIO_PP1, PA07, LV_OFF)

#define lv_y() do { \
	gpio_set_fast(LV_OFF, 0); \
	lv_status.busy = 1; \
	lv_status.protected = 0; \
} while(0)

#define lv_n() do { \
	gpio_set_fast(LV_OFF, 1); \
	lv_status.busy = 0; \
	lv_status.protected = 0; \
} while(0)

#define lv_p() do { \
	gpio_set_fast(LV_OFF, 1); \
	lv_status.busy = 1; \
	lv_status.protected = 1; \
} while(0)

//AIN
GPIO_DECLARE(GPIO_AIN, PA00, VOUT)
GPIO_DECLARE(GPIO_AIN, PA01, V24V)

const adc_t *bsp_adc = &adc0;

static const adc_ch_t bsp_adc_ch_list[] = {
	{.ainx = AIN00,     .gain = 11.0, .name = "VOUT"}, //20K+2K
	{.ainx = AIN01,     .gain = 11.0, .name = "V24V"}, //Vsense=i*0.01R*50=i*0.5
	{.ainx = AIN_TS,    .gain =  1.0, .name = "TS"},
	{.ainx = AIN_1V2,   .gain =  1.0, .name = "VREF_1V20"},
};

static adc_cfg_t bsp_adc_cfg = {
	.vref = 3.300,
	.ibuf = 1,
	.gain = 1,
	.nr_of_ch = sizeof(bsp_adc_ch_list) / sizeof(bsp_adc_ch_list[0]),
	.ch_list = bsp_adc_ch_list,
};

static void lv_vcfg(float v)
{
	lv_duty = (int)(v * 1000 / lv_vmax);
	bsp_vpwm->set(lv_duty);

	lv_vset = v;
	lv_limit = v * delta_g + delta_d;
}

static void lv_init(void)
{
	adc_cmd = bsp_adc;
	bsp_adc->init(&bsp_adc_cfg);

	lv_status.busy = 0;
	lv_status.ctrl = 0;

	//note: max fpwm=64Mhz/1000=64Khz
	const pwm_cfg_t pwm_cfg = {.hz = 100000, .fs = 999};
	bsp_vpwm->init(&pwm_cfg);

	lv_n();
	lv_vcfg(12.0);

	//print nvm settings
	printf("\nnvm settings:\n");
	printf("%16s: %.3f S\n", "auto_protect", protect_ms / 1000.0);
	printf("%16s: %.1f%%+%.3fV\n", "good_delta", delta_g * 100, delta_d);
	printf("%16s: %.3fV\n", "good_zmax", delta_z);
	printf("\n");
}

static int lv_check_status_when_idle(void)
{
	int ecode = HVT_E_LV_WHEN_IDLE;
	sys_verify(lv_vout < delta_z);
	ecode = 0;
error:
	sys_ecode = ecode;
}

static int lv_check_status_when_busy(void)
{
	int ecode = HVT_E_LV_PROTECT;
	float delta;
	sys_verify(!lv_status.protected);

	ecode = HVT_E_LV;
	delta = lv_vout - lv_vset;
	delta = (delta > 0) ? delta : (- delta);
	sys_verify(delta < lv_limit);
	ecode = 0;
error:
	sys_ecode = ecode;
}

static int lv_on_protect(void)
{
	if(lv_status.busy) lv_p();
	return 0;
}

static void lv_update(void)
{
	//continuously do power_good/error detection
	lv_vout = bsp_adc->read("VOUT");
	lv_v24v = bsp_adc->read("V24V");
	if(lv_status.busy) lv_check_status_when_busy();
	else lv_check_status_when_idle();

	lv_status.ctrl = gpio_get_fast(LV_CTRL);
	if(lv_status.ctrl != lv_status.busy) {
		if(lv_status.ctrl) {
			//enable lv output only when system has no error
			if(!sys_ecode) lv_y();
		}
		else {
			lv_n();
		}
	}

	if((protect_ms > 0) && lv_status.ctrl) {
		if(!sys_ecode) {
			//sys_alarm(protect_ms, lv_on_protect);
			protect_timer = time_get(protect_ms);
		}
	}

	//to avoid xl2009 over-heating when ocp or scp
	if(protect_timer) {
		if(time_left(protect_timer) < 0) {
			protect_timer = 0;
			lv_on_protect();
		}
	}
}

int main(void)
{
	sys_init();
	shell_mute(NULL);
	shell_prompt(NULL, "aux_lv# ");
	cmd_opt_prefix("aux_");
	sys_emsg = NULL; //force to use sys_emsg_list

	/* enable irq asap
	to avoid pwm stopped when lv_init,
	or system behaves abnormal when single step
	*/
	__enable_interrupt();
	lv_init();
	while(1) {
		sys_update();
		lv_update();
	}
}

static int cmd_lv_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"lv config                  get lv current configuration info\n"
		"lv status                  get lv status info in realtime\n"
		"lv vcfg 12.0               set lv output voltage(unit: V, range: 0-28.0V)\n"
		"lv zmax 0.5                set idle mode max error = 0.5v\n"
		"lv good 0.05 [0.5]         set busy mode max error = g(5%) * vset + d(0.5V)\n"
		"lv protect 1000            set auto protection time(unit: mS)\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_CONFIG,
		CMD_STATUS,
		CMD_VCFG,
		CMD_ICFG,
		CMD_CTRL,
		CMD_GOOD,
		CMD_ZMAX,
		CMD_PROTECT,
	};

	const char *cmd_list[] = {
		"config",
		"status",
		"vcfg",
		"icfg",
		"ctrl",
		"good",
		"zmax",
		"protect",
	};

	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;
	float val;

	switch(cmd) {
	case CMD_CONFIG:
		printf("<%+d, {'vcfg':%.3f, 'delta':'%.1f%%+%.3fV', 'zmax':'%.3fV', 'protect':%d}\n",
			0,
			lv_vset,
			delta_g * 100, delta_d,
			delta_z,
			protect_ms
		);
		return 0;
	case CMD_STATUS:
		cmd_return("{'vout':%.3f, 'busy':%d, 'ctrl':%d, 'protected':%d, 'emsg':'E_%s'}",
			lv_vout,
			lv_status.busy,
			lv_status.ctrl,
			lv_status.protected,
			sys_translate(sys_ecode)
		);
	case CMD_GOOD:
		sys_verify(argc >= 3);
		if(argc > 3) {
			sys_verify(!xtof(argv[3], &val));
			sys_verify((val >= 0) && (val <= 1.00));
			delta_d = val;
		}

		sys_verify(!xtof(argv[2], &val));
		delta_g = val;
		break;
	case CMD_ZMAX:
		sys_verify(argc >= 3);
		sys_verify(!xtof(argv[2], &val));
		sys_verify(val >= 0);
		delta_z = val;
		break;
	case CMD_VCFG:
		sys_verify(argc >= 3);
		sys_verify(sscanf(argv[2], "%f", &val) == 1);
		sys_verify(val >= -0.001);
		sys_verify(val <= lv_vmax);
		if(val > 0.001) sys_verify(val >= lv_vmin);
		lv_vcfg(val);
		break;
	case CMD_PROTECT:
		sys_verify(argc >= 3);
		sys_verify(!xtoi(argv[2], &val));
		sys_verify(val >= 0);
		protect_ms = val;
		break;
	default:
		sys_verify(1 == 0);
		break;
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

DECLARE_CMD(cmd_lv) = {"lv", cmd_lv_func, "lv cmds"};
