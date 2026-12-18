/*
*	dusk@2010 initial version
*	miaofng@2010 update as bus driver type
*   miaofng@2021-01-13 port to hc32f030
*   miaofng@2021-02-19 port to hc32l13x
*/

#include "ulp/sys.h"
#include "ulp/pwm.h"
#include "gpio.h"
#include "sysctrl.h"
#include "bt.h"

#if CONFIG_CPU_HC32L13X == 1
#define stc_bt_mode23_config_t stc_bt_mode23_cfg_t
#define SysctrlPeripheralBTim SysctrlPeripheralBaseTim
#endif

#define tim_ch TIM0
#define TIMn M0P_TIM0_MODE23

static int pwm_init(const pwm_cfg_t *cfg)
{
	stc_bt_mode23_config_t        stcBtBaseCfg;
	DDL_ZERO_STRUCT(stcBtBaseCfg);

	int pclk = Sysctrl_GetPClkFreq();
	en_bt_cr_timclkdiv_t div = (en_bt_cr_timclkdiv_t) Log2(pclk / cfg->fs / cfg->hz);
	Sysctrl_SetPeripheralGate(SysctrlPeripheralBaseTim, TRUE);

	stcBtBaseCfg.enWorkMode    = BtWorkMode2;
	stcBtBaseCfg.enCT          = BtTimer;
	stcBtBaseCfg.enPRS         = div;
	stcBtBaseCfg.enCntDir      = BtCntUp;
	stcBtBaseCfg.enPWMTypeSel  = BtIndependentPWM;
	stcBtBaseCfg.enPWM2sSel    = BtSinglePointCmp;
	stcBtBaseCfg.bOneShot      = FALSE;
	stcBtBaseCfg.bURSSel       = FALSE;
	Bt_Mode23_Init(tim_ch, &stcBtBaseCfg);
	Bt_M23_ARRSet(tim_ch, cfg->fs, TRUE);

	Bt_M23_SetValidPeriod(tim_ch, 0);
	Bt_M23_Cnt16Set(tim_ch, 0);
	Bt_ClearAllIntFlag(tim_ch);
	Bt_M23_EnPWM_Output(tim_ch, TRUE, FALSE);
	Bt_M23_Run(tim_ch);
	return 0;
}

static int ch_a_init(const pwm_cfg_t *cfg)
{
	pwm_init(cfg);
	TIMn->FLTR_f.OCMA0_FLTA0  = BtPWMMode2;
	TIMn->FLTR_f.CCPA0        = BtPortOpposite;
	TIMn->CRCH0_f.CSA         = 0; //compare mode
	TIMn->CRCH0_f.BUFEA       = TRUE;
	TIMn->M23CR_f.CIS         = BtCmpIntNone; //mo irq
	return 0;
}

static int ch_b_init(const pwm_cfg_t *cfg)
{
	pwm_init(cfg);
	TIMn->FLTR_f.OCMB0_FLTB0  = BtPWMMode2;
	TIMn->FLTR_f.CCPB0        = BtPortOpposite;
	TIMn->CRCH0_f.CSB         = 0; //compare mode
	TIMn->CRCH0_f.BUFEB       = TRUE;
	TIMn->CRCH0_f.CISB        = BtCmpIntNone; //no irq
	return 0;
}

static int ch_a_set(int val)
{
	TIMn->CCR0A = val;
	return 0;
}

static int ch_b_set(int val)
{
	TIMn->CCR0B = val;
	return 0;
}

const pwm_bus_t pwm01 = {
	.init = ch_a_init,
	.set = ch_a_set,
};

const pwm_bus_t pwm02 = {
	.init = ch_b_init,
	.set = ch_b_set,
};
