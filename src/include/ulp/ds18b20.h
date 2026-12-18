/**
 *  \file ds18b20.h
 *  \brief
 *  2021-06-15 initial version by miaofng
 */

#ifndef __DS18B20_H__
#define __DS18B20_H__

#include "ulp/sys.h"

enum {
	DS18B20_E_OK,
	DS18B20_E_BUS, //bus keep low level
	DS18B20_E_NAK, //no slave response
	DS18B20_E_BUSY, //adc is busy on conversion
};

typedef struct {
	//int gpio;
	/*common gpio driver is too slow for stm8 mcu :( */
	void (*dq_set)(void);
	void (*dq_clr)(void);
	int  (*dq_get)(void);
} ds18b20_t;

//for cmd i/f
extern const ds18b20_t *ds18b20_cmd;

/*note:!!!
ds18b20 has very strict timing! Disable the system interrupt
before calling these functions
*/
int ds18b20_reset(const ds18b20_t *); //0 indicates slave exist
int ds18b20_start_convert(const ds18b20_t *);
int ds18b20_poll(const ds18b20_t *);
int ds18b20_read(const ds18b20_t *slave, float *result);

#endif /* __DS18B20_H__ */
