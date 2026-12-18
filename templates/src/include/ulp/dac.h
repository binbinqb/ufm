/*
 *	miaofng@2022-12-17 initial version
 *
 */
#ifndef __DAC_H__
#define __DAC_H__

typedef struct {
	uint32_t dacx: 8;
	uint32_t obuf: 1;
	float gain; //vx = vdac * gain
	const char *name;
} dac_ch_t;

typedef struct {
	float vref;
	const dac_ch_t *ch_list;
	uint8_t nr_of_ch;
} dac_cfg_t;

typedef struct {
	int (*init)(const dac_cfg_t *);
	int (*set_fast)(int dacx, int data);
	int (*set)(const char *name, float v);
	int (*get)(const char *name, float *v);
	const dac_ch_t* (*get_ch)(const char *name);
	const dac_cfg_t* (*get_cfg)(void);
} dac_t;

//index should alway start from 0 whatever the cpu type
extern const dac_t dac0;
extern const dac_t *dac_cmd;

#endif /*__DAC_H__*/
