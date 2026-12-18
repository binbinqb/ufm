/*
* 	miaofng@2019-08-17 initial version
*/

#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "bsp.h"
#include "ulp/led.h"
#include "hpbase.h"
#include "stm32l4xx_ll_adc.h"
#include "stm32l4xx_ll_crs.h"
#include "stm32l4xx_ll_rcc.h"
#include "stm32l4xx_ll_bus.h"
#include "stm32l4xx_ll_system.h"
#include "stm32l4xx_ll_exti.h"
#include "stm32l4xx_ll_cortex.h"
#include "stm32l4xx_ll_utils.h"
#include "stm32l4xx_ll_pwr.h"
#include "stm32l4xx_ll_dma.h"
#include "stm32l4xx_ll_gpio.h"

#define WITH_ADC 1
#define WITH_ADC_HALT 0 //no need, without halt, speed is fast

#define CONFIG_VBAT_MS (1000*60*10) //10min
//#define CONFIG_VBAT_MS 1000

static int bsp_vdda = 0;
static int bsp_vbat = 0;

#if (CONFIG_BOARD_ERP >= 3481)
GPIO_DECLARE(GPIO_PP0, PB03, LED_G) //led
GPIO_DECLARE(GPIO_PP0, PA15, LED_R)
#elif (CONFIG_BOARD_ERP == 3155)
GPIO_DECLARE(GPIO_PP0, PC01, LED_G) //led
GPIO_DECLARE(GPIO_PP0, PC00, LED_R)
#else
GPIO_DECLARE(GPIO_PP0, PB04, LED_G) //led
GPIO_DECLARE(GPIO_PP0, PB03, LED_R)
#endif

#if CONFIG_BOARD_ERP >= 3559
GPIO_DECLARE(GPIO_AIN, PB00, VBAT_VFB)
GPIO_DECLARE(GPIO_PP0, PB01, VBAT_SAMP)
int gpio_vbat_samp = GPIO_NONE;
#endif

GPIO_DECLARE_AF7(GPIO_AFPP, PA09, CNSL_TXD)
GPIO_DECLARE_AF7(GPIO_AFIN, PA10, CNSL_RXD)

void __sys_init(void)
{
	//all unused port init
}

void bsp_on_halt_enter(void)
{
}

void bsp_on_halt_exit(void)
{
}

#if WITH_ADC == 1
static void bsp_adc_init(void)
{
	LL_ADC_InitTypeDef ADC_InitStruct = {0};
	LL_ADC_REG_InitTypeDef ADC_REG_InitStruct = {0};
	LL_ADC_CommonInitTypeDef ADC_CommonInitStruct = {0};

	/* Peripheral clock enable */
	LL_AHB2_GRP1_EnableClock(LL_AHB2_GRP1_PERIPH_ADC);
	LL_ADC_CommonDeInit(__LL_ADC_COMMON_INSTANCE(ADC1));

	/** Common config
	*/
	ADC_InitStruct.Resolution = LL_ADC_RESOLUTION_12B;
	ADC_InitStruct.DataAlignment = LL_ADC_DATA_ALIGN_RIGHT;
	ADC_InitStruct.LowPowerMode = LL_ADC_LP_MODE_NONE;
	LL_ADC_Init(ADC1, &ADC_InitStruct);
	ADC_REG_InitStruct.TriggerSource = LL_ADC_REG_TRIG_SOFTWARE;
	ADC_REG_InitStruct.SequencerLength = LL_ADC_REG_SEQ_SCAN_DISABLE;
	ADC_REG_InitStruct.SequencerDiscont = LL_ADC_REG_SEQ_DISCONT_DISABLE;
	ADC_REG_InitStruct.ContinuousMode = LL_ADC_REG_CONV_SINGLE;
	ADC_REG_InitStruct.DMATransfer = LL_ADC_REG_DMA_TRANSFER_NONE;
	ADC_REG_InitStruct.Overrun = LL_ADC_REG_OVR_DATA_PRESERVED;
	LL_ADC_REG_Init(ADC1, &ADC_REG_InitStruct);
	LL_ADC_DisableIT_EOC(ADC1);
	LL_ADC_DisableIT_EOS(ADC1);
	LL_ADC_DisableIT_JEOC(ADC1);
	LL_ADC_DisableIT_JEOS(ADC1);
	LL_ADC_DisableDeepPowerDown(ADC1);
	LL_ADC_EnableInternalRegulator(ADC1); //spec = 20uS
	udelay(20); //wait for ADC regulator stable, spec = 20uS
	ADC_CommonInitStruct.CommonClock = LL_ADC_CLOCK_ASYNC_DIV1;
	LL_ADC_CommonInit(__LL_ADC_COMMON_INSTANCE(ADC1), &ADC_CommonInitStruct);
	LL_ADC_StartCalibration(ADC1, LL_ADC_SINGLE_ENDED);
	while(LL_ADC_IsCalibrationOnGoing(ADC1));

	//LL_ADC_SAMPLINGTIME_247CYCLES_5 / 32MHz = 7.73uS, spec = 4uS
	//vref_int
	LL_ADC_SetCommonPathInternalCh(__LL_ADC_COMMON_INSTANCE(ADC1), LL_ADC_PATH_INTERNAL_VREFINT); //spec = 12uS
	LL_ADC_SetChannelSingleDiff(ADC1, LL_ADC_CHANNEL_VREFINT, LL_ADC_SINGLE_ENDED);
	LL_ADC_SetChannelSamplingTime(ADC1, LL_ADC_CHANNEL_VREFINT, LL_ADC_SAMPLINGTIME_247CYCLES_5);

	//vbat @ PB0
	LL_ADC_SetChannelSingleDiff(ADC1, LL_ADC_CHANNEL_15, LL_ADC_SINGLE_ENDED);
	LL_ADC_SetChannelSamplingTime(ADC1, LL_ADC_CHANNEL_15, LL_ADC_SAMPLINGTIME_247CYCLES_5);

#if CONFIG_BOARD_ERP >= 3559
	LL_ADC_INJ_SetSequencerLength(ADC1, LL_ADC_INJ_SEQ_SCAN_ENABLE_2RANKS);
	LL_ADC_INJ_SetSequencerRanks(ADC1, LL_ADC_INJ_RANK_1, LL_ADC_PATH_INTERNAL_VREFINT);
	LL_ADC_INJ_SetSequencerRanks(ADC1, LL_ADC_INJ_RANK_2, LL_ADC_CHANNEL_15);
#else
	LL_ADC_INJ_SetSequencerLength(ADC1, LL_ADC_INJ_SEQ_SCAN_DISABLE);
	LL_ADC_INJ_SetSequencerRanks(ADC1, LL_ADC_INJ_RANK_1, LL_ADC_PATH_INTERNAL_VREFINT);
#endif

	LL_ADC_INJ_SetTrigAuto(ADC1, LL_ADC_INJ_TRIG_INDEPENDENT);
	LL_ADC_INJ_SetTriggerSource(ADC1, LL_ADC_INJ_TRIG_SOFTWARE);
	LL_ADC_Enable(ADC1);
	udelay(20); //wait for vref_int stable
}
#endif


int bsp_measure(void)
{
#if WITH_ADC == 1
#if WITH_ADC_HALT
	bsp_adc_init();
#endif

#if CONFIG_BOARD_ERP >= 3559
	if(gpio_vbat_samp == GPIO_NONE) {
		gpio_vbat_samp = gpio_handle("VBAT_SAMP");
	}

	gpio_set_h(gpio_vbat_samp, 1);
#endif
	LL_ADC_INJ_StartConversion(ADC1);
	while(LL_ADC_INJ_IsConversionOngoing(ADC1));
#if CONFIG_BOARD_ERP >= 3559
	gpio_set_h(gpio_vbat_samp, 0);
#endif

#if CONFIG_BOARD_ERP >= 3559
	int data = LL_ADC_INJ_ReadConversionData32(ADC1, LL_ADC_INJ_RANK_1);
	bsp_vdda = 3000L * (*VREFINT_CAL_ADDR) / data;
	data = LL_ADC_INJ_ReadConversionData32(ADC1, LL_ADC_INJ_RANK_2);
	bsp_vbat = bsp_vdda * data / 4096 * 4;
#else
	int data = LL_ADC_INJ_ReadConversionData32(ADC1, LL_ADC_INJ_RANK_1);
	bsp_vdda = bsp_vbat = 3000L * (*VREFINT_CAL_ADDR) / data;
#endif

#if WITH_ADC_HALT
	//back to low power state
	LL_ADC_CommonDeInit(__LL_ADC_COMMON_INSTANCE(ADC1));
#endif
#endif
	return bsp_vbat;
}

int bsp_vbat_get(void)
{
	return bsp_vbat;
}

static int bsp_on_vbat_measure(void)
{
	bsp_measure();
	if(bsp_vbat < hpbase_config.vlow) hpbase_vlow = 1;
	else hpbase_vlow = 0;
	return CONFIG_VBAT_MS;
}

int bsp_init(void)
{
	bsp_vbat = 3300;
	bsp_vdda = 3000;
#if WITH_ADC == 1
	bsp_adc_init();
	sys_alarm(0, bsp_on_vbat_measure);
#endif
	return 0;
}
