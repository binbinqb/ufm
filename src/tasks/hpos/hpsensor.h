/**
 *  \file hpsensor.h
 *  \brief
 *  miaofng@2021-10-01 init version
 *
 */

#ifndef __HPSENSOR_H__
#define __HPSENSOR_H__

#define SENSOR_BOOT_MS 5000
#define SENSOR_T_MS    100

typedef struct {
	int mq2_mv_max;
	int mq8_mv_max;
	int mqx_mv_max;

	int mq2_mv_min; //min voltage to trig accumulation
	int mq8_mv_min;
	int mqx_mv_min;

	//shared by mq2/8/x
	int mqx_ms_max; //max ms between two accumulation interval


	int ts0_cel_max;
	int ts1_cel_max;
} sensor_config_t;

#define NR_OF_MQ 3
#define NR_OF_TS 2

enum {
	SENSOR_MQ2,
	SENSOR_MQ8,
	SENSOR_MQX,
	SENSOR_TS0,
	SENSOR_TS1,
};

enum {
	E_OK,
	E_ADC,
	E_SENSOR_MQ2,
	E_SENSOR_MQ8,
	E_SENSOR_MQX,
	E_SENSOR_TS0,
	E_SENSOR_TS1,
};

#define SENSOR_WARN_CNT_MAX 5 //at least 5 times exceed cel_max to alarm
#define SENSOR_MQ_MA_MIN 100 //unit: mA, typ=122mA
#define SENSOR_MQ_MV_MIN 200

typedef struct {
	int mv_min;
	int mv_max; //threshold
	int mv_old;
	int mv_inc;
	int mv;

	int ma;
	uint16_t error : 1;
	uint16_t warn  : 1;
	uint16_t warn_cnt : 6;
	time_t timer;
} sensor_mq_t;

typedef struct {
	float cel_max;
	float cel;
	uint16_t error : 1; //communication error
	uint16_t warn  : 1;
	uint16_t warn_cnt : 6;
} sensor_ts_t;

extern sensor_config_t sensor_config;

void bsp_init(void);
void bsp_update(void);

int bsp_key_pressed(void);
int bsp_key_holded(void);
void bsp_mq_get(int mqx, sensor_mq_t *mq);
void bsp_ts_get(int tsx, sensor_ts_t *ts);

void bsp_warn(int sensor, int y);
void bsp_alarm(int y);

#endif
