/*
*	miaofng@2010 initial version
*/
#ifndef __ADC_H_
#define __ADC_H_

#include <stdint.h>
#include "ulp/config.h"

enum {
	AIN00, /*always start from 0 whatever the mcu type!*/
	AIN01,
	AIN02,
	AIN03,
	AIN04,
	AIN05,
	AIN06,
	AIN07,
	AIN08,
	AIN09,
	AIN10,
	AIN11,
	AIN12,
	AIN13,
	AIN14,
	AIN15,
	AIN16,
	AIN17,
	AIN18,
	AIN19,
	AIN20,
	AIN21,
	AIN22,
	AIN23,
	AIN24,
	AIN25,
	AIN26,
	AIN27,
	AIN28,
	AIN29,
	AIN30,
	AIN31,

};

typedef struct {
	int32_t ainx   : 8;
	float gain; //vx = vadc * gain
	const char *name;
} adc_ch_t;

typedef struct {
	float vref; //unit: V
	uint8_t ibuf : 1; //adc input buffer
	uint8_t gain : 1; //adc ch list with gain
	uint8_t nr_of_ch;
	const adc_ch_t *ch_list;
} adc_cfg_t;

typedef enum {
	ADC_IOCTL_GET_CONFIG,
	ADC_IOCTL_GET_VREF,
#if CONFIG_CPU_CVM0146 == 1
	ADC_IOCTL_GET_DMA_SCANS, /* uint32_t *, returns -1 in polling mode */
	/* The final named argument of ioctl must survive integer promotion. */
	ADC_IOCTL_FORCE_INT = 0x7fffffff,
#endif
} adc_ioctl_type_t;

typedef struct {
	int (*init)(const adc_cfg_t *cfg);
	float (*read)(const char *name);

	//api for fast access
	int (*rank)(const char *name);
	int (*read_fast)(int rank); //return raw adc value

	int (*ioctl)(adc_ioctl_type_t cmd, ...);
} adc_t;

extern const adc_t adc0;
extern const adc_t adc1;
extern const adc_t *adc_cmd;
#endif /*__ADC_H_*/

