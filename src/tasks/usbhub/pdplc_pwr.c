/**
 *  2023-03-08 miaofng initial version
 *  drivers for vbat & eload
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
#include <string.h>
#include "common/circbuf.h"
#include "ulp/console.h"
#include "lwip/udp.h"
#include "pdplc.h"
#include <string.h>
#include "ulp/scope.h"

#define NR_OF_ELD 3
#define ELD_V_MIN ((int)(BSP_ELD_VMIN * 4096 / BSP_ELD_VMAX))

typedef struct {
	int rank_v;
	float iset;

	int iset_changed : 1;
	int vldx_is_good : 1;
	int load_is_busy : 1;
} eload_t;

static eload_t eloads[NR_OF_ELD];
static int eload_duration; //unit: mS
static int eload_is_busy; //0 or 1
static char eload_input[NR_OF_ELD+1];
static uut_power_mode_t power_mode;
static char *uut_pmod_names[] = UUT_PMOD_NAMES;

static void eload_set_curr(int eldx, float iset)
{
	eloads[eldx].iset = iset;
	eloads[eldx].iset_changed = 1;
}

static int eload_test_stop(void)
{
	eload_is_busy = 0;
	scope_stop();
	return 0;
}

static int eload_test(void)
{
	if(eload_duration > 0) {
		{ //enable waveform scope
			int depth, dtms;
			scope_prop_get(SCOPE_DEPTH, &depth);
			scope_prop_set(SCOPE_DTMS, eload_duration / depth);
			scope_prop_get(SCOPE_DTMS, &dtms);

			scope_init();
			for(int i = 0; i < NR_OF_ELD; i ++) {
				eload_t *eldx = &eloads[i];
				if(1) { //eldx->iset > 1e-6) {
					scope_probe(_xstr("VLD%d", i + 1));
					scope_probe(_xstr("ILD%d", i + 1));
				}
			}
			scope_probe("VBAT");
			scope_probe("IBAT");

			plc_can_request(CAN_REQ_CAPW, depth, dtms);
			scope_start();
		}

		//add 10mS to fix test stop before scope capture end bug
		sys_alarm(eload_duration + 10, eload_test_stop);
		eload_is_busy = 1;
	}

	return 0;
}

static int eload_set_input_later(void)
{
	bsp_load_set_input(eload_input);
	return 0;
}

int eload_set_input(const char *mode)
{
	strncpy(eload_input, mode, NR_OF_ELD);
	eload_input[NR_OF_ELD] = '\0';

#if 0
	bsp_load_set_input("xxx");
	sys_alarm(10, eload_set_input_later);
#else
	bsp_load_set_input(eload_input);
#endif
	return 0;
}

static int power_set_mode_later(void)
{
	bsp_vbat_set_mode(power_mode);
	return 0;
}

int power_set_mode(uut_power_mode_t pmod)
{
	power_mode = pmod;
#if 0
	bsp_vbat_set_mode(UUT_PMOD_OFF);
	sys_alarm(10, power_set_mode_later);
#else
	bsp_vbat_set_mode(power_mode);
#endif
	return 0;
}

void pwr_init(void)
{
	eload_is_busy = 0;
	eload_duration = 100;
	memset(&eloads, 0x00, sizeof(eloads));

	power_set_mode(UUT_PMOD_OFF);
	eload_set_input("xxx");
	for(int i = 0; i < NR_OF_ELD; i ++) {
		eloads[i].rank_v = bsp_adc->rank(_xstr("VLD%d", i + 1));
		eload_set_curr(i, 0.0f);
		bsp_load_set_curr(i, 0.0f);
	}
}

void pwr_update(void)
{
	for(int i = 0; i < NR_OF_ELD; i ++) {
		float iset = eloads[i].iset;
		int todo = 0;

		if(eloads[i].load_is_busy != eload_is_busy) {
			if(!eload_is_busy) iset = 0;
			todo = 1;
		}

		if(eload_is_busy) {
			if(eloads[i].iset_changed) {
				eloads[i].iset_changed = 0;
				todo = 1;
			}

			//vldx on and off ?
			int vldx = bsp_adc->read_fast(eloads[i].rank_v);
			int good = vldx > ELD_V_MIN;
			iset = good ? iset : 0;

			if(eloads[i].vldx_is_good != good) {
				eloads[i].vldx_is_good = good;
				todo = 1;
			}
		}

		if(todo) {
			bsp_load_set_curr(i, iset);
			eloads[i].load_is_busy = (eloads[i].iset == iset) ? 1 : 0;
		}
	}
}

static int cmd_eload_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"eload info [ch]      get eload[1-3] info\n"
		"eload inpt [uce]     set eload[1>3] input('u'=usb,'c'=c+/-,'e'=external,'x'=open,'-'=keep)\n"
		"eload test [ms]      run load test now(default=100mS)\n"
		"eload stop           end load test(for debug use when ms=0)\n"
		"eload ch_or_list i   set eload[ch_or_list] = i(unit: A)\n"
		"------ex------ex------ex------ex------\n"
		"eload 1 5.0          eload1   = 5.0A\n"
		"eload 0 2.5          eload1-3 = 2.5A\n"
		"eload 1-3 2.5        eload1-3 = 2.5A\n"
		"eload 1,3 2.5        eload1/3 = 2.5A\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_INFO,
		CMD_TEST,
		CMD_STOP,
		CMD_INPT,
		CMD_0,
	};

	const char *cmd_list[] = {"info", "test", "stop", "inpt", "0"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_INFO:
		if(argc > 2) {
			int x;
			sys_verify(!xtoi(argv[2], &x));
			sys_verify((x > 0) && (x <= NR_OF_ELD));
			printf("<+0, {'iset':%.3f, 'duty':'%.1f%%', 'i':'%.3f', 'v':%.3f}\n",
				eloads[x - 1].iset,
				eloads[x - 1].iset/BSP_ELD_IMAX * 100,
				bsp_adc->read(_xstr("ILD%d", x)),
				bsp_adc->read(_xstr("VLD%d", x))
			);
		}
		else {
			printf("<+0, {'time':%d, 'inpt':'%s', 'iset':[%.3f, %.3f, %.3f]}\n",
				eload_duration,
				eload_input,
				eloads[0].iset,
				eloads[1].iset,
				eloads[2].iset
			);
		}
		return 0;
	case CMD_TEST:
		if(argc > 2) {
			int ms;
			if(!strcmp(argv[2], "OFF")) ms = 0;
			else {
				sys_verify(sscanf(argv[2], "%d", &ms) == 1);
				sys_verify((ms > 0) && (ms <= BSP_ELD_TMAX));
			}
			eload_duration = ms;
		}
		emsg = CMD_ERR_EXEC;
		sys_verify(!eload_test());
		break;
	case CMD_STOP:
		eload_test_stop();
		break;
	case CMD_INPT:
		if(argc > 2) {
			sys_verify(strlen(argv[2]) == NR_OF_ELD);
			emsg = CMD_ERR_EXEC;
			sys_verify(!eload_set_input(argv[2]));
		}
		else {
			printf("<+0, '%s'\n", eload_input);
			return 0;
		}
		break;
	case CMD_0:
	default:
		sys_verify(argc == 3);
		{
			float iset = 0;
			int pattern = (cmd == CMD_0) ? -1 : cmd_pattern_get(argv[1]);
			pattern >>= 1; //1..n (ignore 0)
			sys_verify(pattern & ((1 << NR_OF_ELD) - 1));
			sys_verify(sscanf(argv[2], "%f", &iset) == 1);
			sys_verify((iset >= 0) && (iset <= BSP_ELD_IMAX));
			for(int i = 0; i < NR_OF_ELD; i ++) {
				if(pattern & (1 << i))
					eload_set_curr(i, iset);
			}
		}
		break;
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
	return 0;
}

cmd_t cmd_eload = {"eload", cmd_eload_func, "eloads i/f commands"};
DECLARE_SHELL_CMD(cmd_eload)

static int cmd_power_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"power info                  show vbat related info\n"
		"power vbat [[+/-]x [imax]]  get/set vbat=+/-x(unit: V)\n"
		"power ibat [imax]           get/set imax(hw not available yet)\n"
		"power vll [v]               get/set vll(note: mode change will reset vll)\n"
		"power mode [xxx]            get/set power_mode\n"
		"------ex------ex------ex------ex------\n"
		"power_modes := ['off', 'rev', 'iqz', 'idl', 'run']\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_INFO,
		CMD_VBAT,
		CMD_IBAT,
		CMD_VLL,
		CMD_MODE,
	};

	const char *cmd_list[] = {"info", "vbat", "ibat", "vll", "mode"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_INFO:
		printf("<+0, {'mode':'%s', 'vbat':%.3f, 'ibat':%.3f, 'vo':%.3f, 'i0':%.6f, 'iq':%.6f, 'ir':%.6f}\n",
			uut_pmod_names[power_mode],
			bsp_adc->read("VBUCK"),
			bsp_adc->read("IBAT"),
			bsp_adc->read("VBAT"),
			bsp_adc->read("I0BAT"),
			bsp_adc->read("IQBAT"),
			bsp_adc->read("IRBAT")
		);
		return 0;
	case CMD_VBAT:
		if(argc > 2) {
			float vset = 0;
			sys_verify(sscanf(argv[2], "%f", &vset) == 1);
			sys_verify(vset <= BSP_BAT_VMAX);
			emsg = CMD_ERR_EXEC;
			sys_verify(!bsp_vbat_set_volt(vset));
		}
		else {
			printf("<+0, {'vset': %.3f, 'duty':'%.1f%%', 'v':%.3f, 'i'%.6f}\n",
				bsp_vbat_vset,
				bsp_vbat_duty / 10.0,
				bsp_adc->read("VBUCK"),
				bsp_adc->read("IBAT")
			);
			return 0;
		}
		break;
	case CMD_IBAT:
		emsg = CMD_ERR_EXEC;
		sys_verify(1 == 0);
		break;
	case CMD_VLL:
		if(argc > 2) {
			float vset = 0;
			sys_verify(sscanf(argv[2], "%f", &vset) == 1);
			sys_verify(vset <= BSP_BAT_VMAX);
			emsg = CMD_ERR_EXEC;
			sys_verify(!bsp_vll_set_volt(vset));
		}
		else {
			printf("<+0, {'v': %.3f}\n",
				bsp_vll_get_volt()
			);
			return 0;
		}
		break;
	case CMD_MODE:
		if(argc > 2) {
			int mode = in_list_str(argv[2],
				uut_pmod_names,
				sizeof(uut_pmod_names) / sizeof(uut_pmod_names[0])
			);
			sys_verify(mode >= 0);
			emsg = CMD_ERR_EXEC;
			sys_verify(!power_set_mode((uut_power_mode_t) mode));
		}
		else {
			printf("<+0, '%s'\n", uut_pmod_names[power_mode]);
			return 0;
		}
		break;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
	return 0;
}

cmd_t cmd_power = {"power", cmd_power_func, "power i/f commands"};
DECLARE_SHELL_CMD(cmd_power)
