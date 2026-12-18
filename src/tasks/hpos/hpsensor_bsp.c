/**
 *  hpsensor_bsp.c
 *  miaofng@2021-10-01 initial version
 *
 */

#include "ulp/sys.h"
#include "ulp/led.h"
#include "ulp/gpio.h"
#include "ulp/adc.h"
#include "ulp/nvm.h"
#include "shell/cmd.h"
#include "ulp/ds18b20.h"
#include "hpsensor.h"

#define KEY_MS_UPDATE 10
#define KEY_MS_PRESS  100
#define KEY_MS_HOLD   3000
static time_t bsp_key_timer; //for key detection(unit: mS)
static int bsp_key_pressed_ms;

GPIO_DECLARE(GPIO_PP0, PE0, LED_R)
GPIO_DECLARE(GPIO_PP0, PE1, LED_G)
GPIO_DECLARE(GPIO_PP0, PE2, LED_MQ2)
GPIO_DECLARE(GPIO_PP0, PE3, LED_MQ8)
GPIO_DECLARE(GPIO_PP0, PE4, LED_MQX)
GPIO_DECLARE(GPIO_PP1, PE7, ENAC)

#if CONFIG_BOARD_ERP == 3632
GPIO_DECLARE(GPIO_PP1, PE5, ENVH)
GPIO_DECLARE(GPIO_PP0, PC0, BEEPER)
#else
GPIO_DECLARE(GPIO_PP0, PF0, BEEPER)
GPIO_DECLARE(GPIO_PP0, PB3, LED_TS0)
GPIO_DECLARE(GPIO_PP0, PB2, LED_TS1)
#endif

//key
GPIO_DECLARE(GPIO_IPU, PB1, SW_IRQ)
GPIO_DECLARE(GPIO_OD1, PD1, DS0)
GPIO_DECLARE(GPIO_OD1, PD0, DS1)

static void ds0_set(void) {GPIOD->ODR |=  (1 << 1);}
static void ds0_clr(void) {GPIOD->ODR &= ~(1 << 1);}
static int ds0_get(void) {return (GPIOD->IDR & (1 << 1)) ? 1 : 0;}

static void ds1_set(void) {GPIOD->ODR |=  (1 << 0);}
static void ds1_clr(void) {GPIOD->ODR &= ~(1 << 0);}
static int ds1_get(void) {return (GPIOD->IDR & (1 << 0)) ? 1 : 0;}

static const ds18b20_t bsp_ts_list[] = {
	{
		.dq_set = ds0_set,
		.dq_clr = ds0_clr,
		.dq_get = ds0_get,
	},
	{
		.dq_set = ds1_set,
		.dq_clr = ds1_clr,
		.dq_get = ds1_get,
	}
};

//analog input
GPIO_DECLARE(GPIO_AIN, PD2, MQ2_V)
GPIO_DECLARE(GPIO_AIN, PD3, MQ2_I)
GPIO_DECLARE(GPIO_AIN, PD4, MQ8_V)
GPIO_DECLARE(GPIO_AIN, PD5, MQ8_I)
GPIO_DECLARE(GPIO_AIN, PD6, MQX_V)
GPIO_DECLARE(GPIO_AIN, PD7, MQX_I)

static const adc_t *bsp_adc = &adc1;
static const adc_ch_t bsp_adlist[] = {
	{.ainx = AIN07, .name = "MQX_I"},
	{.ainx = AIN08, .name = "MQX_V"},
	{.ainx = AIN09, .name = "MQ8_I"},
	{.ainx = AIN10, .name = "MQ8_V"},
	{.ainx = AIN19, .name = "MQ2_I"},
	{.ainx = AIN20, .name = "MQ2_V"},
	{.ainx = VREF_INT, .name = "VREF_INT"},
};

typedef struct {
	uint8_t rank_v;
	uint8_t rank_i;
} bsp_mq_t;

static bsp_mq_t bsp_mq_list[NR_OF_MQ];

int bsp_key_pressed(void)
{
	return (bsp_key_pressed_ms >= KEY_MS_PRESS) ? 1 : 0;
}

int bsp_key_holded(void)
{
	return (bsp_key_pressed_ms >= KEY_MS_HOLD) ? 1 : 0;
}

static void bsp_key_update(void)
{
	if(time_left(bsp_key_timer) < 0) {
		bsp_key_timer = time_get(KEY_MS_UPDATE);
		int pressed = gpio_get_fast(SW_IRQ) ? 0 : 1;
		bsp_key_pressed_ms += pressed ? KEY_MS_UPDATE : (-KEY_MS_UPDATE);
		bsp_key_pressed_ms = (bsp_key_pressed_ms < 0) ? 0 : bsp_key_pressed_ms;
		bsp_key_pressed_ms = (bsp_key_pressed_ms > KEY_MS_HOLD) ? \
			KEY_MS_HOLD : bsp_key_pressed_ms;
	}
}

void bsp_ts_get(int tsx, sensor_ts_t *ts)
{
	const ds18b20_t *bsp_ts = &bsp_ts_list[tsx];
	asm("sim");
	ts->error = ds18b20_read(bsp_ts, &ts->cel);
	ds18b20_start_convert(bsp_ts);
	asm("rim");
}

void bsp_mq_get(int mqx, sensor_mq_t *mq)
{
	bsp_mq_t * bsp_mq = &bsp_mq_list[mqx];
	int32_t d;
	d = bsp_adc->read_fast(bsp_mq->rank_v);
	mq->mv = (d * 2500) >> 12;
	d = bsp_adc->read_fast(bsp_mq->rank_i);
	mq->ma = (d * 250) >> 12; //Rs = 10R
}

void bsp_init(void)
{
	bsp_key_timer = 0;
	ds18b20_cmd = sensor_config.ts0_cel_max ? &bsp_ts_list[0] : &bsp_ts_list[1];
	bsp_key_timer = time_get(KEY_MS_UPDATE);

	if(sensor_config.ts0_cel_max) {
		asm("sim");
		ds18b20_reset(&bsp_ts_list[0]);
		ds18b20_start_convert(&bsp_ts_list[0]);
		asm("rim");
	}

	if(sensor_config.ts1_cel_max) {
		asm("sim");
		ds18b20_reset(&bsp_ts_list[1]);
		ds18b20_start_convert(&bsp_ts_list[1]);
		asm("rim");
	}

	static const adc_cfg_t bsp_adcfg = {
		.vref = 2.500,
		.nr_of_ch = sizeof(bsp_adlist) / sizeof(bsp_adlist[0]),
		.ch_list = bsp_adlist,
	};

	adc_cmd = bsp_adc;
	bsp_adc->init(&bsp_adcfg);
	bsp_mq_list[SENSOR_MQ2].rank_v = (uint8_t) bsp_adc->rank("MQ2_V");
	bsp_mq_list[SENSOR_MQ2].rank_i = (uint8_t) bsp_adc->rank("MQ2_I");
	bsp_mq_list[SENSOR_MQ8].rank_v = (uint8_t) bsp_adc->rank("MQ8_V");
	bsp_mq_list[SENSOR_MQ8].rank_i = (uint8_t) bsp_adc->rank("MQ8_I");
	bsp_mq_list[SENSOR_MQX].rank_v = (uint8_t) bsp_adc->rank("MQX_V");
	bsp_mq_list[SENSOR_MQX].rank_i = (uint8_t) bsp_adc->rank("MQX_I");
	//sensor_key_gpio = gpio_handle("SW_IRQ");
}

void bsp_warn(int sensor, int y)
{
	y = y ? 1 : 0;
	switch(sensor) {
	case SENSOR_MQ2:
		gpio_set_fast(LED_MQ2, y);
		break;
	case SENSOR_MQ8:
		gpio_set_fast(LED_MQ8, y);
		break;
	case SENSOR_MQX:
		gpio_set_fast(LED_MQX, y);
		break;

	case SENSOR_TS0:
		gpio_set_fast(LED_TS0, y);
		break;
	case SENSOR_TS1:
		gpio_set_fast(LED_TS1, y);
		break;

	default:
		sys_assert(1 == 0);
	}
}

void bsp_alarm(int y)
{
	gpio_set_fast(BEEPER, y ? 1 : 0);
	gpio_set_fast(ENAC, y ? 0 : 1);
}

void bsp_update(void)
{
	bsp_key_update();
}
