/*
 *	miaofng@2022-12-17 initial version
 */
#include "ulp/sys.h"
#include "ulp/dac.h"
#include <string.h>
#include "ch32f20x_rcc.h"
#include "ch32f20x_dac.h"

#define DACx DAC
#define NR_OF_CH (sizeof(ll_dac_ch_list)/sizeof(ll_dac_ch_list[0]))
static const dac_cfg_t *dac_cfg = NULL;
static const uint32_t ll_dac_ch_list[] = {
	DAC_Channel_1,
	DAC_Channel_2
};

#define DAC_ALIGN DAC_Align_12b_R

static int dac_init(const dac_cfg_t *cfg)
{
	DAC_InitTypeDef DAC_InitType = {0};
	RCC_APB1PeriphClockCmd(RCC_APB1Periph_DAC, ENABLE);

	dac_cfg = cfg;
	sys_assert(dac_cfg->nr_of_ch <= NR_OF_CH);
	for(int i = 0; i < dac_cfg->nr_of_ch; i ++) {
		const dac_ch_t *dac_ch = &dac_cfg->ch_list[i];
		uint32_t ll_dac_ch;

		sys_assert(dac_ch->dacx < NR_OF_CH);
		ll_dac_ch = ll_dac_ch_list[dac_ch->dacx];

		DAC_StructInit(&DAC_InitType);
		DAC_InitType.DAC_Trigger = DAC_Trigger_None;
		DAC_InitType.DAC_WaveGeneration = DAC_WaveGeneration_None;
		DAC_InitType.DAC_LFSRUnmask_TriangleAmplitude = DAC_LFSRUnmask_Bit0;
		DAC_InitType.DAC_OutputBuffer = dac_ch->obuf ?
			DAC_OutputBuffer_Enable : DAC_OutputBuffer_Disable;
		DAC_Init(ll_dac_ch, &DAC_InitType );
		DAC_Cmd(ll_dac_ch, ENABLE);
	}
	return 0;
}

static int dac_set_fast(int dacx, int data)
{
	volatile uint32_t *preg = dacx ? &DACx->R12BDHR2 : &DACx->R12BDHR1;
	*preg = data;
	return 0;
}

const dac_ch_t* dac_get_ch(const char *name)
{
	const dac_ch_t *dac_ch = NULL;
	for(int i = 0; i < dac_cfg->nr_of_ch; i ++) {
		const dac_ch_t *ch = &dac_cfg->ch_list[i];
		if(!strcmp(name, ch->name)) {
			dac_ch = ch;
			break;
		}
	}
	return dac_ch;
}

static int dac_set(const char *name, float v)
{
	int ecode = -1;
	const dac_ch_t *dac_ch = dac_get_ch(name);
	sys_verify(dac_ch != NULL);
	{
		float vdac = v / dac_ch->gain;
		int data = (int)(vdac * 4096 / dac_cfg->vref);
		data = data > 4095 ? 4095 : data;
		sys_verify(!dac_set_fast(dac_ch->dacx, data));
	}

	ecode = 0;
error:
	return ecode;
}

static int dac_get(const char *name, float *v)
{
	int ecode = -1;
	const dac_ch_t *dac_ch = dac_get_ch(name);
	sys_verify(dac_ch != NULL);
	{
		int d = dac_ch->dacx ? DACx->DOR2 : DACx->DOR1;
		float vdac = d * dac_cfg->vref / 4096;
		if(v != NULL) *v = vdac * dac_ch->gain;
	}

	ecode = 0;
error:
	return ecode;
}

const dac_cfg_t* dac_get_cfg(void)
{
	return dac_cfg;
}

const dac_t dac0 = {
	.init     = dac_init,
	.set      = dac_set,
	.get      = dac_get,
	.set_fast = dac_set_fast,
	.get_ch   = dac_get_ch,
	.get_cfg  = dac_get_cfg,
};
