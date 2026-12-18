/**
 *  hpsensor.c
 *  miaofng@2021-06-10 initial version
 *  miaofng@2021-10-01 separate bsp driver & new algo for mqx alarm check
 *
 */

#include "ulp/sys.h"
#include "ulp/led.h"
#include "ulp/nvm.h"
#include "shell/cmd.h"
#include "hpsensor.h"
#include <string.h>

static sensor_mq_t sensor_mq_list[NR_OF_MQ];
static sensor_ts_t sensor_ts_list[NR_OF_TS];
static time_t sensor_timer;

sensor_config_t sensor_config __nvm;
static const sensor_config_t sensor_config_def = {
	.mq2_mv_max = 200,
	.mq8_mv_max = 200,
	.mqx_mv_max = 0, //disable

	.mq2_mv_min = 10, //>= 10mV
	.mq8_mv_min = 10, //>= 10mV
	.mqx_mv_min = 10, //>= 10mV

	.mqx_ms_max = 2000, //unit: mS

	.ts0_cel_max = 70.0,
	.ts1_cel_max = 0, //disable
};

const char *sensor_name[] = {
	"MQ2",
	"MQ8",
	"MQX",
	"TS0",
	"TS1",
};

const sys_emsg_t sys_emsg_list[] = {
	{E_SENSOR_MQ2,         "MQ2"},
	{E_SENSOR_MQ8,         "MQ8"},
	{E_SENSOR_MQX,         "MQX"},
	{E_SENSOR_TS0,         "TS0"},
	{E_SENSOR_TS1,         "TS1"},

	{E_ADC,                "ADC"},
	{E_OK,                 "OK"},
};

static void sensor_init(void)
{
	sys_emsg = NULL; //force to use sys_emsg_list
	if(nvm_is_null()) {
		memcpy(&sensor_config, &sensor_config_def, sizeof(sensor_config_t));
	}

	bsp_init();
	if(nvm_is_null()) sys_error("nvm is null, using default .. \n");
	printf(ANSI_FONT_GREEN);
	printf("nvm settings:\n");
	printf("mqx_ms_max = %04u mS, max Σinterval\n", sensor_config.mqx_ms_max);
	printf("mq2_mv_max = %04u mV, max ΣmV\n", sensor_config.mq2_mv_max);
	printf("mq8_mv_max = %04u mV, max ΣmV\n", sensor_config.mq8_mv_max);
	printf("mqx_mv_max = %04u mV, max ΣmV\n", sensor_config.mqx_mv_max);
	printf("mq2_mv_min = %04u mV, min Σdelta mV\n", sensor_config.mq2_mv_min);
	printf("mq8_mv_min = %04u mV, min Σdelta mV\n", sensor_config.mq8_mv_min);
	printf("mqx_mv_min = %04u mV, min Σdelta mV\n", sensor_config.mqx_mv_min);
	printf("   ts0_max = %04d CEL\n", sensor_config.ts0_cel_max);
	printf("   ts1_max = %04d CEL\n", sensor_config.ts1_cel_max);
	printf(ANSI_FONT_DEF);

	memset(sensor_mq_list, 0x00, sizeof(sensor_mq_list));
	sensor_mq_list[SENSOR_MQ2].mv_max = sensor_config.mq2_mv_max;
	sensor_mq_list[SENSOR_MQ8].mv_max = sensor_config.mq8_mv_max;
	sensor_mq_list[SENSOR_MQX].mv_max = sensor_config.mqx_mv_max;
	sensor_mq_list[SENSOR_MQ2].mv_min = sensor_config.mq2_mv_min;
	sensor_mq_list[SENSOR_MQ8].mv_min = sensor_config.mq8_mv_min;
	sensor_mq_list[SENSOR_MQX].mv_min = sensor_config.mqx_mv_min;

	memset(sensor_ts_list, 0x00, sizeof(sensor_ts_list));
	sensor_ts_list[0].cel_max = sensor_config.ts0_cel_max;
	sensor_ts_list[1].cel_max = sensor_config.ts1_cel_max;

	//apply a big boot delay to avoid power-up unstable
	sensor_timer = time_get(SENSOR_BOOT_MS);
}

/*idx := 0/1/2*/
static int mq_check(int idx, sensor_mq_t *mq)
{
	int alarm = 0;
	int warn = mq->error ? 1 : 0;
	warn = mq->ma < SENSOR_MQ_MA_MIN ? 1 : 0;
	warn = mq->mv < SENSOR_MQ_MV_MIN ? 1 : 0;

	//check sensor voltage increment
	int inc = mq->mv - mq->mv_old;
	mq->mv_old = mq->mv;
	if(inc >= mq->mv_min) {
		if(mq->timer) {
			if(time_left(mq->timer) > 0) {
				mq->mv_inc += inc;
			}
		}
		mq->timer = time_get(sensor_config.mqx_ms_max);
	}

	//timeout process
	if(mq->timer) {
		if(time_left(mq->timer) < 0) {
			mq->timer = 0;
			mq->mv_inc = 0;
		}
	}

	if(mq->mv_inc > mq->mv_max) {
		warn = 1;
		if(mq->mv_inc > 5000) { //to avoid overflow
			mq->mv_inc = 5000;
		}
	}

	//alarm check & warn counter process
	if(warn != mq->warn) {
		mq->warn = warn;
		bsp_warn(SENSOR_MQ2 + idx, warn);
	}

	int warn_cnt = mq->warn_cnt;
	warn_cnt += warn ? 1 : -1;
	warn_cnt = warn_cnt < 0 ? 0 : warn_cnt;
	if(warn_cnt >= SENSOR_WARN_CNT_MAX) {
		warn_cnt = SENSOR_WARN_CNT_MAX;
		alarm = 1;
	}
	mq->warn_cnt = (uint16_t) warn_cnt;
	return alarm;
}

/*idx := 0 or 1*/
static int ts_check(int8_t idx, sensor_ts_t *ts)
{
	int alarm = 0;
	int warn = ts->error ? 1 : 0;
	warn = ts->cel >= ts->cel_max ? 1 : warn;

	//alarm check & warn counter process
	if(warn != ts->warn) {
		ts->warn = warn;
		bsp_warn(SENSOR_TS0 + idx, warn);
	}

	int warn_cnt = ts->warn_cnt;
	warn_cnt += warn ? 1 : -1;
	warn_cnt = warn_cnt < 0 ? 0 : warn_cnt;
	if(warn_cnt >= SENSOR_WARN_CNT_MAX) {
		warn_cnt = SENSOR_WARN_CNT_MAX;
		alarm = 1;
	}
	ts->warn_cnt = (uint16_t) warn_cnt;
	return alarm;
}

static void sensor_update(void)
{
	int ecode = 0;
	bsp_update();
	if(bsp_key_pressed()) {
		sys_reset();
	}

	if(time_left(sensor_timer) < 0) {
		sensor_timer = time_get(SENSOR_T_MS);

		//read mq
		for(int mqx = 0; mqx < NR_OF_MQ; mqx ++) {
			sensor_mq_t *mq = &sensor_mq_list[mqx];
			bsp_mq_get(mqx, mq);
		}

		//read ts
		for(int tsx = 0; tsx < NR_OF_TS; tsx ++) {
			sensor_ts_t *ts = &sensor_ts_list[tsx];
			if(ts->cel_max) { //enabled
				bsp_ts_get(tsx, ts);
			}
		}

		//check mq
		for(int mqx = 0; mqx < NR_OF_MQ; mqx ++) {
			sensor_mq_t *mq = &sensor_mq_list[mqx];
			if(mq->mv_max) { //enabled
				ecode = E_SENSOR_MQ2 + mqx;
				sys_verify(!mq_check(mqx, mq));
			}
		}

		//check ts
		for(int tsx = 0; tsx < NR_OF_TS; tsx ++) {
			sensor_ts_t *ts = &sensor_ts_list[tsx];
			if(ts->cel_max) { //enabled
				ecode = E_SENSOR_TS0 + tsx;
				sys_verify(!ts_check(tsx, ts));
			}
		}
	}

	ecode = 0;
error:
	if(ecode) sys_ecode = ecode;
}

void main(void)
{
	sys_init();
	sensor_init();
	enableInterrupts();
	while(1) {
		int ecode = sys_ecode;
		sys_update();
		sensor_update();
		if(sys_ecode != ecode) {
			bsp_alarm(sys_ecode);
		}
	}
}

/*stm8l052 flash is overflow when scanf with float support:(
*/
static int cmd_sensor_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"sensor config [2000]       query or config mq Σms.max\n"
		"sensor status              query for all sensor current status\n"
		"sensor mq2 [50 [5]]        query or set mq2/8/x Σmv.max and Σmv.min\n"
		"sensor ts0 [70]            query or set ts0/1 alarm CEL\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_CONFIG,
		CMD_STATUS,

		CMD_MQ2,
		CMD_MQ8,
		CMD_MQX,

		CMD_TS0,
		CMD_TS1,
	};

	const char *cmd_list[] = {
		"config",
		"status",

		"mq2",
		"mq8",
		"mqx",
		"ts0",
		"ts1",
	};

	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_CONFIG:
		if(argc > 2) {
			int ms;
			sys_verify(!xtoi(argv[2], &ms));
			sys_verify(ms > 0);
			sensor_config.mqx_ms_max = ms;
			break;
		}

		printf("<+0, {'MQ':[%d, %d, %d], 'TS':[%d, %d], 'Σmv':[%d, %d, %d], 'Σms': %d}\n",
			sensor_config.mq2_mv_max,
			sensor_config.mq8_mv_max,
			sensor_config.mqx_mv_max,
			sensor_config.ts0_cel_max,
			sensor_config.ts1_cel_max,
			sensor_config.mq2_mv_min,
			sensor_config.mq8_mv_min,
			sensor_config.mqx_mv_min,
			sensor_config.mqx_ms_max
		);
		return 0;
	case CMD_STATUS:
		printf("<+0, {'MQ':[%04d, %04d, %04d], 'TS':[%02d, %02d]}\n",
			sensor_mq_list[SENSOR_MQ2].mv,
			sensor_mq_list[SENSOR_MQ8].mv,
			sensor_mq_list[SENSOR_MQX].mv,
			(int) sensor_ts_list[0].cel,
			(int) sensor_ts_list[1].cel
		);
		return 0;
	case CMD_MQ2:
	case CMD_MQ8:
	case CMD_MQX:
		if(argc > 2) {
			int vmax;
			sys_verify(!xtoi(argv[2], &vmax));
			sys_verify((vmax >= 0) && (vmax <= 2500));

			sensor_config.mq2_mv_max = (cmd == CMD_MQ2) ? vmax : sensor_config.mq2_mv_max;
			sensor_config.mq8_mv_max = (cmd == CMD_MQ8) ? vmax : sensor_config.mq8_mv_max;
			sensor_config.mqx_mv_max = (cmd == CMD_MQX) ? vmax : sensor_config.mqx_mv_max;

			if(argc > 3) {
				int vmin;
				sys_verify(!xtoi(argv[3], &vmin));
				sys_verify(vmin > 0);
				sensor_config.mq2_mv_min = (cmd == CMD_MQ2) ? vmin : sensor_config.mq2_mv_min;
				sensor_config.mq8_mv_min = (cmd == CMD_MQ8) ? vmin : sensor_config.mq8_mv_min;
				sensor_config.mqx_mv_min = (cmd == CMD_MQX) ? vmin : sensor_config.mqx_mv_min;
			}
			break;
		}

		if(1) { //show sensor status
			sensor_mq_t *mq = &sensor_mq_list[cmd - CMD_MQ2];
			printf("<+0, {'mV':%04d, 'mA':%04d, 'ΣmV':%04d, 'warn':%d, 'cnt':%d}\n",
				mq->mv, mq->ma, mq->mv_inc, mq->warn, mq->warn_cnt
			);
		}
		return 0;

	case CMD_TS0:
	case CMD_TS1:
		if(argc > 2) {
			int tmax; //unit: cel
			sys_verify(!xtoi(argv[2], &tmax));
			sys_verify((tmax >= 0) && (tmax <= 150));
			sensor_config.ts0_cel_max = (cmd == CMD_TS0) ? tmax : sensor_config.ts0_cel_max;
			sensor_config.ts1_cel_max = (cmd == CMD_TS1) ? tmax : sensor_config.ts1_cel_max;
			break;
		}

		if(1) {
			sensor_ts_t *ts = &sensor_ts_list[cmd - CMD_TS0];
			int cel = (int) ts->cel;
			printf("<%+d, %s(unit: CEL)\n", cel, cmd_list[cmd]);
		}
		return 0;

	default:
		sys_verify(1 == 0);
		break;
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

const cmd_t cmd_sensor = {"sensor", cmd_sensor_func, "sensor cmds"};
DECLARE_SHELL_CMD(cmd_sensor)
