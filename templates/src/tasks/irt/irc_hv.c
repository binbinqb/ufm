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

/*used when hv_set(0) to discharge the big bulk cap*/
#define HV_FAST_DISCHARGE_MS 3000
#define HV_FAST_VMAX 1000 //note: 1000v * 5mA = 5W

#define HV_VMIN 10.0
#define HV_VMAX 1450 //unit: V, limited by 3N150(Vds<1.5KV)

typedef enum {    // mos_up  mos_dn
	VS_N, //   n      y
	VS_Y, //   y      n
	VS_X, //   n      n
	VS_0, //   y      y
} vs_ctrl_t;

enum {
	SW_CTRL_IGNORE,
	SW_CTRL_Y,
	SW_CTRL_N,
};

static uint8_t hv_acen; //1->AC mode
static uint8_t hv_negv; //1->hv is negative
static uint8_t hv_bank; //current bank idx
static uint8_t hv_good;
static uint8_t hv_busy;

static uint8_t sw_ctrl; //used by cmdline to ctrl power enable or not
static uint8_t vs_ctrl; //level@HV_CTRL(1 or 0)
static uint8_t vs_good; //level@vs is in expected range
static uint8_t vs_busy; //1->vs output is enabled
static uint8_t vs_fast; //fast_discharge
static time_t vs_fast_timer;

//current voltage settings
static float hv_vcfg; //unit: V, always positive
static float hv_duty; //only for debug
static float hv_limit; //max delta voltage @ power good
static float delta_g __nvm = 0.05; //5%
static float delta_d __nvm = 10.0; //unit: V
static float delta_z __nvm = 20; //max voltage out when idle

//status, for debug or status monitor purpose
static float measure_hv; //unit: V
static float measure_vs;

static uint8_t hv_protected;
static uint8_t vs_protected; //flag indicates auto protection happened
static int protect_ms __nvm = 5000; //5S
static time_t vs_protect_timer;
static time_t hv_protect_timer;

enum {
	BANK_100V, //1:0100
	BANK_1KV, //1:1000
	NR_OF_BANK,
};

const char *const bank_name[] = {
	"100V",
	"1KV"
};

typedef struct {
	float gain;
	float vmax;
} bank_t;

static const bank_t bank_list[] = {
	{.gain = 0.010, .vmax = 120.5}, //1.225V
	{.gain = 0.001, .vmax = HV_VMAX},
};

//LED
GPIO_DECLARE_INV(GPIO_PP0, PC15, LED_G)
GPIO_DECLARE_INV(GPIO_PP0, PC14, LED_R)

//HANDSHAKE
GPIO_DECLARE(GPIO_IPD, PB03, HV_CTRL)
GPIO_DECLARE(GPIO_PP0, PA15, HV_GOOD)

//INTERNAL CTRL
GPIO_DECLARE(GPIO_PP0, PB04, HV_EN)
GPIO_DECLARE(GPIO_PP0, PA07, HV_EKV)
GPIO_DECLARE(GPIO_PP0, PB00, HV_POL)

#if CONFIG_BOARD_ERP == 3630
GPIO_DECLARE_INV(GPIO_PP0, PB01, HV_DN)
GPIO_DECLARE_INV(GPIO_PP0, PB11, HV_UP)
#else
GPIO_DECLARE_INV(GPIO_PP0, PB01, HV_DN)
GPIO_DECLARE_INV(GPIO_PP0, PB02, HV_UP)
#endif

//PWM
GPIO_DECLARE_AF4(GPIO_PP0, PB06, HV_PWM) //TIM0_CHA
static const pwm_bus_t *hv_pwm = &pwm01;

//AIN
GPIO_DECLARE(GPIO_AIN, PA04, VSFB)
GPIO_DECLARE(GPIO_AIN, PA05, HVFB)
static const adc_t *hv_adc = &adc0;
const adc_ch_t hv_adlist[] = {
	{.ainx = AIN04, .name = "VSFB"},
	{.ainx = AIN05, .name = "HVFB"},
};

const adc_cfg_t hv_adcfg = {
	.vref = 2.500,
	.ibuf = 1,
	.nr_of_ch = sizeof(hv_adlist) / sizeof(hv_adlist[0]),
	.ch_list = hv_adlist,
};

static void hv_measure(void)
{
	float v, g = bank_list[hv_bank].gain;
	v = hv_adc->read("HVFB");
	measure_hv = v / g;
	v = hv_adc->read("VSFB");
	measure_vs = v / g;
}

//vs on/off ctrl
static int vs_enable(vs_ctrl_t yes)
{
	int ecode = -1;
#if 0
	if(yes == VS_Y) {
		//hv must be in work state first
		sys_verify(hv_busy);
	}
#endif

	switch(yes) {
	case VS_Y:
		//invert polar?
		gpio_set_fast(HV_POL, hv_negv ? 1 : 0);
		if(hv_acen) {
			hv_negv = !hv_negv;
		}

		gpio_set_fast(HV_UP, 1);
		gpio_set_fast(HV_DN, 0);
		break;
	case VS_N:
		gpio_set_fast(HV_UP, 0);
		gpio_set_fast(HV_DN, 1);
		break;
	case VS_0:
		gpio_set_fast(HV_UP, 1);
		gpio_set_fast(HV_DN, 1);
		break;
	default:
		gpio_set_fast(HV_UP, 0);
		gpio_set_fast(HV_DN, 0);
	}

	vs_busy = yes == VS_Y ? 1 : 0;
	vs_fast = yes == VS_0 ? 1 : 0;
	vs_fast_timer = vs_fast ? time_get(HV_FAST_DISCHARGE_MS) : 0;
	ecode = 0;

error:
	return ecode;
}

static int bank_switch_manu(int bank)
{
	int ecode = -1;
	if(bank != hv_bank) {
		sys_verify(!hv_busy);
		gpio_set_fast(HV_EKV, (bank == BANK_1KV) ? 1 : 0);
		hv_bank = bank;
	}

	ecode = 0;
error:
	return ecode;
}

static int bank_switch_auto(float vset)
{
	int bank = hv_bank, ecode = 0;
	if(vset > HV_VMIN) {
		for(bank = 0; bank < NR_OF_BANK; bank ++) {
			if(vset <= bank_list[bank].vmax) {
				//found it
				break;
			}
		}
	}

	ecode = bank_switch_manu(bank);
	return ecode;
}

//sg3525a on/off ctrl
static void hv_enable(int yes)
{
#if HV_FAST_DISCHARGE_MS > 0
	if(hv_vcfg < HV_FAST_VMAX) {
		vs_enable(VS_0); //to solve hv over-shoot
	}
#endif

	hv_busy = yes ? 1 : 0;
	gpio_set_fast(HV_EN, hv_busy);
}

/*note: v could be positive or negative*/
static int hv_set(float v)
{
	int ecode = -1;
	const bank_t *bank = &bank_list[hv_bank];
	float vcfg = (v > 0) ? v : (-v);
	if(vcfg <= bank->vmax) {
		float vset = vcfg * bank->gain;
		float duty = vset / 1.225;

		int dpwm = (int)(duty * 1000);
		dpwm = (dpwm > 999) ? 999 : dpwm;
		dpwm = (dpwm < 0) ? 0 : dpwm;
		hv_pwm->set(dpwm);
		hv_vcfg = vcfg;
		hv_enable(vcfg >= HV_VMIN);

		hv_negv = (v >= -0.001) ? 0 : 1;
		hv_limit = vcfg * delta_g + delta_d;
		hv_duty = duty;
		ecode = 0;
	}
	return ecode;
}

void hv_init(void)
{
	const pwm_cfg_t cfg = {.hz = 100000, .fs = 1000};
	hv_pwm->init(&cfg);
	adc_cmd = hv_adc;
	hv_adc->init(&hv_adcfg);

	hv_acen = 0;
	hv_negv = 0;
	hv_busy = 0;
	vs_good = 0;
	vs_busy = 0;
	vs_protected = 0;

	/*fast discharger*/
	vs_fast = 0;
	vs_fast_timer = 0;

	hv_bank = 0xff; //forced bank switch in next step
	bank_switch_manu(BANK_100V);

	hv_set(0.0);
	//vs_enable(0);

	//print nvm settings
	printf("\nnvm settings:\n");
	printf("%16s: %.3f S\n", "auto_protect", protect_ms / 1000.0);
	printf("%16s: %.1f%%+%.3fV\n", "good_delta", delta_g * 100, delta_d);
	printf("%16s: %.3fV\n", "good_zmax", delta_z);
	printf("\n");
}

void hv_update(void)
{
	int hv_ecode = IRT_E_OK;
	int vs_ecode = IRT_E_OK;
	hv_measure();

	/*turn off fast discharge timer to avoid up-mos over-heat*/
	if(vs_fast) {
		if(vs_fast_timer) {
			if(time_left(vs_fast_timer) < 0) {
				vs_enable(VS_N);
			}
		}
	}

	//auto protection to avoid hv booster destroy
	if(hv_busy && (protect_ms > 0) && (!hv_good)) {
		if(hv_protect_timer == 0) {
			hv_protect_timer = time_get(protect_ms);
		}
		else {
			if(time_left(hv_protect_timer) < 0) {
				hv_protect_timer = 0;
				hv_enable(0);
				hv_protected = 1;
			}
		}
	}
	else {
		hv_protect_timer = 0;
	}

	//auto protection to avoid mos too heat
	if(vs_busy && (protect_ms > 0) && (!vs_good)) {
		if(vs_protect_timer == 0) {
			vs_protect_timer = time_get(protect_ms);
		}
		else {
			if(time_left(vs_protect_timer) < 0) {
				vs_protect_timer = 0;
				vs_enable(VS_N);
				vs_protected = 1;
			}
		}
	}
	else {
		vs_protect_timer = 0;
	}

	if(hv_protected) {
		/*do nothing here ... because power is in fault
		state already */
		hv_ecode = IRT_E_HV_PROTECT;
	}

	if(vs_protected) {
		/*do nothing here ... because power is in fault
		state already */
		vs_ecode = IRT_E_VS_PROTECT;
	}

	//hv monitor
	if(!hv_protected) {
		if(hv_busy) {
			float delta = measure_hv - hv_vcfg;
			delta = (delta > 0) ? delta : (- delta);
			if(delta > hv_limit) {
				if(!hv_ecode) hv_ecode = IRT_E_HV;
			}
		}
		else {
			if(measure_hv > delta_z) {
				if(!hv_ecode) hv_ecode = IRT_E_HV_WHEN_IDLE;
			}
		}
	}

	//vs monitor
	if(!vs_protected) {
		if(vs_busy) {
			float delta = measure_vs - hv_vcfg;
			delta = (delta > 0) ? delta : (- delta);
			if(delta > hv_limit) {
				if(!vs_ecode) vs_ecode = IRT_E_VS;
			}
		}
		else {
			if(measure_vs > delta_z) {
				if(!vs_ecode) vs_ecode = IRT_E_VS_WHEN_IDLE;
			}
		}
	}

	//monitor hv_ctrl
	int yes = gpio_get_fast(HV_CTRL);
	if(yes != vs_ctrl) {
		vs_ctrl = yes;
		sw_ctrl = SW_CTRL_IGNORE;
		vs_protected = 0;
	}

	//who has the priority?
	int ctrl = vs_ctrl;
	if(sw_ctrl != SW_CTRL_IGNORE) {
		ctrl = (sw_ctrl == SW_CTRL_Y) ? 1 : 0;
	}

	//try to enable/disable power output
	if(!vs_protected && (ctrl != vs_busy)) {
		if(vs_enable(ctrl ? VS_Y : VS_N)) {
			/*hv not ready or hv is protected*/
			if(!hv_ecode) hv_ecode = IRT_E_HV_VCFG;
		}
	}

	//hv_good process
	hv_good = hv_ecode ? 0 : 1;

	//output vs_good signal according to ecode
	sys_ecode = vs_ecode ? vs_ecode : hv_ecode;
	int good = sys_ecode ? 0 : 1;
	if(good != vs_good) {
		gpio_set_fast(HV_GOOD, good);
		vs_good = good;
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
	shell_prompt(NULL, "irc_hv# ");
	cmd_opt_prefix("hv");
	sys_emsg = NULL; //force to use sys_emsg_list

	/* enable irq asap
	to avoid pwm stopped when hv_init,
	or system behaves abnormal when single step
	*/
	__enable_interrupt();
	hv_init();
	while(1) {
		sys_update();
		hv_update();
	}
}

static int cmd_hv_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"hv config                  get hv current configuration info\n"
		"hv status                  get hv status in realtime\n"
		"hv ctrl 0/1                get/emulate HV_CTRL input\n"
		"hv good [g [d]]            get vs_good status\n"
		"lv zmax                    get/set the max voltage out when idle\n"
		"hv vcfg [[+/-]50.0 [1KV]]  get/set hv output(unit: V, bank:=1KV/100V)\n"
		"hv acen [1/0]              get/set acen, ac mode will inverts polar everytime VS_UP=1\n"
		"hv protect [5.0]           get/set auto protection time(unit: S)\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_CONFIG,
		CMD_STATUS,
		CMD_VCFG,
		CMD_CTRL,
		CMD_GOOD,
		CMD_ZMAX,
		CMD_ACEN,
		CMD_PROTECT,
	};

	const char *cmd_list[] = {
		"config",
		"status",
		"vcfg",
		"ctrl",
		"good",
		"zmax",
		"acen",
		"protect",
	};

	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;
	float val;

	switch(cmd) {
	case CMD_CONFIG:
		printf("<%+d, {'vcfg':%.3f, 'negv':%d, 'bank':'%s', 'acen':%d, 'delta':'%.1f%%+%.3fV', 'zmax':'%.3fV'}\n",
			0,
			hv_vcfg,
			hv_negv,
			bank_name[hv_bank],
			hv_acen,
			delta_g * 100, delta_d,
			delta_z
		);
		return 0;
	case CMD_STATUS:
		printf("<+0, {'vs':%.3f, 'hv':%.3f, 'vs_ctrl':%d, 'vs_busy':%d, 'vs_good':%d, 'vs_prot':%d, " \
			"'hv_busy':%d, 'hv_good':%d, 'hv_prot': %d}\n",
			measure_vs, //vs
			measure_hv, //hv
			vs_ctrl,
			vs_busy,
			vs_good,
			vs_protected,
			hv_busy,
			hv_good,
			hv_protected
		);
		return 0;
	case CMD_ACEN:
		if(argc >= 3) {
			sys_verify(sscanf(argv[2], "%f", &val) == 1);
			hv_acen = (val > 0.5) ? 1 : 0;
		}
		printf("<%+d, hv_acen\n", hv_acen);
		return 0;
	case CMD_CTRL:
		if(argc >= 3) {
			int yes;
			sys_verify(sscanf(argv[2], "%d", &yes) == 1);
			vs_protected = 0;
			sw_ctrl = yes ? SW_CTRL_Y : SW_CTRL_N;
			break;
		}

		printf("<%+d, {'sw_ctrl':%d, 'vs_ctrl':%d, 'busy':%d, 'vs_protected':%d}\n",
			sw_ctrl,
			sw_ctrl,
			vs_ctrl,
			vs_busy,
			vs_protected
		);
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

		printf("<%+d, {'good':%d, 'vs_protected':%d, 'vs':%.3f, 'vcfg':%.3f, 'delta':'%.1f%%+%.3fV'}\n",
			vs_good,
			vs_good,
			vs_protected,
			measure_vs,
			hv_vcfg,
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
			float vcfg = (val > 0) ? val : (- val);
			sys_verify(vcfg <= HV_VMAX);
#if HV_FAST_DISCHARGE_MS > 0
			if(vcfg > HV_VMIN) {
				/*turn on? must ensure vs not busy, fast discharger
				will use vs up and dn mos*/
				emsg = CMD_ERR_CNDS;
				sys_verify(!vs_busy);
				emsg = CMD_ERR_PARA;
			}
#endif

			//forced bank?
			if(argc >= 4) {
				int bank = in_list_str(argv[3], bank_name, sizeof(bank_name) / sizeof(bank_name[0]));
				sys_verify((bank >= 0) && (bank <= NR_OF_BANK));
				sys_verify(vcfg <= bank_list[bank].vmax);

				emsg = CMD_ERR_CNDS;
				sys_verify(!bank_switch_manu(bank));
				emsg = CMD_ERR_EXEC;
				sys_verify(!hv_set(val));
			}
			else {
				emsg = CMD_ERR_CNDS;
				sys_verify(!bank_switch_auto(vcfg));
				emsg = CMD_ERR_EXEC;
				sys_verify(!hv_set(val));
			}

			hv_protected = 0;
			break;
		}

		printf("<%+.3f, hv_vcfg(duty=%.1f%%@BANK_%s)\n",
			hv_vcfg,
			hv_duty*100,
			bank_name[hv_bank]
		);
		return 0;
	case CMD_PROTECT:
		if(argc >= 3) {
			sys_verify(sscanf(argv[2], "%f", &val) == 1);
			sys_verify(val >= -0.001);
			protect_ms = (int)(val * 1000);
			break;
		}

		printf("<%+.3f, vs_protected(unit: S)\n", protect_ms / 1000.0);
		return 0;
	default:
		sys_verify(1 == 0);
		break;
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

const cmd_t cmd_hv = {"hv", cmd_hv_func, "hv cmds"};
DECLARE_SHELL_CMD(cmd_hv)
