/*
*	miaofng@2022-09-30 initial version
*/

#include "ulp/sys.h"
#include "stm32g0xx.h"
#include "stm32g0xx_ll_tim.h"
#include "stm32g0xx_ll_dma.h"
#include "stm32g0xx_ll_bus.h"
#include "ulp/pwm.h"

#define TIMx TIM3

static int pwm_init(const pwm_cfg_t *cfg)
{
	int f, prediv;
	LL_TIM_InitTypeDef TIM_InitStruct = {0};

	/*clock enable*/
	LL_APB1_GRP1_EnableClock(LL_APB1_GRP1_PERIPH_TIM3);
	LL_TIM_SetClockSource(TIMx, LL_TIM_CLOCKSOURCE_INTERNAL);
	//LL_TIM_DeInit(TIMx);

	f = HAL_RCC_GetPCLK1Freq();
	prediv = (int)(f / cfg->hz / (cfg -> fs + 1));

	TIM_InitStruct.Prescaler = (prediv > 1) ? (prediv - 1) : 0;
	TIM_InitStruct.CounterMode = LL_TIM_COUNTERMODE_UP;
	TIM_InitStruct.Autoreload = cfg->fs - 1;
	LL_TIM_Init(TIMx, &TIM_InitStruct);
	LL_TIM_EnableARRPreload(TIMx);
	//LL_TIM_SetTriggerOutput(TIMx, LL_TIM_TRGO_RESET);
	//LL_TIM_DisableMasterSlaveMode(TIMx);
	LL_TIM_EnableCounter(TIMx);
	return 0;
}

static int ch1_init(const pwm_cfg_t *cfg)
{
	LL_TIM_OC_InitTypeDef TIM_OC_InitStruct = {0};
	if(cfg != NULL) pwm_init(cfg);

	/*config ch*/
	TIM_OC_InitStruct.OCMode = LL_TIM_OCMODE_PWM1;
	TIM_OC_InitStruct.OCState = LL_TIM_OCSTATE_ENABLE;
	//TIM_OC_InitStruct.OCNState = LL_TIM_OCSTATE_DISABLE;
	TIM_OC_InitStruct.CompareValue = 0;
	TIM_OC_InitStruct.OCPolarity = LL_TIM_OCPOLARITY_HIGH;
	LL_TIM_OC_Init(TIMx, LL_TIM_CHANNEL_CH1, &TIM_OC_InitStruct);
	LL_TIM_OC_DisablePreload(TIMx, LL_TIM_CHANNEL_CH1);
	return 0;
}

static int ch2_init(const pwm_cfg_t *cfg)
{
	LL_TIM_OC_InitTypeDef TIM_OC_InitStruct = {0};
	if(cfg != NULL) pwm_init(cfg);

	/*config ch*/
	TIM_OC_InitStruct.OCMode = LL_TIM_OCMODE_PWM1;
	TIM_OC_InitStruct.OCState = LL_TIM_OCSTATE_ENABLE;
	//TIM_OC_InitStruct.OCNState = LL_TIM_OCSTATE_DISABLE;
	TIM_OC_InitStruct.CompareValue = 0;
	TIM_OC_InitStruct.OCPolarity = LL_TIM_OCPOLARITY_HIGH;
	LL_TIM_OC_Init(TIMx, LL_TIM_CHANNEL_CH2, &TIM_OC_InitStruct);
	LL_TIM_OC_DisablePreload(TIMx, LL_TIM_CHANNEL_CH2);
	return 0;
}

static int ch3_init(const pwm_cfg_t *cfg)
{
	LL_TIM_OC_InitTypeDef TIM_OC_InitStruct = {0};
	if(cfg != NULL) pwm_init(cfg);

	/*config ch*/
	TIM_OC_InitStruct.OCMode = LL_TIM_OCMODE_PWM1;
	TIM_OC_InitStruct.OCState = LL_TIM_OCSTATE_ENABLE;
	//TIM_OC_InitStruct.OCNState = LL_TIM_OCSTATE_DISABLE;
	TIM_OC_InitStruct.CompareValue = 0;
	TIM_OC_InitStruct.OCPolarity = LL_TIM_OCPOLARITY_HIGH;
	LL_TIM_OC_Init(TIMx, LL_TIM_CHANNEL_CH3, &TIM_OC_InitStruct);
	LL_TIM_OC_DisablePreload(TIMx, LL_TIM_CHANNEL_CH3);
	return 0;
}

static int ch4_init(const pwm_cfg_t *cfg)
{
	LL_TIM_OC_InitTypeDef TIM_OC_InitStruct = {0};
	if(cfg != NULL) pwm_init(cfg);

	/*config ch*/
	TIM_OC_InitStruct.OCMode = LL_TIM_OCMODE_PWM1;
	TIM_OC_InitStruct.OCState = LL_TIM_OCSTATE_ENABLE;
	//TIM_OC_InitStruct.OCNState = LL_TIM_OCSTATE_DISABLE;
	TIM_OC_InitStruct.CompareValue = 0;
	TIM_OC_InitStruct.OCPolarity = LL_TIM_OCPOLARITY_HIGH;
	LL_TIM_OC_Init(TIMx, LL_TIM_CHANNEL_CH4, &TIM_OC_InitStruct);
	LL_TIM_OC_DisablePreload(TIMx, LL_TIM_CHANNEL_CH4);
	return 0;
}

static int ch1_set(int val)
{
	LL_TIM_OC_SetCompareCH1(TIMx, val);
	return 0;
}

static int ch2_set(int val)
{
	LL_TIM_OC_SetCompareCH2(TIMx, val);
	return 0;
}

static int ch3_set(int val)
{
	LL_TIM_OC_SetCompareCH3(TIMx, val);
	return 0;
}

static int ch4_set(int val)
{
	LL_TIM_OC_SetCompareCH4(TIMx, val);
	return 0;
}

const pwm_bus_t pwm31 = {
	.init = ch1_init,
	.set = ch1_set,
};

const pwm_bus_t pwm32 = {
	.init = ch2_init,
	.set = ch2_set,
};

const pwm_bus_t pwm33 = {
	.init = ch3_init,
	.set = ch3_set,
};

const pwm_bus_t pwm34 = {
	.init = ch4_init,
	.set = ch4_set,
};
