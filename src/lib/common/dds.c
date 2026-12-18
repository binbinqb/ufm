/*
 * misc helper routines for ulp platform
 *
 * miaofng@2013-7-22 initial version
 *
 */

#include "ulp/sys.h"
#include "common/dds.h"
#include "linux/list.h"
#include "linux/log2.h"
#include <stdarg.h>
#include <string.h>
#include <math.h>

#define VERIFY_VREF(v) sys_verify((v >= 0.1f) && (v <= 3.4f))
#define VERIFY_GAIN(v) sys_verify(v >= 0.0f)
#define VERIFY_VAMP(v) sys_verify((v >= 0.0f) && (v <= 3.4f))
#define VERIFY_VOFS(v) sys_verify((v >= -3.4f) && (v <= 3.4f))
#define VERIFY_FS(hz)  sys_verify(hz >= 1e3f)
#define VERIFY_FO(hz)  sys_verify(hz >= 0)

#define name_default "CH0"
static LIST_HEAD(dds_channels);

static dds_t* dds_ch_search(const char *name)
{
	dds_t *dds, *ret = NULL;
	struct list_head *pos;

	list_for_each(pos, &dds_channels) {
		dds = list_entry(pos, dds_t, list);
		if(!strcmp(dds->name, name)) {
			ret = dds;
			break;
		}
	}

	return ret;
}

dds_t* dds_init(int points, int bits, const char *name)
{
	dds_t *dds, *ret = NULL;
	int log2_points;

	sys_verify((points >= 8) && (points <= 32768));
	sys_verify((bits >= 6) && (bits <= 16));
	name = name ? name : name_default;
	sys_verify(dds_ch_search(name) == NULL);

	log2_points = __ilog2_u32(points);
	points = 1 << log2_points;
	dds = sys_malloc(sizeof(dds_t));
	sys_verify(dds != NULL);

	memset(dds, 0x00, sizeof(dds_t));
	dds->name = name;
	dds->points = 1 << log2_points;
	dds->log2_points = log2_points;
	dds->bits_per_sample = bits;
	dds->gain = 1;
	dds->vref = 2.5;
	list_add(&dds->list, &dds_channels);

	ret = dds;
error:
	if(ret == NULL) {
		if(dds) sys_free(dds);
	}
	return ret;
}

static int dds_generate_sin(dds_t *dds)
{
	int ecode = -1;
	float angle = 0;
	float delta = 2*3.1415926 / dds->points;
	float value;

	if(dds->wav) {
		sys_free(dds->wav);
		dds->wav = NULL;
	}

	//sin only needs to store 1/4T waveform
	int points = dds->points >> 2;
	dds->wav = sys_malloc(points << 1);
	sys_verify(dds->wav != NULL);

	for(int i = 0; i < points; i ++) {
		//value = arm_sin_f32(angle); //range [-1, 1]
		value = (float) (sin(angle) * 0.5);
		angle += delta;

		//considering the play speed, convert wav to q15
		dds->wav[i] = (q15_t)(value * (1 << 15));
	}

	ecode = 0;
error:
	return ecode;
}

int dds_generate(dds_t *dds, dds_wavform_t wav, ...)
{
	int ecode = -1;
	va_list args;
	va_start(args, wav);

	sys_verify(dds != NULL);
	dds->wav_type = wav;

	switch(wav) {
	case DDS_SIN:
		sys_verify(!dds_generate_sin(dds));
		break;

	case DDS_PWM: //note: pwm do not needs waveform memory
		{
			float duty = (float) va_arg(args, double);
			sys_verify((duty >= 0.0f) && (duty <= 1.0f));
			dds->duty = duty;
		}
		break;

	default:
		sys_verify(1 == 0);
	}

	ecode = 0;
error:
	va_end(args);
	return ecode;
}

int dds_play_option(dds_t *dds, dds_play_option_t option, ...)
{
	int ecode = -1;
	float v;
	va_list args;
	va_start(args, option);

	sys_verify(dds != NULL);
	v = (float) va_arg(args, double);

	switch(option) {
	case DDS_VREF:
		VERIFY_VREF(v);
		dds->vref = v;
		break;
	case DDS_GAIN:
		VERIFY_GAIN(v);
		dds->gain = v;
		break;
	case DDS_VAMP:
		v /= dds->gain;
		VERIFY_VAMP(v);
		sys_verify(v <= dds->vref);
		dds->vamp = v;
		break;
	case DDS_VOFS:
		v /= dds->gain;
		VERIFY_VOFS(v);
		dds->vofs = v;
		break;
	case DDS_FS:
		VERIFY_FS(v);
		dds->fs = v;
		break;
	case DDS_FO:
		VERIFY_FO(v);
		dds->fo = v;
		break;
	default:
		sys_verify(1 == 0);
	}

	ecode = 0;
error:
	return ecode;
}

static q15_t dds_play_sin_table_loop_up(dds_t *dds, int idx)
{
	idx &= (dds->points - 1);
	if((idx == 0) && dds->play_idx) {
		//trunc to 0, to avoid play_nts overflow
		dds->play_nts = 0;
	}
	dds->play_idx = idx;

#if 0 //full table
	q15_t wav = dds->wav[idx]
#else //1/4 table
	int log2_points = dds->log2_points - 2;
	int points = 1 << log2_points;

	int sector = idx >> log2_points;
	idx &= (points - 1);

	q15_t wav;
	switch(sector & 0x03) {
	case 0:
		wav = dds->wav[idx];
		break;
	case 2:
		wav = - dds->wav[idx];
		break;
	case 1:
		wav = dds->wav[points - idx - 1];
		break;
	default:
		wav = -dds->wav[points - idx - 1];
		break;
	}
#endif
	return wav;
}

int dds_play(dds_t *dds, uint16_t *data, int nsample)
{
	int ecode = -1;
	sys_verify(dds != NULL);
	VERIFY_FS(dds->fs);
	VERIFY_FO(dds->fo);
	sys_verify(dds->fo < dds->fs);
	VERIFY_VREF(dds->vref);
	VERIFY_VAMP(dds->vamp);
	VERIFY_VOFS(dds->vofs);

	{
		float factor = dds->points * dds->fo / dds->fs;

		float gain = dds->vamp / dds->vref;
		float ofst = dds->vofs / dds->vref;

		//in fact q12 to avoid overflow
		q15_t q_gain = (q15_t)(gain * (1 << 12));
		int q_ofst = (int)(ofst * (1 << dds->bits_per_sample));

		int dac_max = (1 << dds->bits_per_sample) -1;
		for(int i = 0; i < nsample; i ++, dds->play_nts ++) {
			uint32_t idx = (uint32_t)(dds->play_nts * factor);
			q15_t q_wav = dds_play_sin_table_loop_up(dds, idx);

			//convert wav to dac data
			int wav = q_wav * q_gain; //note: q15*q15=q30
			wav = wav >> 15; //convert back to q_15
			wav = wav >> (12 - dds->bits_per_sample);
			wav += q_ofst;

			//do over-range limit
			wav = wav < 0 ? 0 : wav;
			wav = wav > dac_max ? dac_max : wav;
			data[i] = (uint16_t) wav;
		}
	}

	ecode = 0;
error:
	return ecode;
}

#include "shell/cmd.h"
static int cmd_dds_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"dds info           display current dds info\n"
		"dds vamp xx        change output amplitude\n"
		"dds vofs xx        change output dc offst\n"
		"dds freq xx        change output freq\n"
		"dds gain xx        change opa/res divider gain\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_INFO,
		CMD_VAMP,
		CMD_VOFS,
		CMD_FREQ,
		CMD_GAIN,
	};

	float v;
	const char *cmd_list[] = {"info", "vamp", "vofs", "freq", "gain"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;
	sys_verify(cmd >= 0);
	if(argc >= 3) {
		sys_verify(sscanf(argv[2], "%f", &v) == 1);
	}

	dds_t *dds_cmd = NULL;
	emsg = CMD_ERR_CNDS;
	sys_verify(!list_empty(&dds_channels));
	emsg = CMD_ERR_PARA;
	dds_cmd = list_first_entry(&dds_channels, dds_t, list);

	switch(cmd) {
	case CMD_INFO:
		printf("<+0, {'vref':%.3f, 'gain':%.3f, 'vamp':%.3f, 'vofs':%.3f, 'freq':%.3f}\n",
			dds_cmd->vref,
			dds_cmd->gain,
			dds_cmd->vamp * dds_cmd->gain,
			dds_cmd->vofs * dds_cmd->gain,
			dds_cmd->fo
		);
		return 0;
	case CMD_GAIN:
		sys_verify(argc >= 3);
		VERIFY_GAIN(v);
		dds_play_option(dds_cmd, DDS_GAIN, v);
		break;

	case CMD_VAMP:
		sys_verify(argc >= 3);
		VERIFY_VAMP(v / dds_cmd->gain);
		dds_play_option(dds_cmd, DDS_VAMP, v);
		break;

	case CMD_VOFS:
		sys_verify(argc >= 3);
		VERIFY_VOFS(v / dds_cmd->gain);
		dds_play_option(dds_cmd, DDS_VOFS, v);
		break;

	case CMD_FREQ:
		sys_verify(argc >= 3);
		VERIFY_FO(v);
		dds_play_option(dds_cmd, DDS_FO, v);
		break;

	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_dds = {"dds", cmd_dds_func, "dds debug cmds"};
DECLARE_SHELL_CMD(cmd_dds)
