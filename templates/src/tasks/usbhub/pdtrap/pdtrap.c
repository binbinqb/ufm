/**
 *  \file test.c
 *  \brief Brief description
 */

#include <intrinsics.h>
#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "ulp/nvm.h"
#include "ulp/os.h"
#include "ulp/adc.h"
#include "ulp/pwm.h"
#include "ulp/ucpd.h"
#include <string.h>
#include "shell/cmd.h"
#include "shell/shell.h"
#include "pdtrap.h"
#include "ulp/scope.h"

#define WITH_QC 1

static trap_mode_t trap_mode;
static const char *trap_mode_list[] = trap_mode_names;
static int trap_cdp_t __nvm = 100; //unit: mS
static float trap_cdp_v;

#if WITH_QC == 1
static time_t trap_qc_timer;
static int trap_qc_step;
static int trap_qc_busy;
static int trap_qc_bank;
static float trap_qc_vpps;

typedef struct {
	float vdp, vdn, vdd;
} qc_bank_t;

static const qc_bank_t qc_bank_list[] = {
	{.vdp = 0.6, .vdn = 3.3, .vdd = 0.00}, //continuous mode qc3.0 only
	{.vdp = 0.6, .vdn = 0.0, .vdd = 5.00},
	{.vdp = 3.3, .vdn = 0.6, .vdd = 9.00},
	{.vdp = 0.6, .vdn = 0.6, .vdd = 12.0},
	{.vdp = 3.3, .vdn = 3.3, .vdd = 20.0}
};

int trap_qc_step7_pulse_reset(void)
{
	bsp_dac->set("VDN", qc_bank_list[0].vdn);
	return 0;
}

int trap_qc_step7_voltage_dec(void)
{
	int ms = 0;
	trap_qc_step = 7;
	bsp_dac->set("VDN", qc_bank_list[0].vdp);
	sys_alarm(TRAP_QC_PULW, trap_qc_step7_pulse_reset);
	trap_qc_vpps -= TRAP_QC_STEP;
	sys_verify(trap_qc_vpps >= TRAP_QC_STEP - 0.09);
	ms = TRAP_QC_PULT;
error:
	if(ms == 0) trap_qc_busy = 0;
	return ms;
}

int trap_qc_step6_pulse_reset(void)
{
	bsp_dac->set("VDP", qc_bank_list[0].vdp);
	return 0;
}

int trap_qc_step6_voltage_inc(void)
{
	int ms = 0;
	trap_qc_step = 6;
	bsp_dac->set("VDP", qc_bank_list[0].vdn);
	sys_alarm(TRAP_QC_PULW, trap_qc_step6_pulse_reset);
	trap_qc_vpps -= TRAP_QC_STEP;
	sys_verify(trap_qc_vpps >= TRAP_QC_STEP - 0.09);
	ms = TRAP_QC_PULT;
error:
	if(ms == 0) trap_qc_busy = 0;
	return ms;
}

int trap_qc_start_record_pps(void)
{
	int depth;
	scope_prop_get(SCOPE_DEPTH, &depth);
	scope_prop_set(SCOPE_DTMS, 100/depth);

	scope_init();
	scope_probe("VDP");
	scope_probe("VDN");
	scope_probe("VDD");
	scope_start();
	return 0;
}

int trap_qc_step5_enter_continuous_mode(void)
{
	trap_qc_step = 5;
	bsp_dac->set("VDP", qc_bank_list[0].vdp);
	bsp_dac->set("VDN", qc_bank_list[0].vdn);
	if(trap_qc_vpps > 0) {
		sys_alarm(100, trap_qc_step6_voltage_inc);
	}
	else {
		trap_qc_vpps = - trap_qc_vpps;
		sys_alarm(100, trap_qc_step7_voltage_dec);
	}

	sys_alarm(90, trap_qc_start_record_pps);
	return 0;
}

int trap_qc_step4_select_bank(void)
{
	int busy = 0;
	trap_qc_step = 4;
	gpio_set("EN_VDN", 1);
	bsp_dac->set("VDP", qc_bank_list[trap_qc_bank].vdp);
	bsp_dac->set("VDN", qc_bank_list[trap_qc_bank].vdn);

	//qc3 pps check
	sys_verify(trap_mode == TRAP_MODE_QC3);
	sys_verify((trap_qc_vpps >= TRAP_QC_STEP) || (trap_qc_vpps <= -TRAP_QC_STEP));
	sys_alarm(100, trap_qc_step5_enter_continuous_mode);
	busy = 1;
error:
	trap_qc_busy = busy;
	return 0;
}

int trap_qc_step3_wait_dcp_exit(void)
{
	int ms = 10;
	trap_qc_step = 3;
	float vdn = bsp_adc->read("VDN");
	if(vdn < 0.3) {
		sys_alarm(100, trap_qc_step4_select_bank);
		ms = 0;
	}

	if(time_left(trap_qc_timer) < 0) {
		ms = 0;
		trap_qc_busy = 0;
	}
	return ms;
}

int trap_qc_step2_dcp_check(void)
{
	int ms = 10;
	trap_qc_step = 2;
	bsp_dac->set("VDP", 0.6);
	bsp_dac->set("VDN", 0.0);
	gpio_set("EN_VDP", 1);
	gpio_set("EN_VDN", 0);
	float vdn = bsp_adc->read("VDN");
	if((vdn > 0.3) && (vdn <= 0.9)) { //check vdn == vdp
		sys_alarm(100, trap_qc_step3_wait_dcp_exit);
		ms = 0;
	}

	if(time_left(trap_qc_timer) < 0) {
		ms = 0;
		trap_qc_busy = 0;
	}
	return ms;
}

int trap_qc_step1_dcp_check(void)
{
	int ms = 10;
	trap_qc_step = 1;
	bsp_dac->set("VDP", 0.0);
	bsp_dac->set("VDN", 0.6);
	gpio_set("EN_VDP", 0);
	gpio_set("EN_VDN", 1);
	float vdp = bsp_adc->read("VDP");
	if((vdp > 0.3) && (vdp <= 0.9)) { //check vdp == vdn
		sys_alarm(100, trap_qc_step2_dcp_check);
		ms = 0;
	}

	if(time_left(trap_qc_timer) < 0) {
		ms = 0;
		trap_qc_busy = 0;
	}
	return ms;
}

int trap_qc_vreq(int bank, float vset)
{
	trap_qc_bank = bank;
	trap_qc_vpps = vset - qc_bank_list[bank].vdd;
	trap_qc_step = 0;
	trap_qc_busy = 1;
	bsp_dac->set("VDP", 0.0);
	bsp_dac->set("VDN", 0.0);
	gpio_set("EN_VDP", 1);
	gpio_set("EN_VDN", 1);
	trap_qc_timer = time_get(TRAP_QC_TMAX);
	sys_alarm(100, trap_qc_step1_dcp_check);
	{
		int depth;
		scope_prop_get(SCOPE_DEPTH, &depth);
		scope_prop_set(SCOPE_DTMS, TRAP_QC_TMAX/depth);

		scope_init();
		scope_probe("VDP");
		scope_probe("VDN");
		scope_probe("VDD");
		scope_start();
	}
	return 0;
}
#endif

int trap_cdp_on_test_over(void)
{
	trap_cdp_v = bsp_adc->read("VDN");
	return 0;
}

int trap_set_mode(trap_mode_t mode)
{
	int ecode = -1;
	sys_verify(!bsp_set_mode(mode));

	switch(mode) {
	case TRAP_MODE_PD1:
	case TRAP_MODE_PD2:
		bsp_ucpd->init(NULL);
		bsp_ucpd->set_polarity(UCPD_POLARITY_CC1);
		ucpd_trap_init(bsp_ucpd);
		break;
	case TRAP_MODE_OFF:
		bsp_dac->set("VDP", 0.0);
		bsp_dac->set("VDN", 0.0);
	case TRAP_MODE_USB:
		break;
	case TRAP_MODE_CDP:
		trap_cdp_v = -1.0;
		bsp_dac->set("VDP", 0.6);
		sys_alarm(trap_cdp_t, trap_cdp_on_test_over);
		{
			int depth;
			scope_prop_get(SCOPE_DEPTH, &depth);
			scope_prop_set(SCOPE_DTMS, (trap_cdp_t << 2)/depth);

			scope_init();
			scope_probe("VDP");
			scope_probe("VDN");
			scope_probe("VDD");
			scope_start();
		}
		break;
	case TRAP_MODE_QC2:
		break;
	case TRAP_MODE_QC3:
		break;
	default:
		sys_verify(1 == 0);
	}

	trap_mode = mode;
	ecode = 0;
error:
	return ecode;
}

void trap_init(void)
{
	//nvm content error?
	trap_cdp_t = trap_cdp_t < 1 ? 100 : trap_cdp_t;
	trap_cdp_t = trap_cdp_t > 5000 ? 100 : trap_cdp_t;

	sys_assert(!trap_set_mode(TRAP_MODE_OFF));
	trap_can_init();
}

void trap_update(void)
{
	trap_can_update();
}

int main(void)
{
	sys_init();
	mdelay(1000);
	if(nvm_is_null()) {
		can_idx = 0;
	}
	sys_info(" TRAP = #%d (range: 1-6)\n", can_idx);
	__enable_interrupt();
	bsp_init();
	trap_init();
	while(1) {
		sys_update();
		bsp_update();
		trap_update();
	}
}

#if CONFIG_BOARD_ERP != 3795
static int cmd_vconn_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"vconn info            vconn test info\n"
		"vconn load A          set vconn test current\n"
		"vconn time ms         set vconn test time(1-3000 or OFF)\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_INFO,
		CMD_LOAD,
		CMD_TIME,
	};

	const char *cmd_list[] = {"info", "load", "time"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_INFO:
		printf("<+0, {'time':%d, 'vtst':%.3f, 'itst':%.3f, 'iset':%.3f, 'imax':%.3f, 'vconn':%.3f}\n",
			bsp_vconn_time,
			bsp_vconn_vtst,
			bsp_vconn_itst,
			bsp_vconn_iset,
			BSP_VCONN_IMAX,
			bsp_vconn_read()
		);
		return 0;
	case CMD_LOAD:
		if(argc > 2) {
			float iset = 0;
			sys_verify(sscanf(argv[2], "%f", &iset) == 1);
			sys_verify((iset >= 0) && (iset <= BSP_VCONN_IMAX));
			emsg = CMD_ERR_EXEC;
			sys_verify(!bsp_vconn_set_curr(iset));
			break;
		}
	case CMD_TIME:
		if(argc > 2) {
			int ms = 100;
			if(!strcmp(argv[2], "OFF")) ms = 0;
			else {
				sys_verify(sscanf(argv[2], "%d", &ms) == 1);
				sys_verify((ms > 0) && (ms <= BSP_VCONN_TMAX));
			}
			emsg = CMD_ERR_EXEC;
			sys_verify(!bsp_vconn_set_time(ms));
			break;
		}
		printf("<+0, {'iset':%.3f, 'duty':'%.2f%%', 'time':%d}\n",
			bsp_vconn_iset,
			bsp_vconn_duty * 0.1,
			bsp_vconn_time
		);
		return 0;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_vconn = {"vconn", cmd_vconn_func, "vconn test i/f"};
DECLARE_SHELL_CMD(cmd_vconn)
#endif

static int cmd_scpt_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"scpt info            scp test info\n"
		"scpt load A          set scp test current(0-10A)\n"
		"scpt time ms         set scp test time(1-500 or OFF)\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_INFO,
		CMD_LOAD,
		CMD_TIME,
	};

	const char *cmd_list[] = {"info", "load", "time"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_INFO:
		printf("<+0, {'time':%d, 'iset':%.2f, 'duty':'%.2f%%', 'vtst':%.3f, 'vuut':%.3f}\n",
			bsp_scp_time,
			bsp_scp_iset,
			bsp_scp_duty * 0.1,
			bsp_scp_vtst,
			//bsp_scp_iset * 3.3 / BSP_SCP_IMAX
			bsp_adc->read("VDD")
		);
		return 0;
	case CMD_LOAD:
		sys_verify(argc > 2);
		{
			float iscp = 0;
			sys_verify(sscanf(argv[2], "%f", &iscp) == 1);
			sys_verify((iscp >= 0) && (iscp <= BSP_SCP_IMAX));
			emsg = CMD_ERR_EXEC;
			sys_verify(!bsp_scp_set_curr(iscp));
		}
		break;
	case CMD_TIME:
		sys_verify(argc > 2);
		{
			int ms = 100;
			if(!strcmp(argv[2], "OFF")) ms = 0;
			else {
				sys_verify(sscanf(argv[2], "%d", &ms) == 1);
				sys_verify((ms > 0) && (ms <= BSP_SCP_TMAX));
			}
			emsg = CMD_ERR_EXEC;
			sys_verify(!bsp_scp_set_time(ms));
		}
		break;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_scpt = {"scpt", cmd_scpt_func, "scp test i/f"};
DECLARE_SHELL_CMD(cmd_scpt)

static int cmd_trap_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"trap status            get uut voltage status and work mode\n"
		"trap mode PD/QC/..     set pdtrap work mode\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		printf("supported trap modes:\n");
		for(int i = 0; i < TRAP_MODE_INVALID; i ++) {
			printf("%d: %s\n", i,
				trap_mode_list[i]
			);
		}
		return 0;
	}

	enum {
		CMD_STATUS,
		CMD_MODE,
		CMD_HIST,
	};

	const char *cmd_list[] = {"status", "mode", "hist"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_STATUS:
		printf("<+0, {'mode':'%s', 'vdd':%.2f, 'cc1':%.2f, 'cc2':%.2f, 'vdp':%.2f, 'vdn':%.2f}\n",
			trap_mode_list[trap_mode],
			bsp_adc->read("VDD"),
			bsp_adc->read("CC1"),
			bsp_adc->read("CC2"),
			bsp_adc->read("VDP"),
			bsp_adc->read("VDN")
		);
		return 0;
	case CMD_MODE:
		sys_verify(argc > 2);
		{
			int mode = in_list_str(argv[2], trap_mode_list,
				sizeof(trap_mode_list) / sizeof(trap_mode_list[0]));
			sys_verify((mode >= 0) && (mode < TRAP_MODE_INVALID));
			emsg = CMD_ERR_EXEC;
			sys_verify(!trap_set_mode((trap_mode_t) mode));
		}
		break;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_trap = {"trap", cmd_trap_func, "trap cmd i/f"};
DECLARE_SHELL_CMD(cmd_trap)

static int cmd_cdp_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"cdp status            get cdp status\n"
		"cdp time ms           set cdp_delay_ms\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_STATUS,
		CMD_TIME,
	};

	const char *cmd_list[] = {"status", "time"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_STATUS:
		printf("<+0, {'mode':'%s', 'cdp_ms':%d, 'vcdp':%.2f, 'vdp':%.2f, 'vdn':%.2f, 'vdd':%.2f}\n",
			trap_mode_list[trap_mode],
			trap_cdp_t,
			trap_cdp_v,
			bsp_adc->read("VDP"),
			bsp_adc->read("VDN"),
			bsp_adc->read("VDD")
		);
		return 0;
	case CMD_TIME:
		sys_verify(argc >= 3);
		{
			int ms;
			sys_verify(!xtoi(argv[2], &ms));
			sys_verify((ms > 0) && (ms < 5000));
			trap_cdp_t = ms;
		}
		break;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_cdp = {"cdp", cmd_cdp_func, "cdp cmd i/f"};
DECLARE_SHELL_CMD(cmd_cdp)

static int cmd_qc_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"qc status              show qc line status\n"
		"qc list                list all supported voltage bank\n"
		"qc vreq 1-4 [v]        request power(v for qc3 only)\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_STATUS,
		CMD_LIST,
		CMD_VREQ
	};

	const char *cmd_list[] = {"status", "list", "vreq"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_STATUS:
		printf("<+0, {'mode':'%s', 'vdd':%.2f, 'vdp':%.2f, 'vdn':%.2f, 'step':%d, 'busy':%d}\n",
			trap_mode_list[trap_mode],
			bsp_adc->read("VDD"),
			bsp_adc->read("VDP"),
			bsp_adc->read("VDN"),
			trap_qc_step,
			trap_qc_busy
		);
		return 0;
	case CMD_LIST:
		for(int i = 1; i < LIST_SIZE(qc_bank_list); i ++) {
			printf("<%+d, {'vdd':%4.1f, 'vdp':%.2f, 'vdn':%.2f}\n",
				i,
				qc_bank_list[i].vdd,
				qc_bank_list[i].vdp,
				qc_bank_list[i].vdn
			);
		}
		break;
	case CMD_VREQ:
		sys_verify(argc >= 3);
		{
			int bank = 0;
			float vset = 0.0;
			sys_verify(!xtoi(argv[2], &bank));
			sys_verify((bank >= 1) && (bank <= LIST_SIZE(qc_bank_list)));
			vset = qc_bank_list[bank].vdd;
			if(argc > 3) {
				sys_verify(sscanf(argv[3], "%f", &vset) == 1);
				emsg = CMD_ERR_CNDS;
				sys_verify(trap_mode == TRAP_MODE_QC3);
			}
			emsg = CMD_ERR_CNDS;
			sys_verify((trap_mode == TRAP_MODE_QC2)||(trap_mode == TRAP_MODE_QC3));
			emsg = CMD_ERR_EXEC;
			sys_verify(!trap_qc_vreq(bank, vset));
		}
		break;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_qc = {"qc", cmd_qc_func, "qc cmd i/f"};
DECLARE_SHELL_CMD(cmd_qc)
