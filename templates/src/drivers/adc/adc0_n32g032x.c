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
	ADC_EnableTempSensor(ENABLE);
	ADC_EnableVrefint(ENABLE);

	/* N32G032X ADCLK=16MHZ
	note: Tconv = Tsample + 12.0T
	RAIN < Ts/(ADCLK * C(26pF) * ln(2^(n + 2))) - Radc(800R)

	Ts	    Tconv   MSPS    RIN_MAX(KOHM)
	006    18     0.888     0.686
	008    20     0.800     1.182
	014    26     0.615     2.668
	020    32     0.500     4.154
	029    41     0.390     6.384
	042    54     0.296     9.604
	056    68     0.235     13.07
	088   100     0.160     20.99
	120   132     0.121     28.92
	182   194     0.082     44.28
	240   252     0.063     58.65
	300   312     0.051     73.51
	400   412     0.038     98.28
	480   492     0.032     118.1
	600   612     0.026     147.8 <-----
	*/

#if CONFIG_DRIVER_CONSOLE == 1
	printf(" ADC = %10d KSPS(@ADCLK=16MHZ)\n", 26);
	printf("RAIN < %10d KOHM\n", 147);
#endif

	for(int i = 0; i < cfg->nr_of_ch; i ++) {
		ADC_ConfigRegularChannel(
			ADCx,
			cfg->ch_list[i].ainx, //ADC_CH_x
			i + 1, //rank
			ADC_SAMP_TIME_600CYCLES5
		);
	}

	ADC_Enable(ADCx, ENABLE);
	while(ADC_GetFlagStatusNew(ADCx, ADC_FLAG_RDY) == RESET);

#if 0
	ADC_StartCalibration(ADCx);
	while (ADC_GetCalibrationStatus(ADCx));
#endif

#if 1
	int sz_fifo = cfg->nr_of_ch << 1;
	adc_fifo = sys_malloc(sz_fifo);
	sys_assert(adc_fifo != NULL);

	dma_ch_idx = sys_resource_malloc("DMA", "ADC");
	adc_SetupDMA(adc_fifo, sz_fifo);
	DMA_RequestRemap(DMA_REMAP_ADC, DMA, DMA_CHx, ENABLE);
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
			float *vref = va_arg(args, float *);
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
