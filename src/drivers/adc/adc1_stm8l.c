/*
*	miaofng@2021-02-14 initial version
*/

#include "ulp/sys.h"
#include "ulp/adc.h"
#include <string.h>

#define dma_ch DMA1_Channel0

const adc_cfg_t *adc_cfg = NULL;
static uint16_t *adc_fifo = NULL;

static const adc_cfg_t *adc_cfg_get(void)
{
	return adc_cfg;
}

static int adc_rank(const char *name)
{
	const adc_ch_t *ch_list = adc_cfg->ch_list;
	int rank = -1;
	for(int i = 0; i < adc_cfg->nr_of_ch; i ++) {
		if(!strcmp(ch_list[i].name, name)) {
			rank = i;
			break;
		}
	}
	return rank;
}

static void adc_SetupDMA(void *fifo, uint8_t szfifo)
{
	DMA_DeInit(dma_ch);
	DMA_Init(
		dma_ch,
		(uint32_t)fifo,
		(uint16_t)(&ADC1->DRH),
		szfifo >> 1,
		DMA_DIR_PeripheralToMemory,
		DMA_Mode_Circular,
		DMA_MemoryIncMode_Inc,
		DMA_Priority_Low,
		DMA_MemoryDataSize_HalfWord
	);
	DMA_Cmd(dma_ch, ENABLE);
	DMA_GlobalCmd(ENABLE);
}

static int adc_init(const adc_cfg_t *cfg)
{
	adc_cfg = cfg;
	CLK_PeripheralClockConfig(CLK_Peripheral_ADC1, ENABLE);
	CLK_PeripheralClockConfig(CLK_Peripheral_DMA1, ENABLE);

	/* ADC_CLK=16MHZ max_RAIN
	Ts	Ts(uS)	SLOW	FAST
	24	1.5uS 	<3KOHM	<6KOHM
	48	3uS		<6K8	<15K
	96	6uS		<15K	<30K
	192	12uS	<32K	<50K
	384 24uS	<50K	<50K
	*/
#if CONFIG_DRIVER_CONSOLE == 1
	printf(" ADC = %10d KSPS\n", 1000/24);
	printf("RAIN < %10d KOHM\n", 50);
#endif
	ADC_Init(ADC1, ADC_ConversionMode_Continuous, ADC_Resolution_12Bit, ADC_Prescaler_1);
	ADC_SamplingTimeConfig(ADC1, ADC_Group_SlowChannels, ADC_SamplingTime_384Cycles);
	ADC_SamplingTimeConfig(ADC1, ADC_Group_FastChannels, ADC_SamplingTime_384Cycles);
	ADC_Cmd(ADC1, ENABLE);

	//measure the vdda voltage as the vref
	ADC_VrefintCmd(ENABLE);

	//channel configuration
	int32_t ainx_last = -1;
	for(int i = 0; i < cfg->nr_of_ch; i ++) {		
		ADC_Channel_TypeDef ADC_Channel_x = (ADC_Channel_TypeDef) (cfg->ch_list[i].ainx >> 8);
		ADC_ChannelCmd(ADC1, ADC_Channel_x, ENABLE);

		/*must in the order of AIN0..N
		or the rank will messy*/
		int32_t ainx = cfg->ch_list[i].ainx & 0xFF;
		sys_assert(ainx > ainx_last);
		ainx_last = ainx;
	}

	int sz_fifo = cfg->nr_of_ch << 1;
	adc_fifo = sys_malloc(sz_fifo);
	sys_assert(adc_fifo != NULL);
	adc_SetupDMA(adc_fifo, sz_fifo);
	ADC_DMACmd(ADC1, ENABLE);
	ADC_SoftwareStartConv(ADC1);
	return 0;
}

static int adc_read_fast(int rank)
{
	int result = adc_fifo[rank];
	return result;
}

static float adc_read(const char *name)
{
	float v = 0.0;
	int rank = adc_rank(name);
	if(rank >= 0) {
		int data = adc_read_fast(rank);
		v = adc_cfg->vref * data / 4096;
	}
	return v;
}

static int adc_ioctl(adc_ioctl_type_t cmd, ...)
{
	int ecode = -1;
	va_list args;
	va_start(args, cmd);

	switch(cmd) {
	case ADC_IOCTL_GET_CONFIG: {
			const adc_cfg_t **cfg = va_arg(args, const adc_cfg_t **);
			*cfg = adc_cfg;
		}
		break;
	case ADC_IOCTL_GET_VREF: {
			float *vref = va_arg(args, int *);
			*vref = adc_cfg->vref;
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

const adc_t adc1 = {
	.init = adc_init,
	.read = adc_read,
	.rank = adc_rank,
	.read_fast = adc_read_fast,
	.ioctl = adc_ioctl,
};
