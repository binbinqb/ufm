/*
*	miaofng@2010 initial version
*/
#ifndef __ADC_H_
#define __ADC_H_

#include <stdint.h>
#include "ulp/config.h"

enum {
#if CONFIG_CPU_STM8L == 1
	AIN00 = (0x0301L << 8) + 0x00,
	AIN01 = (0x0302L << 8) + 0x01,
	AIN02 = (0x0304L << 8) + 0x02,
	AIN03 = (0x0308L << 8) + 0x03,
	AIN04 = (0x0310L << 8) + 0x04,
	AIN05 = (0x0320L << 8) + 0x05,
	AIN06 = (0x0340L << 8) + 0x06,
	AIN07 = (0x0380L << 8) + 0x07,

	AIN08 = (0x0201L << 8) + 0x08,
	AIN09 = (0x0202L << 8) + 0x09,
	AIN10 = (0x0204L << 8) + 0x0A,
	AIN11 = (0x0208L << 8) + 0x0B,
	AIN12 = (0x0210L << 8) + 0x0C,
	AIN13 = (0x0220L << 8) + 0x0D,
	AIN14 = (0x0240L << 8) + 0x0E,
	AIN15 = (0x0280L << 8) + 0x0F,

	AIN16 = (0x0101L << 8) + 0x10,
	AIN17 = (0x0102L << 8) + 0x11,
	AIN18 = (0x0104L << 8) + 0x12,
	AIN19 = (0x0108L << 8) + 0x13,
	AIN20 = (0x0110L << 8) + 0x14,
	AIN21 = (0x0120L << 8) + 0x15,
	AIN22 = (0x0140L << 8) + 0x16,
	AIN23 = (0x0180L << 8) + 0x17,

	AIN24 = (0x0001L << 8) + 0x18,
	AIN25 = (0x0002L << 8) + 0x19,
	AIN26 = (0x0004L << 8) + 0x1A,
	AIN27 = (0x0008L << 8) + 0x1B,

	VREF_INT  = (0x0010L << 8) + 0x1C,
	TS        = (0x0020L << 8) + 0x1D,
#else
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

#if CONFIG_CPU_CM32M10X == 1
	AIN_1V2   = AIN00,
	AIN_2V048 = AIN18,
	AIN_TS    = AIN17,
#endif

#if CONFIG_CPU_N32G032X == 1
	AIN_TS    = AIN16,
	AIN_1V2   = AIN17,
	AIN_VREFP = AIN18,
	AIN_OPA   = AIN06, //opamp_out
#endif

#if CONFIG_CPU_CH32F20X == 1
	AIN_TS    = AIN16,
	AIN_1V2   = AIN17,
#endif

#if CONFIG_CPU_HC32L13X == 1
	OPA0 = AIN24,
	OPA1,
	OPA2,
	AVCC_DIV_3,
	TS,
	VREF_1V2,
#endif

#if CONFIG_CPU_STM32G0XX == 1
	AIN_TS   = AIN12,
	AIN_1V2  = AIN13,
	AIN_VBAT = AIN14,
#endif

#endif
};

typedef struct {
	int32_t ainx   : 8;
	float gain; //vx = vadc * gain
	const char *name;
} adc_ch_t;

/*
hc32l13x:
- when ibuf = 1, at most 200ksps
- when with vref_int, at most 200ksps
- with vref_ext, at most 1msps@3v3, or 500ksps@vdd>2v4
*/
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

