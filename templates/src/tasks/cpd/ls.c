/**
 *  2022-07-20 miaofng initial version
 *  2023-07-06 miaofng port to ulp8 platform base on mcu ch32f203
 *  gui based calibration commands:
 *  1. 'ls cmax v ch' -> to balance the brightness display of each sensor
 *  2. 'ls3 lumi' -> for lumi display <+3, {'C0': 0, 'C1': 0, 'C2': 0, }
 *  3. 'ls3 wcal ch' -> for white balance calibration
 *  4. 'ls3 read'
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
#include "ls.h"
#include "ulp/ltr381.h"

const sys_emsg_t sys_emsg_list[] = {
	{LS_ERR_NVM,        "NVM_IS_NULL"},
	{LS_ERR_PCA,        "PCA9545_LOST"},
	{LS_ERR_LTR,        "LTR381_LOST"},

	//end of list
	{LS_ERR_OK,          "OK"},
};

cpd_status_t cpd_status = STATUS_INIT;
uint8_t ls_selfcheck_step = 4;

uint8_t ls_n __nvm;
float ls_cmax[LS_N] __nvm;
int ls_disp_ws2812 __nvm; //0-255
int ls_disp_danger __nvm; //0-999

static int ls_code = 0;
static int ls_color = 0;
static int ls_color_def __nvm; /*set by host 'ls show'*/

static char ls_flash_algo __nvm;
static uint16_t ls_flash_T_ms __nvm;

const char *ls_color_names = {"NWRGBYPC"};
const char *cpd_status_names[] = {"INIT", "BUSY", "PASS", "FAIL"};

void ls_dump_cmax(void)
{
	for(int i = 0; i < LS_N; i ++) {
		printf("<%+04d, nvm:{'cmax': %.0f}\n",
			i,
			ls_cmax[i]
		);
	}
}

void ls_dump(void)
{
	printf("<%+04d, nvm_is_null()\n", nvm_is_null());
	printf("<%+04d, ls_n(range: 1-8)\n", ls_n);
	printf("<%+04d, cpd_status = '%s'\n", cpd_status, cpd_status_names[cpd_status]);
	printf("<%+04d, nvm:ls_flash_algo='%c'\n", ls_flash_algo, ls_flash_algo);
	printf("<%+04d, nvm:ls_flash_T=%dms\n", 0, ls_flash_T_ms);
	printf("<%+04d, nvm:ls_disp_ws2812(range: 0-255)\n", ls_disp_ws2812);
	printf("<%+04d, nvm:ls_disp_danger(range: 0-999)\n", ls_disp_danger);
	printf("<%+04x, hex_ls_code\n", ls_code);
	printf("<%+04x, hex_ls_color\n", ls_color);
	printf("<%+04x, hex_ls_color_def\n", ls_color);
}

int shell_on_exec(char *cmdline)
{
	if(ls_selfcheck_step) {
		ls_show(LS_COLOR_ALL_OFF);
		ls_selfcheck_step = 0; //cancel self-check process
	}

	return 0;
}

static int ls_on_selfcheck(void)
{
	int ms = 1000;
	switch(ls_selfcheck_step) {
	case 4:
		ls_show(LS_COLOR_ALL_R);
		break;
	case 3:
		ls_show(LS_COLOR_ALL_G);
		break;
	case 2:
		ls_show(LS_COLOR_ALL_B);
		break;
	case 1:
		ls_show(LS_COLOR_ALL_OFF);
		ls_selfcheck_step = 5;
		break;
	default:
		ms = 0;
	}

	ls_selfcheck_step -- ;
	return ms;
}

color_t ls_cidx2rgb(ls_cidx_t cidx)
{
	static const int clut[] = {
		BK, /*LS_LED_OFF*/
		WH, /*LS_LED_W*/
		RD, /*LS_LED_R*/
		GN, /*LS_LED_G*/
		BU, /*LS_LED_B*/
		YE, /*LS_LED_Y*/
		VT, /*LS_LED_P*/
		CY, /*LS_LED_C*/
	};

	color_t rgb = {.word = clut[cidx]};
	return rgb;
}

static int ls_show(int colors)
{
	ls_color = colors;
	for(int i = 0; i < LS_N; i ++) {
		int cidx = (colors >> (i << 2)) & 0x07;
		color_t rgb = ls_cidx2rgb((ls_cidx_t) cidx);
		rgb = rgb_adjust_brightness(&rgb, ls_disp_ws2812);
		bsp_gram_set(i, &rgb);
	}
	return 0;
}

ls_cidx_t ls_get_color_def(int idx)
{
	int cidx = (ls_color_def >> (idx << 2)) & 0x07;
	return (ls_cidx_t) cidx;
}

int ls_config_uut_led_colors(int colors)
{
	/*maybe modified by color sensors*/
	ls_color_def = colors;
	for(int i = 0; i < LS_N; i ++) {
		int cidx = (colors >> (i << 2)) & 0x07;
		if(cidx == 0) {
			ls_n = i;
			break;
		}
	}
	return 0;
}

int ls_config_cmax(int pattern, float cmax)
{
	for(int i = 0; i < LS_N; i ++) {
		if(pattern & (1 << i)) {
			ls_cmax[i] = cmax;
		}
	}
	return 0;
}

/*what is flash??
	    1____2    3____4     5____6
	____|    |____|    |____|    |__
		^         ^         ^
		|<---T0-->|<---T1-->|
FLASH 0000000000000000000000111111
*/
static int ls_flash_algo_T(ls_t *ls, int yes)
{
	//flash check
	if(ls->timer) {
		if(time_left(ls->timer) < 0) {
			ls->timer = 0;
			ls->f = 0;
			ls->T = 0;
		}
	}

	//current led status detection
	if((uint8_t) yes != ls->y) {
		ls->y = yes;
		if(yes) {
			/* ls->f  current in flash mode
			ls->T  period of last time */
			if(ls->timer) { //to do flash check
				int flash = ls->f;
				int T = LS_FLASH_T_MS_MAX - time_left(ls->timer);
				int delta_ms = -1;
				if(T > LS_FLASH_T_MS_MIN) {
					flash = 0;
					if(ls->T == 0) {
						ls->T = T;
					}
					else {
						delta_ms = T - ls->T;
						int delta = (delta_ms < 0) ? - delta_ms : delta_ms;
						if(delta < 150) {
							flash = 1;
							ls->T = T;
						}
						else {
							ls->T = 0;
						}
					}
				}
				ls->f = flash;
			}
			ls->timer = time_get(LS_FLASH_T_MS_MAX);
		}
	}
}

/* at least change 2 times inside a flash period
so para ls_flash_T_ms must be given(default <= 1.0S)

  |  1____2   |
__v__|    |___v__
*/
static void ls_flash_algo_C(ls_t *ls, int yes)
{
	//flash check
	if(ls->timer) {
		if(time_left(ls->timer) < 0) {
			ls->timer = 0;
			ls->f = 0;
		}
	}

	//current led status detection
	if((uint8_t) yes != ls->y) {
		ls->y = yes;

		if(ls->timer) {
			int ms_elapsed = ls_flash_T_ms - time_left(ls->timer);
			if(ms_elapsed > LS_FLASH_T_MS_MIN) ls->f = 1;
		}
		ls->timer = time_get(ls_flash_T_ms);
	}
}

void ls_flash_detection(ls_t *ls, int yes)
{
	switch(ls_flash_algo) {
	case 'T':
		ls_flash_algo_T(ls, yes);
		break;
	default:
		ls_flash_algo_C(ls, yes);
		break;
	}
}

/*
static int ls_error_clear(void)
{
	sys_ecode = 0;
	return 0;
}

static int ls_error(int ecode)
{
	if(ecode > sys_ecode) {
		sys_ecode = ecode;
		if(ecode == PDERR_ESTP) ls_report_status();
	}
	sys_alarm(1000, ls_error_clear);
	return 0;
}
*/

void ls_init(void)
{
	//cnsl init
	cmd_opt_prefix("ls_");
	sys_emsg = NULL; //force to use sys_emsg_list
	if(nvm_is_null()) {
		sys_ecode = LS_ERR_NVM;
		ls_flash_algo = 'C';
		ls_flash_T_ms = LS_FLASH_T_MS_DEF;
		ls_n = LS_N;
		ls_color_def = 0;

		ls_disp_ws2812 = 20;
		ls_disp_danger = 100;
		ls_config_cmax(-1, 1000);
	}

	//uut led status display
	sys_alarm(1000, ls_on_selfcheck);
}

void ls_update(void)
{
	ls_code  = 0;
	ls_color = 0;
	for(int i = 0; i < ls_n; i ++) {
		ls_t *ls = &ls_list[i];
		//ls_code
		int code = ls->y ? 1 : 0;
		code |= ls->f ? 0x08 : 0;
		//ls_color
		if(ls->c == LS_LED_OFF) ls->c = ls_get_color_def(i);

		ls_code  |= code  << (i << 2);
		ls_color |= ls->c << (i << 2);
	}
}

static char* ls_code_dump(void)
{
	int bytes = 0;
	for(int i = ls_n - 1; i >= 0; i --) {
		ls_t *ls = &ls_list[i];
		const char *status = ls->y ? "Y": "N";
		status = ls->f ? "F" : status;

		bytes += sprintf(sys_line + bytes, "%c%s%s",
			ls_color_names[ls->c],
			status,
			i == 0 ? "" : "_"
		);
	}

	return sys_line;
}

static int cmd_ls_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"ls info [idx]          show ls system status\n"
		"ls read                led status = {0:OFF, 1:ON, F:FLASH}\n"

		//color sensor config
		"ls algo C/T            flash algo, T for rivian\n"
		"ls flash 1.5           led flash period = 1.5s\n"
		"ls cmax 1000 [0-2]     max value of channel, default = all\n"

		//for display
		"ls show colors         config color of uut led(dec or 0x12345678)\n"
		"ls disp yw [yl]        set brightness(yw=y@ws2812[0..255] yl=y@lighting[0..999])\n"

		//for photo diode pt42 support
#if WITH_PHOTO_DIODE == 1
		"ls icmp 0.1 [0-2]      light current=0.1mA@LED0-2, default = all\n"
#endif

#if WITH_SCANNER == 1
		"ls scan                trig the scanner, pls use 'uart recv -j' to read\n"
#endif
	};

	enum {CMD_INFO, CMD_READ, CMD_TRIG, CMD_ICMP, CMD_CMAX, CMD_FLASH, CMD_SHOW, CMD_DISP, CMD_ALGO, CMD_SCAN};
	const char *cmd_list[] = {"info", "read", "trig", "icmp", "cmax", "flash", "show", "disp", "algo", "scan"};
	const char *emsg = CMD_ERR_PARA;
	int cmd, code, mask, pattern;
	float tflash, icmp, cmax;

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	switch(cmd) {
	case CMD_INFO:
		if(argc == 2) ls_dump();
		else {
			int idx = 0;
			sys_verify(!xtoi(argv[2], &idx));
			sys_verify((idx >= 0) && (idx < LS_N));

			{
				ls_t *ls = &ls_list[idx];
				printf("<+0, {'cdef':'%c', 'color': '%c', 'Y':%d, 'F': %d, 'T': %d, 'L':%d}\n",
					ls_color_names[ls_get_color_def(idx)],
					ls_color_names[ls->c],
					ls->y,
					ls->f,
					ls->T,
					ls->hsl.l
				);
			}
		}
		return 0;
#if WITH_COLOR_SENSE == 1
	case CMD_READ:
		printf("<%+08d, {\"ls_code\": \"0x%08x\", \"ls_color\": \"0x%08x\", \"status\":\"%s\"}\n",
			ls_code,
			ls_code,
			ls_color,
			ls_code_dump()
		);
		return 0;

	case CMD_ALGO:
		if(argc == 3) {
			char algo = argv[2][0];
			sys_verify((algo == 'C') || (algo == 'T'));
			ls_flash_algo = algo;
		}
		else {
			printf("<+0, algo = '%c'\n", ls_flash_algo);
			return 0;
		}
		break;
#endif

	case CMD_SHOW:
		sys_verify(argc == 3);
		sys_verify(!xtoi(argv[2], &code));
		ls_show(code);
		ls_config_uut_led_colors(code);
		break;

	case CMD_DISP:
		sys_verify(argc >= 3);
		{
			//brightness_lighting settings
			if(argc > 3) {
				sys_verify(sscanf(argv[3], "%d", &code) == 1);
				sys_verify((code > 0) && (code < 1000));
				ls_disp_danger = code;
			}

			//brightness_ws2812 settings
			sys_verify(sscanf(argv[2], "%d", &code) == 1);
			sys_verify((code > 0) && (code < 256));
			ls_disp_ws2812 = code;

			//redraw
			ls_show(ls_color);
		}
		break;

#if WITH_PHOTO_DIODE == 1
	case CMD_ICMP:
		sys_verify(argc >= 3);
		sys_verify(sscanf(argv[2], "%f", &icmp) == 1);
		pattern = -1;
		if(argc > 3) {
			pattern = 0;
			sys_verify(cmd_pattern_get_ex(argv[3], &pattern, sizeof(pattern)) == 0);
		}
		emsg = CMD_ERR_EXEC;
		sys_verify(ls_config_icmp(pattern, icmp) == 0);
		break;
#endif

#if WITH_COLOR_SENSE == 1
	case CMD_CMAX:
		if(argc == 2) {
			ls_dump_cmax();
			return 0;
		}
		else {
			sys_verify(argc >= 3);
			sys_verify(sscanf(argv[2], "%f", &cmax) == 1);
			pattern = -1;
			if(argc > 3) {
				pattern = 0;
				sys_verify(cmd_pattern_get_ex(argv[3], &pattern, sizeof(pattern)) == 0);
			}
			emsg = CMD_ERR_EXEC;
			sys_verify(ls_config_cmax(pattern, cmax) == 0);
		}
		break;

	case CMD_FLASH:
		sys_verify(argc >= 3);
		sys_verify(sscanf(argv[2], "%f", &tflash) == 1);
		ls_flash_T_ms = (int)(tflash * 1000);
		break;
#endif

#if WITH_SCANNER == 1
	case CMD_SCAN:
		bsp_scan();
		break;
#endif

	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

cmd_t cmd_ls = {"ls", cmd_ls_func, "light sensor i/f cmds"};
DECLARE_SHELL_CMD(cmd_ls)

static int cmd_test_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"TEST BUSY\n"
		"TEST PASS\n"
		"TEST FAIL\n"
	};

	int status;
	const char *emsg = CMD_ERR_PARA;
	#define cpd_status_list_sz (sizeof(cpd_status_list) / sizeof(cpd_status_list[0]))
	const char* cpd_status_list[] = {
		"INIT", "BUSY", "PASS", "FAIL"
	};

	if(argc < 2) {
		printf(usage);
		return 0;
	}

	status = in_list_str(argv[1], cpd_status_list, cpd_status_list_sz);
	switch(status) {
	case STATUS_PASS:
		ls_show(LS_COLOR_PASS);
		break;
	case STATUS_FAIL:
		ls_show(LS_COLOR_FAIL);
		break;
	case STATUS_BUSY:
		memset(ls_list, 0x00, sizeof(ls_list));
		ls_show(LS_COLOR_BUSY);
		break;
	case STATUS_INIT:
	default:
		sys_verify(1 == 0);
		break;
	}

	//change cpd test status
	cpd_status = (cpd_status_t) status;
	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

cmd_t cmd_test = {"TEST", cmd_test_func, "test commands"};
DECLARE_SHELL_CMD(cmd_test)
