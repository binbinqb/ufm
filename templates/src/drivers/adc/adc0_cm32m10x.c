/*
*	miaofng@2022-10-05 initial version
*   12bit <5.14MSPS
*   10bit <6.00MSPS
*    8bit <7.20MSPS
*    6bit <9.00MSPS
*/

#include "ulp/sys.h"
#include "ulp/adc.h"
#include <string.h>

#define DMA_CHx DMA_CH(dma_ch_idx)
#define ADCx ADC

static int8_t dma_ch_idx;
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
	DMA_InitType DMA_InitStructure;
	DMA_DeInit(DMA_CHx);
	DMA_InitStructure.PeriphAddr     = (uint32_t)&ADCx->DAT;
	DMA_InitStructure.MemAddr        = (uint32_t)fifo;
	DMA_InitStructure.Direction      = DMA_DIR_PERIPH_SRC;
	DMA_InitStructure.BufSize        = szfifo;
	DMA_InitStructure.PeriphInc      = DMA_PERIPH_INC_DISABLE;
	DMA_InitStructure.DMA_MemoryInc  = DMA_MEM_INC_ENABLE;
	DMA_InitStructure.PeriphDataSize = DMA_PERIPH_DATA_SIZE_HALFWORD;
	DMA_InitStructure.MemDataSize    = DMA_MemoryDataSize_HalfWord;
	DMA_InitStructure.CircularMode   = DMA_MODE_CIRCULAR;
	DMA_InitStructure.Priority       = DMA_PRIORITY_MEDIUM;
	DMA_InitStructure.Mem2Mem        = DMA_M2M_DISABLE;
	DMA_Init(DMA_CHx, &DMA_InitStructure);
}

static int adc_init(const adc_cfg_t *cfg)
{
	ADC_InitType ADC_InitStructure;
	adc_cfg = cfg;
	RCC_EnableAHBPeriphClk(RCC_AHB_PERIPH_ADC, ENABLE);

	ADC_InitStructure.MultiChEn      = ENABLE;
	ADC_InitStructure.ContinueConvEn = ENABLE;
	ADC_InitStructure.ExtTrigSelect  = ADC_EXT_TRIGCONV_NONE;
	ADC_InitStructure.DatAlign       = ADC_DAT_ALIGN_R;
	ADC_InitStructure.ChsNumber      = cfg->nr_of_ch;
	ADC_Init(ADCx, &ADC_InitStructure);
	ADC_EnableTempSensorVrefint(ENABLE);

	/* note: Tconv = Tsample + 12.5T
	@ADCLK=54MHZ
	RAIN < Ts/(ADCLK * C(5pF) * ln(2^(n + 2))) - Radc(0K5@slow, 0K2@fast)

	Ts	    Tconv   MSPS      RIN_MAX
	001.5    14     3.857     1K6   <---- fast channel only
	007.5    20     2.700     10K
	013.5    26     2.076     18K
	028.5    41     1.317     39K
	041.5    54     1.000     58K   <----
	055.5    68     0.794     77K
	071.5    84     0.643     99K
	239.5   252     0.214     335K
	*/

#if CONFIG_DRIVER_CONSOLE == 1
	printf(" ADC = %10d KSPS(@ADCLK=54MHZ)\n", 214);
	printf("RAIN < %10d KOHM\n", 335);
#endif

	for(int i = 0; i < cfg->nr_of_ch; i ++) {
		ADC_ConfigRegularChannel(
			ADCx,
			cfg->ch_list[i].ainx, //ADC_CH_x
			i + 1, //rank
			ADC_SAMP_TIME_55CYCLES5
		);
	}

	ADC_Enable(ADCx, ENABLE);
	while(ADC_GetFlagStatusNew(ADCx, ADC_FLAG_RDY) == RESET);
	ADC_StartCalibration(ADCx);
	while (ADC_GetCalibrationStatus(ADCx));

#if 1
	int sz_fifo = cfg->nr_of_ch << 1;
	adc_fifo = sys_malloc(sz_fifo);
	sys_assert(adc_fifo != NULL);

	dma_ch_idx = sys_resource_malloc("DMA", "ADC");
	adc_SetupDMA(adc_fifo, sz_fifo);
	DMA_RequestRemap(DMA_REMAP_ADC1, DMA, DMA_CHx, ENABLE);
	DMA_EnableChannel(DMA_CHx, ENABLE);
	ADC_EnableDMA(ADCx, ENABLE);
#endif

	ADC_EnableSoftwareStartConv(ADCx, ENABLE);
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
		if(adc_cfg->gain) v *= adc_cfg->ch_list[rank].gain;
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

const adc_t adc0 = {
	.init = adc_init,
	.read = adc_read,
	.rank = adc_rank,
	.read_fast = adc_read_fast,
	.ioctl = adc_ioctl,
};
