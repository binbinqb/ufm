/*
 *	miaofng@2022-12-17 initial version
 */
#include "ulp/sys.h"
#include "ulp/dac.h"
#include <string.h>
#include "stm32g0xx.h"
#include "stm32g0xx_ll_dac.h"
#include "stm32g0xx_ll_dma.h"
#include "stm32g0xx_ll_bus.h"

#define DACx DAC1
#define NR_OF_CH (sizeof(ll_dac_ch_list)/sizeof(ll_dac_ch_list[0]))
static const dac_cfg_t *dac_cfg = NULL;
static const uint32_t ll_dac_ch_list[] = {
	LL_DAC_CHANNEL_1,
	LL_DAC_CHANNEL_2
};

static int dac_init(const dac_cfg_t *cfg)
{
	LL_DAC_InitTypeDef DAC_InitStruct = {0};
	LL_APB1_GRP1_EnableClock(LL_APB1_GRP1_PERIPH_DAC1);

	dac_cfg = cfg;
	sys_assert(dac_cfg->nr_of_ch <= NR_OF_CH);
	for(int i = 0; i < dac_cfg->nr_of_ch; i ++) {
		const dac_ch_t *dac_ch = &dac_cfg->ch_list[i];
		uint32_t ll_dac_ch;

		sys_assert(dac_ch->dacx < NR_OF_CH);
		ll_dac_ch = ll_dac_ch_list[dac_ch->dacx];

		LL_DAC_StructInit(&DAC_InitStruct);
		DAC_InitStruct.TriggerSource = LL_DAC_TRIG_SOFTWARE;
		DAC_InitStruct.WaveAutoGeneration = LL_DAC_WAVE_AUTO_GENERATION_NONE;
		DAC_InitStruct.OutputBuffer = dac_ch->obuf ? \
			LL_DAC_OUTPUT_BUFFER_ENABLE : LL_DAC_OUTPUT_BUFFER_DISABLE;
		DAC_InitStruct.OutputConnection = LL_DAC_OUTPUT_CONNECT_GPIO;
		DAC_InitStruct.OutputMode = LL_DAC_OUTPUT_MODE_NORMAL;
		LL_DAC_Init(DACx, ll_dac_ch, &DAC_InitStruct);
		LL_DAC_DisableTrigger(DACx, ll_dac_ch);
		LL_DAC_Enable(DACx, ll_dac_ch);
	}
	return 0;
}

static int dac_set_fast(int dacx, int data)
{
	volatile uint32_t *preg = dacx ? &DACx->DHR12R2 : &DACx->DHR12R1;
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
