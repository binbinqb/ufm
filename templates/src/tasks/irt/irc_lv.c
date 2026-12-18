/**
 *  \file test.c
 *  \brief Brief description
 */

#include "ulp/sys.h"
#include "shell/cmd.h"
#include <intrinsics.h>
#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "ulp/pwm.h"
#include "ulp/adc.h"
#include "ulp/nvm.h"
#include <string.h>
#include "irt.h"

#define LV_IMAX (3.3/11/0.1) //unit: A, limited by slot card RELAY
#define LV_VMIN 2.50 //unit: V, limited by XL4015
#define LV_VMAX 28.0 //unit: V, limited by +24v power supply

enum {
	SW_CTRL_IGNORE,
	SW_CTRL_Y,
	SW_CTRL_N,
};

static uint8_t sw_ctrl; //used by cmdline to ctrl power enable or not
static uint8_t lv_ctrl; //for LV_CTRL level change detection
static uint8_t lv_good; //level@LV is in expected range
static uint8_t lv_busy; //1->lv output is enabled

//current voltage/current settings
static float lv_vcfg; //unit: V
static float lv_icfg; //unit: A
static float lv_vduty; //duty@vcfg, only for debug
static float lv_iduty; //duty@icfg, only for debug
static float lv_limit; //max delta voltage @ power good
static float delta_g __nvm = 0.05; //5%
static float delta_d __nvm = 0.5; //unit: V
static float delta_z __nvm = 0.5; //max voltage out when idle

//status, for debug or status monitor purpose
static float measure_vi; //unit: V, VDD_+24V
static float measure_vp; //unit: V, LV+
static float measure_vn; //unit: V, LV-
static float measure_vo; //unit: V, LV+ - LV-
static float measure_io; //unit: A, @LV_IFB

//auto protection
static uint8_t protected; //flag indicates auto protection happened
static int protect_ms __nvm = 5000; //10S
static time_t protect_timer;

//LED
GPIO_DECLARE_INV(GPIO_PP0, PC15, LED_G)
GPIO_DECLARE_INV(GPIO_PP0, PC14, LED_R)

//HANDSHAKE
#if CONFIG_BOARD_ERP == 3630
GPIO_DECLARE(GPIO_IPD, PB11, LV_CTRL)
GPIO_DECLARE(GPIO_PP0, PB01, LV_GOOD)
#else
GPIO_DECLARE(GPIO_IPD, PB11, LV_CTRL)
GPIO_DECLARE(GPIO_PP0, PB10, LV_GOOD)
#endif

//INTERNAL CTRL
GPIO_DECLARE(GPIO_PP1, PA02, LV_OFF)

//PWM
GPIO_DECLARE_AF4(GPIO_PP0, PB06, LV_IPWM) //TIM0_CHA
GPIO_DECLARE_AF3(GPIO_PP0, PB07, LV_VPWM) //TIM2_CHB
static const pwm_bus_t *lv_ipwm = &pwm01;
static const pwm_bus_t *lv_vpwm = &pwm22;

//AIN
GPIO_DECLARE(GPIO_AIN, PA04, IFB)
GPIO_DECLARE(GPIO_AIN, PA05, LVP)
GPIO_DECLARE(GPIO_AIN, PA06, LVN)
GPIO_DECLARE(GPIO_AIN, PA07, 24V)
static const adc_t *lv_adc = &adc0;
const adc_ch_t lv_adlist[] = {
	{.ainx = AIN04, .name = "IFB"},
	{.ainx = AIN05, .name = "LVN"},
	{.ainx = AIN06, .name = "LVP"},
	{.ainx = AIN07, .name = "24V"},
};

const adc_cfg_t lv_adcfg = {
	.vref = 2.500,
	.ibuf = 1,
	.nr_of_ch = sizeof(lv_adlist) / sizeof(lv_adlist[0]),
	.ch_list = lv_adlist,
};

static void lv_measure(void)
{
	float v = lv_adc->read("IFB");
	measure_io = v / (11 * 0.1);

	v = lv_adc->read("LVN");
	measure_vn = v * 11;
	v = lv_adc->read("LVP");
	measure_vp = v * 11;
	measure_vo = measure_vp - measure_vn;

	v = lv_adc->read("24V");
	measure_vi = v * 23;
}

static int lv_enable(int yes)
{
	int ecode = -1;
	if(yes) {
		sys_verify(lv_icfg >= 0.001);
		sys_verify(lv_vcfg >= LV_VMIN);
	}

	lv_busy = yes;
	gpio_set_fast(LV_OFF, lv_busy ? 0 : 1);
	ecode = 0;

error:
	return ecode;
}

static void lv_iset(float icfg)
{
	/*
	vifb = icfg * 0R1 * 11
	*/
	float vifb = icfg * 0.1 * 11;
	float duty = vifb / 3.3;

	int dpwm = (int)(duty * 1000);
	dpwm = (dpwm > 999) ? 999 : dpwm;
	dpwm = (dpwm < 0) ? 0 : dpwm;
	lv_ipwm->set(dpwm);

	lv_icfg = icfg;
	lv_iduty = duty;
}

static void lv_vset(float vcfg)
{
	/*
	vcfg = 1.25v + 10k * iset
	iset = (vcfg - 1.25v) / 10k
	vset = iset * 510R
	*/
	float vset = (vcfg - 1.25) * 510 / 10e3;
	float duty = vset / 2.5;

	int dpwm = (int)(duty * 1000);
	dpwm = (dpwm > 999) ? 999 : dpwm;
	dpwm = (dpwm < 0) ? 0 : dpwm;
	lv_vpwm->set(dpwm);

	lv_vcfg = vcfg;
	lv_limit = vcfg * delta_g + delta_d;
	lv_vduty = duty;
}

void lv_init(void)
{
	const pwm_cfg_t cfg = {.hz = 100000, .fs = 1000};
	lv_vpwm->init(&cfg);
	lv_ipwm->init(&cfg);

	adc_cmd = lv_adc;
	lv_adc->init(&lv_adcfg);

	sw_ctrl = 0;
	lv_ctrl = 0xFF; //force to update
	lv_good = 0;
	lv_busy = 0;
	protected = 0;

	lv_vset(0.0);
	lv_iset(1.5);
	lv_enable(0);

	//print nvm settings
	printf("\nnvm settings:\n");
	printf("%16s: %.3f S\n", "auto_protect", protect_ms / 1000.0);
	printf("%16s: %.1f%%+%.3fV\n", "good_delta", delta_g * 100, delta_d);
	printf("%16s: %.3fV\n", "good_zmax", delta_z);
	printf("\n");
}

void lv_update(void)
{
	int ecode = IRT_E_OK;
	lv_measure();

	//auto protection to avoid mos too heat
	int protect_is_needed = 0;
	if(lv_busy && (protect_ms > 0)) {
		/*note: even 0.05A * 28V = 1.4W*/
		float power = measure_io * measure_vn; //unit: W
		protect_is_needed = power > 1.5;
	}

	if(protect_is_needed) {
		if(protect_timer == 0) {
			protect_timer = time_get(protect_ms);
		}
		else {
			if(time_left(protect_timer) < 0) {
				protect_timer = 0;
				lv_enable(0);
				protected = 1;
			}
		}
	}
	else protect_timer = 0;

	if(protected) {
		/*do nothing here ... because power is in fault
		state already */
		ecode = IRT_E_LV_PROTECT;
	}

	//lv monitor
	if(!protected) {
		if(lv_busy) {
			float delta = measure_vo - lv_vcfg;
			delta = (delta > 0) ? delta : (- delta);
			if(delta > lv_limit) {
				if(!ecode) ecode = IRT_E_LV;
			}
		}
		else {
			if(measure_vo > delta_z) {
				if(!ecode) ecode = IRT_E_LV_WHEN_IDLE;
			}
		}
	}

	//monitor lv_ctrl
	int yes = gpio_get_fast(LV_CTRL);
	if(yes != lv_ctrl) {
		lv_ctrl = yes;
		sw_ctrl = SW_CTRL_IGNORE;
		protected = 0;
	}

	//who has the priority?
	int ctrl = lv_ctrl;
	if(sw_ctrl != SW_CTRL_IGNORE) {
		ctrl = (sw_ctrl == SW_CTRL_Y) ? 1 : 0;
	}

	//try to enable/disable power output
	if(!protected && (ctrl != lv_busy)) {
		if(lv_enable(ctrl)) {
			if(!ecode) ecode = IRT_E_LV_VCFG;
		}
	}

	//output good signal according to ecode
	sys_ecode = ecode;
	int good = sys_ecode ? 0 : 1;
	if(good != lv_good) {
		gpio_set_fast(LV_GOOD, good);
		lv_good = good;
	}
}

/*do not response in case cmd is not send to us
to avoid conflict with other slave mcus
*/
int cmd_na_func(int argc, char *argv[])
{
	if(cmd_has_prefix(argv[0])) {
		cmd_error(CMD_ERR_NCMD);
	}
	return 0;
}

void main(void)
{
	sys_init();
	shell_mute(NULL);
	shell_prompt(NULL, "irc_lv# ");
	cmd_opt_prefix("lv");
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
		"lv ctrl 0/1                over-write LV_CTRL unless it changes\n"
		"lv good [g [d]]            get lv_good status(eg. delta.g=0.05(5%), delta.d=0.5V)\n"
		"lv zmax                    get/set the max voltage out when idle\n"
		"lv vcfg [12.0]             get/set lv output voltage(unit: V, range: 0-28.0V)\n"
		"lv icfg [2.00]             get/set lv output current(unit: V, range: 0-3.00A)\n"
		"lv protect [5.0]           get/set auto protection time(unit: S)\n"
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
		printf("<%+d, {'vcfg':%.3f, 'icfg':%.3f, 'delta':'%.1f%%+%.3fV', 'zmax':'%.3fV'}\n",
			0,
			lv_vcfg,
			lv_icfg,
			delta_g * 100, delta_d,
			delta_z
		);
		return 0;
	case CMD_STATUS:
		printf("<%+d, {'vo':%.3f, 'io':%.3f, 'v+':%.3f, 'v-':%.3f, '+24v':%.3f, 'ctrl':%d, 'good':%d, 'busy':%d, 'protected':%d}\n",
			-sys_ecode,
			measure_vo,
			measure_io,
			measure_vp,
			measure_vn,
			measure_vi,
			lv_ctrl,
			lv_good,
			lv_busy,
			protected
		);
		return 0;
	case CMD_CTRL:
		if(argc >= 3) {
			int yes;
			sys_verify(sscanf(argv[2], "%d", &yes) == 1);
			protected = 0;
			sw_ctrl = yes ? SW_CTRL_Y : SW_CTRL_N;
			break;
		}
		else {
			printf("<%+d, {'sw_ctrl':%d, 'lv_ctrl':%d, 'busy':%d, 'protected':%d}\n",
				sw_ctrl,
				sw_ctrl,
				lv_ctrl,
				lv_busy,
				protected
			);
		}
		return 0;
	case CMD_GOOD:
		if(argc >= 3) {
			sys_verify(sscanf(argv[2], "%f", &val) == 1);
			sys_verify(val >= -0.001);
			sys_verify(val <= 1.0000);
			delta_g = val;

			if(argc >= 4) {
				sys_verify(sscanf(argv[3], "%f", &val) == 1);
				sys_verify(val >= -0.001);
				delta_d = val;
			}
			break;
		}

		printf("<%+d, {'good':%d, 'busy':%d, 'protected':%d, 'vout':%.3fV, 'vcfg':%.3f, 'delta':'%.1f%%+%.3fV'}\n",
			lv_good,
			lv_good,
			lv_busy,
			protected,
			measure_vo,
			lv_vcfg,
			delta_g * 100, delta_d
		);
		return 0;
	case CMD_ZMAX:
		if(argc >= 3) {
			sys_verify(sscanf(argv[2], "%f", &val) == 1);
			sys_verify((val >= -0.001) && (val <= 5.001));
			delta_z = val;
			break;
		}

		printf("<%+.3f, good_zmax\n", delta_z);
		return 0;
	case CMD_VCFG:
		if(argc >= 3) {
			sys_verify(sscanf(argv[2], "%f", &val) == 1);
			sys_verify(val >= -0.001);
			sys_verify(val <= LV_VMAX);
			if(val > 0.001) sys_verify(val >= LV_VMIN);
			/* vcfg should be allowed even in error state
			or error state can not exit
			emsg = CMD_ERR_ESYS;
			sys_verify(!sys_ecode);
			*/
			lv_vset(val);
			break;
		}

		printf("<%+.3f, lv_vcfg(duty=%.1f%%)\n",
			lv_vcfg,
			lv_vduty*100
		);
		return 0;
	case CMD_ICFG:
		if(argc >= 3) {
			sys_verify(sscanf(argv[2], "%f", &val) == 1);
			sys_verify(val >= -0.001);
			sys_verify(val <= LV_IMAX);
			/* icfg should be allowed even in error state
			or error state can not exit
			emsg = CMD_ERR_ESYS;
			sys_verify(!sys_ecode);
			*/
			lv_iset(val);
			break;
		}

		printf("<%+.3f, lv_icfg(duty=%.1f%%)\n",
			lv_icfg,
			lv_iduty*100
		);
		return 0;
	case CMD_PROTECT:
		if(argc >= 3) {
			sys_verify(sscanf(argv[2], "%f", &val) == 1);
			sys_verify(val >= -0.001);
			protect_ms = (int)(val * 1000);
			break;
		}

		printf("<%+.3f, protected(unit: S)\n", protect_ms / 1000.0);
		return 0;
	default:
		sys_verify(1 == 0);
		break;
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

const cmd_t cmd_lv = {"lv", cmd_lv_func, "lv cmds"};
DECLARE_SHELL_CMD(cmd_lv)

