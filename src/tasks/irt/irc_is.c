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

#define IS_IMIN (2.5/11/10/1000)
#define IS_IMAX (2.5/11/0.1) //2.27A

enum {
	SW_CTRL_IGNORE,
	SW_CTRL_Y,
	SW_CTRL_N,
};

static int is_bank; //current bank idx
static uint8_t sw_ctrl; //used by cmdline to ctrl power enable or not
static uint8_t is_ctrl; //level@IS_CTRL(1 or 0)
static uint8_t is_good; //level@IS is in expected range
static uint8_t is_busy; //1->is output is enabled

//current voltage/current settings
static float is_icfg; //unit: A
static float is_duty; //duty@icfg, only for debug
static float is_limit; //max delta current @ power good
static float delta_g __nvm = 0.02; //5%
static float delta_d __nvm = 0.02; //5% * BANK_IMAX

//status, for debug or status monitor purpose
static float measure_io; //unit: A
static float measure_vo; //unit: V
static float measure_vp;
static float measure_vn;
static float measure_vslot;

//auto protection
static uint8_t protected; //flag indicates auto protection happened
static int protect_ms __nvm = 10000; //10S
static time_t protect_timer;

enum {
	BANK_A02, //Rs=10R
	BANK_0A2, //Rs=01R
	BANK_2A0, //Rs=0R1
	NR_OF_BANK,
};

const char *const bank_name[] = {
	"A02",
	"0A2",
	"2A0",
};

typedef struct {
	float gain; //note: vifb = iout * gain
	float imax;
} bank_t;

static const bank_t bank_list[] = {
	{.gain = (11 * 10.0), .imax = 0.020}, //2.5V/110R=22.7mA
	{.gain = (11 * 1.00), .imax = 0.200}, //227mA
	{.gain = (11 * 0.10), .imax = IS_IMAX}, //2.27A
};

//LED
GPIO_DECLARE_INV(GPIO_PP0, PC15, LED_G)
GPIO_DECLARE_INV(GPIO_PP0, PC14, LED_R)

//HANDSHAKE
GPIO_DECLARE(GPIO_IPD, PB03, IS_CTRL)
GPIO_DECLARE(GPIO_PP0, PA15, IS_GOOD)

//INTERNAL CTRL
GPIO_DECLARE(GPIO_PP1, PA08, IS_OFF)

#if CONFIG_BOARD_ERP == 3630
GPIO_DECLARE(GPIO_PP0, PB11, IS_A02)
GPIO_DECLARE(GPIO_PP0, PB01, IS_0A2)
GPIO_DECLARE(GPIO_PP0, PB00, IS_2A0)
#else
GPIO_DECLARE(GPIO_PP0, PB10, IS_A02)
GPIO_DECLARE(GPIO_PP0, PB02, IS_0A2)
GPIO_DECLARE(GPIO_PP0, PB01, IS_2A0)
#endif

//PWM
GPIO_DECLARE_AF4(GPIO_PP0, PB06, IS_PWM) //TIM0_CHA
static const pwm_bus_t *is_pwm = &pwm01;

#if CONFIG_BOARD_ERP == 3630
//AIN
GPIO_DECLARE(GPIO_AIN, PA02, SLOT_P5V)
GPIO_DECLARE(GPIO_AIN, PA04, VFBP)
GPIO_DECLARE(GPIO_AIN, PA05, IFB)
GPIO_DECLARE(GPIO_AIN, PA06, VFBN)
GPIO_DECLARE(GPIO_AIN, PA07, VFB)
static const adc_t *is_adc = &adc0;
const adc_ch_t is_adlist[] = {
	{.ainx = AIN03, .name = "SLOT_P5V"},
	{.ainx = AIN04, .name = "VFBP"},
	{.ainx = AIN05, .name = "IFB"},
	{.ainx = AIN06, .name = "VFBN"},
	{.ainx = AIN07, .name = "VFB"},
};
#else
//AIN
GPIO_DECLARE(GPIO_AIN, PA07, SLOT_P5V)
GPIO_DECLARE(GPIO_AIN, PA04, VFBP)
GPIO_DECLARE(GPIO_AIN, PA02, IFB)
GPIO_DECLARE(GPIO_AIN, PA06, VFBN)
GPIO_DECLARE(GPIO_AIN, PA05, VFB)
static const adc_t *is_adc = &adc0;
const adc_ch_t is_adlist[] = {
	{.ainx = AIN07, .name = "SLOT_P5V"},
	{.ainx = AIN04, .name = "VFBP"},
	{.ainx = AIN02, .name = "IFB"},
	{.ainx = AIN06, .name = "VFBN"},
	{.ainx = AIN05, .name = "VFB"},
};
#endif

const adc_cfg_t is_adcfg = {
	.vref = 2.500,
	.ibuf = 1,
	.nr_of_ch = sizeof(is_adlist) / sizeof(is_adlist[0]),
	.ch_list = is_adlist,
};

static void is_measure(void)
{
	float v, g;
	v = is_adc->read("SLOT_P5V");
	measure_vslot = v * 11;
	v = is_adc->read("VFBP");
	measure_vp = v * 11;
	v = is_adc->read("VFBN");
	measure_vn = v * 11;
	v = is_adc->read("VFB");
	measure_vo = v * 10;
	v = is_adc->read("IFB");
	g = bank_list[is_bank].gain;
	measure_io = v / g;
}

//is on/off ctrl
static int is_enable(int yes)
{
	int ecode = -1;
	if(yes) {
		sys_verify(is_icfg >= IS_IMIN);
	}

	is_busy = yes;
	gpio_set_fast(IS_OFF, yes ? 0 : 1);
	ecode = 0;

error:
	return ecode;
}

static int bank_switch_manu(int bank)
{
	int ecode = -1;
	if(bank != is_bank) {
		sys_verify((!is_busy) || (is_icfg < IS_IMIN));
		gpio_set_fast(IS_A02, (bank == BANK_A02) ? 1 : 0);
		gpio_set_fast(IS_0A2, (bank == BANK_0A2) ? 1 : 0);
		gpio_set_fast(IS_2A0, (bank == BANK_2A0) ? 1 : 0);
		is_bank = bank;
	}

	ecode = 0;
error:
	return ecode;
}

static int bank_switch_auto(float iset)
{
	int bank = is_bank, ecode = 0;
	if(iset > IS_IMIN) {
		for(bank = 0; bank < NR_OF_BANK; bank ++) {
			if(iset <= bank_list[bank].imax) {
				//found it
				break;
			}
		}
	}

	ecode = bank_switch_manu(bank);
	return ecode;
}

static int is_set(float icfg)
{
	int ecode = -1;
	const bank_t *bank = &bank_list[is_bank];
	if(icfg <= bank->imax) {
		float vset = icfg * bank->gain;
		float duty = vset / 2.5;

		int dpwm = (int)(duty * 1000);
		dpwm = (dpwm > 999) ? 999 : dpwm;
		dpwm = (dpwm < 0) ? 0 : dpwm;
		is_pwm->set(dpwm);
		is_icfg = icfg;
		is_limit = icfg * delta_g + delta_d * bank->imax;
		is_duty = duty;
		ecode = 0;
	}
	return ecode;
}

void is_init(void)
{
	const pwm_cfg_t cfg = {.hz = 100000, .fs = 1000};
	is_pwm->init(&cfg);
	adc_cmd = is_adc;
	is_adc->init(&is_adcfg);

	is_ctrl = 0;
	is_good = 0xff;
	is_busy = 0;
	protected = 0;

	is_bank = 0xff; //forced bank switch
	bank_switch_manu(BANK_0A2);

	is_set(0.0);
	is_enable(0);

	//print nvm settings
	printf("\nnvm settings:\n");
	printf("%16s: %.3f S\n", "auto_protect", protect_ms / 1000.0);
	printf("%16s: %.1f%%+%.1f%%*bank_max\n", "is_good_delta", delta_g * 100, delta_d * 100);
	printf("\n");
}

void is_update(void)
{
	int ecode = IRT_E_OK;
	is_measure();

	//auto protection to avoid mos too heat
	int protect_is_needed = 0;
	if(is_busy && (protect_ms > 0)) {
		/*0.1A * 12V = 1.2W*/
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
				is_enable(0);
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

	//is monitor
	if(!protected) {
		if(is_busy) {
			float delta = measure_io - is_icfg;
			delta = (delta > 0) ? delta : (- delta);
			if(delta > is_limit) {
				if(!ecode) ecode = IRT_E_IS;
			}
		}
		else {
			const bank_t *bank = &bank_list[is_bank];
			if(measure_io > (delta_g + delta_d) * bank->imax) {
				if(!ecode) ecode = IRT_E_IS_WHEN_IDLE;
			}
		}
	}

	//monitor is_ctrl
	uint8_t yes = gpio_get_fast(IS_CTRL);
	if(yes != is_ctrl) {
		is_ctrl = yes;
		sw_ctrl = SW_CTRL_IGNORE;
		protected = 0;
	}

	//who has the priority?
	int ctrl = is_ctrl;
	if(sw_ctrl != SW_CTRL_IGNORE) {
		ctrl = (sw_ctrl == SW_CTRL_Y) ? 1 : 0;
	}

	//try to enable/disable power output
	if(!protected && (ctrl != is_busy)) {
		if(is_enable(ctrl)) {
			if(!ecode) ecode = IRT_E_IS_ICFG;
		}
	}

	//output good signal according to ecode
	sys_ecode = ecode;
	int good = sys_ecode ? 0 : 1;
	if(good != is_good) {
		gpio_set_fast(IS_GOOD, good);
		is_good = good;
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
	shell_prompt(NULL, "irc_is# ");
	cmd_opt_prefix("is");
	sys_emsg = NULL; //force to use sys_emsg_list

	/* enable irq asap
	to avoid pwm stopped when is_init,
	or system behaves abnormal when single step
	*/
	__enable_interrupt();
	is_init();
	while(1) {
		sys_update();
		is_update();
	}
}

static int cmd_is_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"is config                  get is current configuration info\n"
		"is status                  get is status in realtime\n"
		"is ctrl 0/1                get/emulate IS_CTRL input\n"
		"is good [g [d]]            get is_good status\n"
		"is icfg [0.5 [0A2]]        get/set is output(unit: A, bank:=A02/0A2/2A0)\n"
		"is protect [5.0]           get/set auto protection time(unit: S)\n"
		"is vslot                   get measure_vslot_+5v\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_CONFIG,
		CMD_STATUS,
		CMD_ICFG,
		CMD_CTRL,
		CMD_GOOD,
		CMD_PROTECT,
		CMD_VSLOT,
	};

	const char *cmd_list[] = {
		"config",
		"status",
		"icfg",
		"ctrl",
		"good",
		"protect",
		"vslot",
	};

	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;
	float val;

	switch(cmd) {
	case CMD_CONFIG:
		printf("<%+d, {'icfg':%.3f, 'bank':'%s', 'delta':'%.1f%%+%.1f%%bank_max'}\n",
			0,
			is_icfg,
			bank_name[is_bank],
			delta_g * 100, delta_d * 100
		);
		return 0;
	case CMD_STATUS:
		printf("<%+d, {'io': %.6f, 'vo':%4.1f, 'vp':%4.1f, 'vn':%4.1f, 'ctrl':%d, 'busy':%d, 'good':%d, 'protected':%d, 'pmos':%4.1f}\n",
			-sys_ecode,
			measure_io,
			measure_vo,
			measure_vp,
			measure_vn,
			is_ctrl,
			is_busy,
			is_good,
			protected,
			measure_vn * measure_io
		);
		return 0;
	case CMD_VSLOT:
		printf("<%+.3f, SLOT_+5V(unit: V)\n",
			measure_vslot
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
			printf("<%+d, {'sw_ctrl':%d, 'is_ctrl':%d, 'busy':%d, 'protected':%d}\n",
				sw_ctrl,
				sw_ctrl,
				is_ctrl,
				is_busy,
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

		printf("<%+d, {'good':%d, 'protected':%d, 'io':%.3f, 'vo':%.3f, 'icfg':%.3f, 'delta':'%.1f%%+%.3fA'}\n",
			is_good,
			is_good,
			protected,
			measure_io,
			measure_vo,
			is_icfg,
			delta_g * 100, delta_d
		);
		return 0;
	case CMD_ICFG:
		if(argc >= 3) {
			sys_verify(sscanf(argv[2], "%f", &val) == 1);
			float icfg = val;
			sys_verify(icfg <= IS_IMAX);

			//forced bank?
			if(argc >= 4) {
				int bank = in_list_str(argv[3], bank_name, sizeof(bank_name) / sizeof(bank_name[0]));
				sys_verify((bank >= 0) && (bank <= NR_OF_BANK));
				sys_verify(icfg <= bank_list[bank].imax);

				emsg = CMD_ERR_CNDS;
				sys_verify(!bank_switch_manu(bank));
				emsg = CMD_ERR_EXEC;
				sys_verify(!is_set(icfg));
			}
			else {
				emsg = CMD_ERR_CNDS;
				sys_verify(!bank_switch_auto(icfg));
				emsg = CMD_ERR_EXEC;
				sys_verify(!is_set(icfg));
			}
			break;
		}

		printf("<%+.3f, is_icfg(duty=%.1f%%@BANK_%s)\n",
			is_icfg,
			is_duty*100,
			bank_name[is_bank]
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

const cmd_t cmd_is = {"is", cmd_is_func, "is cmds"};
DECLARE_SHELL_CMD(cmd_is)

