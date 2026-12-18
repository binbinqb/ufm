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
#include "cJSON.h"

static wcal_t ls_wcal[LS_N] __nvm;
ls_t ls_list[LS_N];

//threshold of lux/sat @ hsl
static uint8_t ls3_scmp __nvm; //sat for color detection
static uint8_t ls3_wcmp __nvm; //lux for white detection
static uint8_t ls3_lcmp __nvm; //lux for flash detection

#define LS_CLUT_N 6
static ls_clut_t ls_clut[LS_CLUT_N] __nvm;

//60 degree each color
static const ls_clut_t ls_clut_def[LS_CLUT_N] = {
	{.cidx = LS_LED_R, .hmin = 330, .hmax =  30},
	{.cidx = LS_LED_Y, .hmin =  30, .hmax =  90},
	{.cidx = LS_LED_G, .hmin =  90, .hmax = 150},
	{.cidx = LS_LED_C, .hmin = 150, .hmax = 210},
	{.cidx = LS_LED_B, .hmin = 210, .hmax = 270},
	{.cidx = LS_LED_P, .hmin = 270, .hmax = 330},
};

static void ls3_dump_clut(void)
{
	for(int i = 0; i < sizeof(ls_clut)/sizeof(ls_clut[0]); i ++) {
		ls_clut_t *clut = &ls_clut[i];
		printf("<%+04d, nvm:clut{'cidx':'%c', 'hmin':%03d, 'hmax':%03d}\n",
			i,
			ls_color_names[clut->cidx],
			clut->hmin,
			clut->hmax
		);
	}
}

//white balance
static void ls3_dump_wcal(void)
{
	for(int i = 0; i < LS_N; i ++) {
		printf("<%+04d, nvm:wcal%s\n", i,
			wcal_dump(&ls_wcal[i])
		);
	}
}

static void ls3_dump(void)
{
	ls_dump();
	printf("<%+04d, nvm:ls_scmp(sat threshold for color detect, range: 0..255)\n", ls3_scmp);
	printf("<%+04d, nvm:ls_wcmp(lux threshold for white detect, range: 0..255)\n", ls3_wcmp);
	printf("<%+04d, nvm:ls_lcmp(lux threshold for flash detect, range: 0..255)\n", ls3_lcmp);

	ls3_dump_clut();
	ls3_dump_wcal();

	ls_dump_cmax();
}

ls_cidx_t ls3_hsl2cidx(const color_t *hsl)
{
	ls_cidx_t cidx = LS_LED_OFF;
	int min, max, matched;
	int hue = hsl->h;

	if(hsl->s < ls3_scmp) {
		if(ls3_wcmp && (hsl->l > ls3_wcmp)) cidx = LS_LED_W;
	}
	else {
		for(int i = 0; i < LS_CLUT_N; i ++) {
			if(ls_clut[i].cidx == LS_LED_OFF)
				break;

			min = ls_clut[i].hmin;
			max = ls_clut[i].hmax;
			matched = (hue > min) && (hue <= max);
			if(min > max) {
				//red situation: min=330, max=30
				matched = (hue <= max) || (hue > min);
			}

			if(matched) {
				cidx = ls_clut[i].cidx;
				break;
			}
		}
	}

	return cidx;
}

static int ls3_capture(int idx)
{
	int max, ecode = -1;
	ls_t *ls = &ls_list[idx];
	ltr381_raw_t raw;
	ls_cidx_t cidx;

	//capture
	sys_verify(!bsp_select(idx));
	sys_verify(!ltr381_read_raw(&raw));
	ls->raw_r = raw.r;
	ls->raw_g = raw.g;
	ls->raw_b = raw.b;

	//prepare for lumi calibration
	max = raw.r > raw.g ? raw.r : raw.g;
	max = max > raw.b ? max : raw.b;
	ls->raw_y = max;

	//white balance
	ls->rgb = raw2rgb(raw.r, raw.g, raw.b, ls_cmax[idx]);
	wcal(&ls->rgb, &ls_wcal[idx]);

	//analysis
	ls->hsl = rgb2hsl(&ls->rgb);
	cidx = ls3_hsl2cidx(&ls->hsl);
	ls->c = cidx != LS_LED_OFF ? cidx : ls->c; //default keep as last color
	ls_flash_detection(ls, ls->hsl.l > ls3_lcmp ? 1 : 0);

	ecode = 0;
error:
	return ecode;
}

static void ls3_show(int idx)
{
	ls_t *ls = &ls_list[idx];
	color_t rgb = ls_cidx2rgb(ls->c);
	rgb = rgb_adjust_brightness(&rgb, ls->hsl.l);
	rgb = rgb_adjust_brightness(&rgb, ls_disp_ws2812);
	bsp_gram_set(idx, &rgb);
}

static void ls3_init(void)
{
	ls_init();
	if(nvm_is_null()) {
		memset(ls_wcal, 0x00, sizeof(ls_wcal));
		memcpy(ls_clut, ls_clut_def, sizeof(ls_clut));
		ls3_scmp = 100;
		ls3_wcmp = 0;
		ls3_lcmp = 10;
	}

	ls3_dump();
}

static void ls3_update(void)
{
	if(cpd_status == STATUS_BUSY) {
		static int idx = 0;
		ls3_capture(idx);
		ls3_show(idx);

		idx += 1;
		idx = (idx >= ls_n) ? 0 : idx;
	}

	ls_update();
}

int main(void)
{
	sys_init();
	__enable_interrupt();
	bsp_init();
	ls3_init();
	//shell_execute(NULL, "TEST BUSY");
	while(1) {
		sys_update();
		bsp_update();
		ls3_update();
	}
}

static int cmd_ls3_update_clut(const char *json)
{
	int ecode = -1;
	int min, max, index = 0;
	cJSON *node, *clut, *data;
	cJSON *root = cJSON_Parse(json);
	sys_verify(root != NULL);

	memset(ls_clut, 0x00, sizeof(ls_clut));
	cJSON_ArrayForEach(node, root) {
		sys_verify(cJSON_IsArray(node));
		clut = cJSON_GetObjectItem(root, node->string);

		//min
		data = cJSON_GetArrayItem(clut, 0);
		sys_verify(data != NULL);
		sys_verify(cJSON_IsNumber(data));
		min = (int) data->valuedouble;
		sys_verify((min >= 0) && (min < 360));

		//max
		data = cJSON_GetArrayItem(clut, 1);
		sys_verify(data != NULL);
		sys_verify(cJSON_IsNumber(data));
		max = (int)data->valuedouble;
		sys_verify((min >= 0) && (min < 360));

		{
			ls_cidx_t cidx = 0;
			const char *p = strchr(ls_color_names, node->string[0]);
			sys_verify(p != NULL);
			cidx = p - ls_color_names;

			ls_clut[index].cidx = cidx;
			ls_clut[index].hmin = min;
			ls_clut[index].hmax = max;

			index += 1;
			sys_verify(index <= sizeof(ls_clut)/sizeof(ls_clut[0]));
		}
	}

	ecode = 0;
error:
	if(ecode) {
		//recover the clut to system default
		memcpy(ls_clut, ls_clut_def, sizeof(ls_clut));
	}
	cJSON_Delete(root);
	return ecode;
}

static int cmd_ls3_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"ls3 info [idx]         dump sys info or debug specified ls channel\n"
		"ls3 lumi [idx]         to show all ch clear ch value\n"
		"ls3 read [idx]         to show specified ch(0..6) chsv\n"
		"ls3 wcal [idx]         to do white blance calibration\n"
		"ls3 scmp 100           0..255, sat threshold for color detection\n"
		"ls3 wcmp 50            0..255, lux threshold for white detection\n"
		"ls3 lcmp 10            0..255, lux threshold for flash detection\n"
		"ls3 clut [json]        json:='def' or '{\"R\":[330,30], \"G\":[90,150], ..}'\n"
	};

	const char *emsg = CMD_ERR_PARA;
	enum {CMD_INFO, CMD_LUMI, CMD_READ, CMD_WCAL, CMD_CLUT, CMD_LCMP, CMD_SCMP, CMD_WCMP};
	const char *cmd_list[] = {"info", "lumi", "read", "wcal", "clut", "lcmp", "scmp", "wcmp"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	switch(cmd) {
	case CMD_INFO:
		if(argc == 2) ls3_dump();
		else {
			int idx = 0;
			sys_verify(!xtoi(argv[2], &idx));
			sys_verify((idx >= 0) && (idx < LS_N));

			emsg = CMD_ERR_EXEC;
			if(cpd_status != STATUS_BUSY) {
				sys_verify(!ls3_capture(idx));
				ls3_show(idx);
			}

			{
				ls_t *ls = &ls_list[idx];
				printf("<+0, {'color':'%c', 'H':%d, 'S':%d, 'L':%d, 'R':%d, 'G':%d, 'B':%d, 'raw':[%d, %d, %d]}\n",
					ls_color_names[ls->c],
					ls->hsl.h, ls->hsl.s, ls->hsl.l,
					ls->rgb.r, ls->rgb.g, ls->rgb.b,
					ls->raw_r, ls->raw_g, ls->raw_b
				);
			}
		}
		return 0;

	case CMD_LUMI:
		{
			int pattern = -1;
			if(argc > 2) {
				int idx;
				sys_verify(!xtoi(argv[2], &idx));
				sys_verify(idx < ls_n);
				pattern = 1 << idx;
			}

			printf("<%+d, {", ls_n);
			for(int i = 0; i < ls_n; i ++) {
				if(((1 << i) & pattern) == 0) continue;
				printf("'C%d': %d, ", i, ls_list[i].raw_y);
			}
			printf("}\n");
		}
		return 0;

	case CMD_READ:
		if(argc > 2){
			int idx = 0;
			color_hsl_t hsf;
			sys_verify(!xtoi(argv[2], &idx));
			sys_verify(idx < ls_n);

			hsl2float(&ls_list[idx].hsl, &hsf);
			printf("<%+d, {'H': %.3f, 'S': %.3f, 'L': %.3f}\n",
				ls_list[idx].f,
				hsf.h,
				hsf.s,
				hsf.l
			);
		}
		else {
			//read all, to be used by ls3_read()@cpd_ctrl.py
			printf("<%+d, [", ls_n);
			for(int i = 0; i < ls_n; i ++) {
				color_hsl_t hsf;
				hsl2float(&ls_list[i].hsl, &hsf);
				printf("%.3f,%.3f,%.3f, ",
					hsf.h,
					hsf.s,
					ls_list[i].f ? - hsf.l : hsf.l
				);
			}
			printf("]\n");
		}
		return 0;

	case CMD_WCAL:
		if(argc == 2) ls3_dump_wcal();
		else {
			int idx;
			ltr381_raw_t raw;
			sys_verify(!xtoi(argv[2], &idx));
			sys_verify(idx < LS_N);

			emsg = CMD_ERR_CNDS;
			sys_verify(cpd_status != STATUS_BUSY);

			emsg = CMD_ERR_EXEC;
			sys_verify(!bsp_select(idx));
			sys_verify(!ltr381_read_raw(&raw));
			if(!shell_is_muted(NULL)) printf("raw: {'r':%d, 'g':%d, 'b': %d}\n",
				raw.r, raw.g, raw.b
			);
			sys_verify(!wcal_calcu_factor(raw.r, raw.g, raw.b, &ls_wcal[idx]));
			printf("<+0, %s\n", wcal_dump(&ls_wcal[idx]));
		}
		return 0;

	case CMD_LCMP:
		sys_verify(argc >= 3);
		{
			int lux;
			sys_verify(!xtoi(argv[2], &lux));
			sys_verify((lux >= 0) && (lux <= 255));
			ls3_lcmp = lux;
		}
		break;
	case CMD_WCMP:
		sys_verify(argc >= 3);
		{
			int lux;
			sys_verify(!xtoi(argv[2], &lux));
			sys_verify((lux >= 0) && (lux <= 255));
			ls3_wcmp = lux;
		}
		break;
	case CMD_SCMP:
		sys_verify(argc >= 3);
		{
			int sat;
			sys_verify(!xtoi(argv[2], &sat));
			sys_verify((sat >= 0) && (sat <= 255));
			ls3_scmp = sat;
		}
		break;

	case CMD_CLUT:
		if(argc == 2) {
			ls3_dump_clut();
			return 0;
		}
		else {
			if(!strcmp(argv[2], "def")) memcpy(ls_clut, ls_clut_def, sizeof(ls_clut));
			else sys_verify(!cmd_ls3_update_clut(argv[2]));
		}
		break;

	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

cmd_t cmd_ls3 = {"ls3", cmd_ls3_func, "ls3 cmds"};
DECLARE_SHELL_CMD(cmd_ls3)
