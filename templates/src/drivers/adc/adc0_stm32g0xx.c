/*
*	miaofng@2022-11-23 initial version
*   performance@Fadc=35MHz and Tsamp=1.5CLK
*   12bit <2.5MSPS(12.5CLK Tsar)
*   10bit <2.9MSPS(10.5CLK Tsar)
*    8bit <3.5MSPS( 8.5CLK Tsar)
*    6bit <4.4MSPS( 6.5CLK Tsar)
*/

#include "ulp/sys.h"
#include "ulp/adc.h"
#include <string.h>
#include "stm32g0xx.h"
#include "stm32g0xx_ll_adc.h"
#include "stm32g0xx_ll_dma.h"
#include "stm32g0xx_ll_bus.h"
#include <stdarg.h>

#define ADCx ADC1
#define DMAx DMA1
#define LL_DMA_CHx adc_dma_ch

static int32_t adc_dma_ch;
const adc_cfg_t *adc_cfg = NULL;
static uint16_t *adc_fifo = NULL;
//static int16_t adc_hw_calibration_value = 0;
float adc_vref = 0;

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
	LL_DMA_InitTypeDef DMA_InitStructure = {0};

	LL_DMA_DisableChannel(DMAx, LL_DMA_CHx);
	LL_DMA_DeInit(DMAx, LL_DMA_CHx);
	DMA_InitStructure.PeriphOrM2MSrcAddress = (uint32_t)(&ADCx->DR);
	DMA_InitStructure.MemoryOrM2MDstAddress = (uint32_t)p;
	DMA_InitStructure.Direction = LL_DMA_DIRECTION_PERIPH_TO_MEMORY;
	DMA_InitStructure.NbData = ntrans;
	DMA_InitStructure.PeriphOrM2MSrcIncMode = LL_DMA_PERIPH_NOINCREMENT;
	DMA_InitStructure.MemoryOrM2MDstIncMode = LL_DMA_MEMORY_INCREMENT;
	DMA_InitStructure.PeriphOrM2MSrcDataSize = LL_DMA_PDATAALIGN_HALFWORD;
	DMA_InitStructure.MemoryOrM2MDstDataSize = LL_DMA_MDATAALIGN_HALFWORD;
	DMA_InitStructure.Mode = LL_DMA_MODE_CIRCULAR;
	DMA_InitStructure.Priority = LL_DMA_PRIORITY_LOW;
	DMA_InitStructure.PeriphRequest = LL_DMAMUX_REQ_ADC1;
	LL_DMA_Init(DMAx, LL_DMA_CHx, &DMA_InitStructure);
	LL_DMA_EnableChannel(DMAx, LL_DMA_CHx);
}

static int adc_init(const adc_cfg_t *cfg)
{
	adc_cfg = cfg;
	LL_RCC_SetADCClockSource(LL_RCC_ADC_CLKSOURCE_SYSCLK);
	LL_APB2_GRP1_EnableClock(LL_APB2_GRP1_PERIPH_ADC);

	LL_ADC_InitTypeDef ADC_InitStructure={0};
	LL_ADC_DeInit(ADCx);
	ADC_InitStructure.Clock = LL_ADC_CLOCK_SYNC_PCLK_DIV2; //32MHz
	ADC_InitStructure.Resolution = LL_ADC_RESOLUTION_12B;
	ADC_InitStructure.DataAlignment = LL_ADC_DATA_ALIGN_RIGHT;
	ADC_InitStructure.LowPowerMode = LL_ADC_LP_MODE_NONE;
	LL_ADC_Init(ADCx, &ADC_InitStructure);

	LL_ADC_REG_SetSequencerConfigurable(ADCx, LL_ADC_REG_SEQ_FIXED);
	LL_ADC_REG_SetTriggerSource(ADCx, LL_ADC_REG_TRIG_SOFTWARE);

	/*Calibration should be performed before starting A/D conversion.
	It removes the offset error which may vary from chip to chip due to process
	variation. The calibration is initiated by software by setting bit ADCAL = 1.
	Calibration can only be initiated when the ADC voltage regulator is enabled
	(ADVREGEN = 1 and tADCVREG_SETUP has elapsed) and the ADC is disabled (when ADEN = 0).
	ADCAL bit stays at 1 during all the calibration sequence. It is then cleared by
	hardware as soon the calibration completes. After this, the calibration factor
	can be read from the ADC_DR register (from bits 6 to 0)
	*/
	LL_ADC_EnableInternalRegulator(ADCx); //needs about 20uS
	udelay(20*3);
	LL_ADC_StartCalibration(ADCx);
	while (LL_ADC_IsCalibrationOnGoing(ADCx));
	LL_ADC_Enable(ADCx);
	while(!LL_ADC_IsActiveFlag_ADRDY(ADCx));

	/* note: Tconv = Tsample + 12.5T
	@ADCLK=32MHZ
	RAIN < Ts/(ADCLK * C(5pF) * ln(2^(n + 2))) - Radc(0K5@slow, 0K2@fast)

	Ts	    Tconv   MSPS    Ts(uS)   RAIN@Fadc=35MHZ
	001.5    14     2.286   0.047    <  50R
	003.5    16     2.000   0.109    < 680R
	007.5    20     1.600   0.234    < 2.2K
	012.5    25     1.280   0.390    < 4.7K
	019.5    32     1.000   0.609    < 8.2K
	039.5    52     0.615   1.234    <15.0K
	079.5    92     0.348   2.484    <33.0K
	160.5   173     0.185   5.015    <56.0K
	*/

	//fast
	LL_ADC_SetSamplingTimeCommonChannels(ADCx,
		LL_ADC_SAMPLINGTIME_COMMON_1,
		LL_ADC_SAMPLINGTIME_160CYCLES_5
	);

	//slow
	LL_ADC_SetSamplingTimeCommonChannels(ADCx,
		LL_ADC_SAMPLINGTIME_COMMON_2,
		LL_ADC_SAMPLINGTIME_1CYCLE_5
	);

	LL_ADC_SetCommonPathInternalChAdd(ADC1_COMMON, LL_ADC_PATH_INTERNAL_TEMPSENSOR); //Ts should > 5uS(4.7~7uA)
	LL_ADC_SetCommonPathInternalChAdd(ADC1_COMMON, LL_ADC_PATH_INTERNAL_VREFINT); //Ts should > 4uS
	LL_ADC_SetCommonPathInternalChAdd(ADC1_COMMON, LL_ADC_PATH_INTERNAL_VBAT); //Ts should > 12uS(39K, 3:1)

	//vref = ?
	adc_vref = adc_cfg->vref;
#if 1
	if(adc_cfg->ibuf)  {
		int ll_adc_ch = (1 << AIN_1V2);
		LL_ADC_ClearFlag_CCRDY(ADCx);
		LL_ADC_REG_SetSequencerChAdd(ADCx, ll_adc_ch);
		while (LL_ADC_IsActiveFlag_CCRDY(ADCx) == 0);
		LL_ADC_ClearFlag_CCRDY(ADCx);
		LL_ADC_SetChannelSamplingTime(ADCx, ll_adc_ch, LL_ADC_SAMPLINGTIME_COMMON_1);
		LL_ADC_REG_SetContinuousMode(ADCx, LL_ADC_REG_CONV_SINGLE);

		//mdelay(10);
		int ad_sum = 0;
		int ad_vdd = 0;
		int ad_3v0 = *(uint16_t *) 0x1fff75aa;

		#define AD_VREF_SAMPLES 20
		//measure the vdda/vref voltage through internal 1.2Vref
		for(int i = 0; i < AD_VREF_SAMPLES; i ++) {
			LL_ADC_REG_StartConversion(ADCx);
			while(!LL_ADC_IsActiveFlag_EOC(ADCx));
			ad_vdd = LL_ADC_REG_ReadConversionData32(ADCx);
			//printf("ad_vdd[%02d] = %04X, %04X\n", i, ad_vdd, ADCx->ISR);
			ad_sum  += ad_vdd;
		}

		ad_vdd = ad_sum / AD_VREF_SAMPLES;
		adc_vref = 3.0 *  ad_3v0 / ad_vdd;
		printf("adc_vref = %.3f V\n", adc_vref);

		LL_ADC_ClearFlag_CCRDY(ADCx);
		LL_ADC_REG_SetSequencerChRem(ADCx, ll_adc_ch);
		while (LL_ADC_IsActiveFlag_CCRDY(ADCx) == 0);
	}
#endif

	int ainx_last = -1;
	for(int i = 0; i < cfg->nr_of_ch; i ++) {
		int ainx = cfg->ch_list[i].ainx;

		/*ainx@ch_list must in the order from low to high!!!
		dueto LL_ADC_REG_SEQ_FIXED mode is used
		*/
		sys_assert(ainx > ainx_last);
		ainx_last = ainx;
		int ll_adc_ch = (1 << ainx);
		LL_ADC_ClearFlag_CCRDY(ADCx);
		LL_ADC_REG_SetSequencerChAdd(ADCx, ll_adc_ch);
		while (LL_ADC_IsActiveFlag_CCRDY(ADCx) == 0);
		LL_ADC_ClearFlag_CCRDY(ADCx);
		LL_ADC_SetChannelSamplingTime(ADCx, ll_adc_ch, LL_ADC_SAMPLINGTIME_COMMON_1);
	}

#if 1
	int sz_fifo = cfg->nr_of_ch << 1;
	adc_fifo = sys_malloc(sz_fifo);
	sys_assert(adc_fifo != NULL);
	memset(adc_fifo, 0x00, sz_fifo);

	adc_dma_ch = sys_resource_malloc("DMA1", "ADC1");
	sys_assert(adc_dma_ch >= 0);
	__HAL_RCC_DMA1_CLK_ENABLE();
	adc_SetupDMA(adc_fifo, cfg->nr_of_ch);
	LL_ADC_REG_SetDMATransfer(ADCx, LL_ADC_REG_DMA_TRANSFER_UNLIMITED);
#endif

	LL_ADC_REG_SetContinuousMode(ADCx, LL_ADC_REG_CONV_CONTINUOUS);
	LL_ADC_REG_StartConversion(ADCx);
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
		v = adc_vref * data / 4096;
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
			*vref = adc_vref;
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
