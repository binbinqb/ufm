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
#include <stdarg.h>
#include "ch32f20x.h"
#include "ch32f20x_adc.h"
#include "ch32f20x_rcc.h"
#include "ch32f20x_dma.h"
#include "ch32f20x_misc.h"

#define ADCx ADC1
#define DMAx DMA1
#define DMA_CHx DMA1_Channel1

const adc_cfg_t *adc_cfg = NULL;
static uint16_t *adc_fifo = NULL;
static int16_t adc_hw_calibration_value = 0;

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

static void adc_SetupDMA(void *p, int ntrans)
{
	DMA_InitTypeDef DMA_InitStructure = {0};

	DMA_DeInit(DMA_CHx);
	DMA_InitStructure.DMA_PeripheralBaseAddr = (uint32_t)(&ADCx->RDATAR);
	DMA_InitStructure.DMA_MemoryBaseAddr = (uint32_t)p;
	DMA_InitStructure.DMA_DIR = DMA_DIR_PeripheralSRC;
	DMA_InitStructure.DMA_BufferSize = ntrans;
	DMA_InitStructure.DMA_PeripheralInc = DMA_PeripheralInc_Disable;
	DMA_InitStructure.DMA_MemoryInc = DMA_MemoryInc_Enable;
	DMA_InitStructure.DMA_PeripheralDataSize = DMA_PeripheralDataSize_HalfWord;
	DMA_InitStructure.DMA_MemoryDataSize = DMA_MemoryDataSize_HalfWord;
	DMA_InitStructure.DMA_Mode = DMA_Mode_Circular;
	DMA_InitStructure.DMA_Priority = DMA_Priority_High;
	DMA_InitStructure.DMA_M2M = DMA_M2M_Disable;
	DMA_Init(DMA_CHx, &DMA_InitStructure);
	DMA_Cmd(DMA_CHx, ENABLE);
}

static int adc_init(const adc_cfg_t *cfg)
{
	adc_cfg = cfg;
	ADC_InitTypeDef ADC_InitStructure={0};
	RCC_APB2PeriphClockCmd(RCC_APB2Periph_ADC1, ENABLE );
	//RCC_ADCCLKConfig(RCC_PCLK2_Div8);

	ADC_DeInit(ADCx);
	ADC_InitStructure.ADC_Mode = ADC_Mode_Independent;
	ADC_InitStructure.ADC_ScanConvMode = ENABLE;
	ADC_InitStructure.ADC_ContinuousConvMode = ENABLE;
	ADC_InitStructure.ADC_ExternalTrigConv = ADC_ExternalTrigConv_None;
	ADC_InitStructure.ADC_DataAlign = ADC_DataAlign_Right;
	ADC_InitStructure.ADC_NbrOfChannel = cfg->nr_of_ch;
	ADC_Init(ADCx, &ADC_InitStructure);
	ADC_TempSensorVrefintCmd(ENABLE);

	//must disable input opa buffer during calibration
	ADC_Cmd(ADCx, ENABLE);
	ADC_BufferCmd(ADCx, DISABLE);
	ADC_ResetCalibration(ADCx);
	while(ADC_GetResetCalibrationStatus(ADCx));
	ADC_StartCalibration(ADCx);
	while(ADC_GetCalibrationStatus(ADCx));
	adc_hw_calibration_value = Get_CalibrationValue(ADCx);
	ADC_BufferCmd(ADCx, ENABLE);

	/* note: Tconv = Tsample + 12.5T
	@ADCLK=12MHZ
	RAIN < Ts/(ADCLK * C(5pF) * ln(2^(n + 2))) - Radc(0K5@slow, 0K2@fast)

	Ts	    Tconv   MSPS
	001.5    14     0.857
	007.5    20     0.600
	013.5    26     0.462
	028.5    41     0.292
	041.5    54     0.222
	055.5    68     0.176
	071.5    84     0.142
	239.5   252     0.047
	*/

	for(int i = 0; i < cfg->nr_of_ch; i ++) {
		ADC_RegularChannelConfig(
			ADCx,
			cfg->ch_list[i].ainx, //ADC_CH_x
			i + 1, //rank
			ADC_SampleTime_55Cycles5
		);
	}

#if 1
	int sz_fifo = cfg->nr_of_ch << 1;
	adc_fifo = sys_malloc(sz_fifo);
	sys_assert(adc_fifo != NULL);

	adc_SetupDMA(adc_fifo, cfg->nr_of_ch);
	ADC_DMACmd(ADCx, ENABLE);
	DMA_Cmd(DMA_CHx, ENABLE);
#endif

	ADC_SoftwareStartConvCmd(ADCx, ENABLE);
	return 0;
}

static int adc_read_fast(int rank)
{
	int result = adc_fifo[rank];
	result += 0; //adc_hw_calibration_value;
	result = (result <    0) ?    0 : result;
	result = (result > 4095) ? 4095 : result;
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
