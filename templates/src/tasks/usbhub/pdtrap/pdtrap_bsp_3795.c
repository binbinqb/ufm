/**
 *  \file test.c
 *  \brief Brief description
 */

#include <intrinsics.h>
#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "ulp/nvm.h"
#include "ulp/os.h"
#include "ulp/adc.h"
#include "ulp/dac.h"
#include "ulp/pwm.h"
#include "ulp/ucpd.h"
#include <string.h>
#include "shell/cmd.h"
#include "shell/shell.h"
#include "pdtrap.h"
#include "stm32g0xx_ll_system.h"

GPIO_DECLARE(GPIO_DIN, PD00, LED_R)
GPIO_DECLARE(GPIO_PP0, PA15, LED_G)

//pc communication
GPIO_DECLARE_AF0(GPIO_AFPP, PB06, UART1_TX)
GPIO_DECLARE_AF0(GPIO_AFIN, PB07, UART1_RX)
//GPIO_DECLARE(GPIO_AF, PD01, CTL_CC1)
//GPIO_DECLARE(GPIO_AF, PD03, CTL_CC2)
GPIO_DECLARE(GPIO_IPU, PC14, CTL_NACT) //ch343p@J9 is active

//QTR_IF
GPIO_DECLARE_AF4(GPIO_AFPP, PB10, QTR_TX) //uart3_tx
GPIO_DECLARE_AF4(GPIO_AFIN, PB11, QTR_RX) //uart3_rx
GPIO_DECLARE(GPIO_PP1, PB12, QTR_SUUT)    //default qtr from J8(uut_i/f)
GPIO_DECLARE(GPIO_PP1, PB13, QTR_NEN)     //default disable qtr communication

//SCP
const pwm_bus_t *bsp_scp_pwm = &pwm31;
GPIO_DECLARE_AF1(GPIO_AFPP, PB04, SCP_PWM) //TIM3_CH1
//GPIO_DECLARE(GPIO_IPU, PA09, UUT_VLOW)
GPIO_DECLARE(GPIO_PP0, PA09, UUT_VLOW)

//UUT_IF_CDP/QC
GPIO_DECLARE(GPIO_PP0, PB09, EN_CDP)
GPIO_DECLARE(GPIO_PP0, PC13, EN_VDP)
GPIO_DECLARE(GPIO_PP0, PB08, EN_VDN)
GPIO_DECLARE_WITH_ALIAS(GPIO_AOUT, PA04, DAC1, VDP)    //to vdp, *2
GPIO_DECLARE_WITH_ALIAS(GPIO_AOUT, PA05, DAC2, VDN)    //to vdn, *2

//UUT_IF_PD
GPIO_DECLARE(GPIO_PP0, PC06, EN_1K0)   //for vconn
GPIO_DECLARE(GPIO_PP0, PC07, EN_5K1)   //for cc
GPIO_DECLARE_INV(GPIO_PP0, PB15, EN_CCX)  //enable cc/vconn
GPIO_DECLARE(GPIO_PP0, PB14, EN_CC2) //select cc2 as cc(cc1 as vconn)
GPIO_DECLARE_WITH_ALIAS(GPIO_AIN, PA08, UCPD1_CC1, UUT_CC)
//GPIO_DECLARE(GPIO_DIN, PA08, UUT_CC)
GPIO_DECLARE_WITH_ALIAS(GPIO_AIN, PA08, UCPD1_CC1, UUT_CC)
//GPIO_DECLARE(GPIO_DIN, PA08, UUT_CC)

//AIN
GPIO_DECLARE(GPIO_AIN, PA00, UUT_CC1)  //1M||1M
GPIO_DECLARE(GPIO_AIN, PA01, UUT_CC2)  //1M||1M
GPIO_DECLARE(GPIO_AIN, PA02, UUT_VDP)  //1M||1M
GPIO_DECLARE(GPIO_AIN, PA03, UUT_VDN)  //1M||1M
GPIO_DECLARE(GPIO_AIN, PA06, UUT_VDD)  //1M||100K
GPIO_DECLARE(GPIO_AIN, PA07, UUT_IVN)
GPIO_DECLARE(GPIO_AIN, PB00, UUT_IDD)

static const dac_ch_t bsp_dac_ch_list[] = {
	{.dacx = 0, .obuf=1, .gain=2.0, .name="VDP"},
	{.dacx = 1, .obuf=1, .gain=2.0, .name="VDN"},
};

static const dac_cfg_t bsp_dac_cfg = {
	.vref = 2.500,
	.ch_list = bsp_dac_ch_list,
	.nr_of_ch = sizeof(bsp_dac_ch_list) / sizeof(bsp_dac_ch_list[0]),
};

static const adc_ch_t bsp_adc_ch_list[] = {
	{.ainx = AIN00, .gain=2.00, .name = "CC1"},
	{.ainx = AIN01, .gain=2.00, .name = "CC2"},
	{.ainx = AIN02, .gain=2.00, .name = "VDP"},
	{.ainx = AIN03, .gain=2.00, .name = "VDN"},
	{.ainx = AIN06, .gain=11.0, .name = "VDD"},
	{.ainx = AIN07, .gain=1.00, .name = "IVN"},
	{.ainx = AIN08, .gain=1.00, .name = "IDD"},

	//{.ainx = AIN_TS,   .gain=1.00, .name = "TS"},
	{.ainx = AIN_1V2,  .gain=1.00, .name = "VREF_1V2"},
	//{.ainx = AIN_VBAT, .gain=3.00, .name = "VBAT"},
};

static const adc_cfg_t bsp_adc_cfg = {
	.vref = 2.500,
	.ibuf = 1,
	.gain = 1,
	.nr_of_ch = sizeof(bsp_adc_ch_list) / sizeof(bsp_adc_ch_list[0]),
	.ch_list = bsp_adc_ch_list,
};

static ucpd_bus_t bsp_ucpdx;
const ucpd_bus_t *bsp_ucpd = &bsp_ucpdx;
const dac_t *bsp_dac = &dac0;
const adc_t *bsp_adc = &adc0;
float bsp_scp_iset;
float bsp_scp_vscp;
int bsp_scp_time; //unit: mS
int bsp_scp_duty; //range: 0-1000

float bsp_hist1[BSP_HIST_SIZE];
float bsp_hist2[BSP_HIST_SIZE];
float bsp_hist3[BSP_HIST_SIZE];
int bsp_hist_ms; //unit: mS
int bsp_hist_sz;
int bsp_hist_busy;
const char *bsp_hist_name1;
const char *bsp_hist_name2;
const char *bsp_hist_name3;

static int bsp_scp_on_clr(void)
{
	bsp_stop_record();
	bsp_scp_vscp = bsp_adc->read("VDD");
	gpio_set_fast(SCP_OFF, 1);
	bsp_scp_set_curr(0.0);
	return 0;
}

int bsp_scp_set_time(int ms)
{
	bsp_scp_time = ms;
	return 0;
}

int bsp_scp_set_curr(float i)
{
	int ecode = -1;
	sys_verify((i >= 0) && (i < BSP_SCP_IMAX));
	bsp_scp_iset = i;
	bsp_scp_duty = (int)(i * 1000 / BSP_SCP_IMAX);
	gpio_set_fast(SCP_OFF, 0);
	bsp_scp_pwm->set(bsp_scp_duty);
	if(bsp_scp_time && (i > 1e-3)) {
		bsp_scp_vscp = -1.0;
		sys_alarm(bsp_scp_time, bsp_scp_on_clr);
		bsp_start_record("VDD", bsp_scp_time);
	}

	ecode = 0;
error:
	return ecode;
}

int bsp_set_mode(trap_mode_t mode)
{
	int ecode = 0;
	switch(mode) {
	case TRAP_MODE_OFF:
		gpio_set_fast(EN_CDP, 1);
		gpio_set_fast(EN_VDP, 0);
		gpio_set_fast(EN_VDN, 0);
		gpio_set_fast(EN_CCX, 0);
		break;
	case TRAP_MODE_USB:
		gpio_set_fast(EN_CDP, 0);
		gpio_set_fast(EN_CCX, 0);
		break;
	case TRAP_MODE_PD1: //usb also work
		gpio_set_fast(EN_CDP, 0);
		gpio_set_fast(EN_CCX, 1);
		gpio_set_fast(EN_CC2, 0);
		break;
	case TRAP_MODE_PD2: //usb also work
		gpio_set_fast(EN_CDP, 0);
		gpio_set_fast(EN_CCX, 1);
		gpio_set_fast(EN_CC2, 1);
		break;
	case TRAP_MODE_CDP:
		gpio_set_fast(EN_CDP, 1);
		gpio_set_fast(EN_VDP, 1); //apply vdp, check vdn
		gpio_set_fast(EN_VDN, 0);
		gpio_set_fast(EN_CCX, 0);
		break;
	case TRAP_MODE_DCP:
	case TRAP_MODE_QC2:
	case TRAP_MODE_QC3:
		gpio_set_fast(EN_CDP, 1);
		gpio_set_fast(EN_VDP, 0); //apply vdn, check vdp
		gpio_set_fast(EN_VDN, 1);
		gpio_set_fast(EN_CCX, 0);
		break;
	default:
		ecode = -1;
	}

	return ecode;
}

static int bsp_on_record(void)
{
	int ms = 0;
	sys_verify(bsp_hist_busy);
	sys_verify(bsp_hist_sz < BSP_HIST_SIZE);
	if(bsp_hist_name1) bsp_hist1[bsp_hist_sz] = bsp_adc->read(bsp_hist_name1);
	if(bsp_hist_name2) bsp_hist2[bsp_hist_sz] = bsp_adc->read(bsp_hist_name2);
	if(bsp_hist_name3) bsp_hist3[bsp_hist_sz] = bsp_adc->read(bsp_hist_name3);
	bsp_hist_sz ++;

	ms = bsp_hist_ms;
error:
	return ms;
}

int bsp_start_record3(const char *ch1, const char *ch2, const char *ch3, int ms)
{
	bsp_hist_busy = 1;
	bsp_hist_name1 = ch1;
	bsp_hist_name2 = ch2;
	bsp_hist_name3 = ch3;
	bsp_hist_ms = ms / BSP_HIST_SIZE;
	bsp_hist_ms = bsp_hist_ms < 1 ? 1 : bsp_hist_ms;
	bsp_hist_sz = 0;
	sys_alarm(bsp_hist_ms, bsp_on_record);
}

int bsp_stop_record(void)
{
	bsp_hist_busy = 0;
}

int bsp_set_cc(enum ucpd_pull cc_pull)
{
	switch(cc_pull) {
	case UCPD_PULL_RD: //sink
		gpio_set_fast(EN_5K1, 1);
		LL_SYSCFG_DisableDBATT(LL_SYSCFG_UCPD1_STROBE);
		break;
	case UCPD_PULL_OPEN:
		gpio_set_fast(EN_5K1, 0);
		LL_SYSCFG_DisableDBATT(LL_SYSCFG_UCPD1_STROBE);
		break;
	default:
		sys_assert(1 == 0);
	}
	return 0;
}

void bsp_init(void)
{
	adc_cmd = bsp_adc;
	bsp_adc->init(&bsp_adc_cfg);
	dac_cmd = bsp_dac;
	bsp_dac->init(&bsp_dac_cfg);

	memcpy(bsp_ucpd, &ucpd1, sizeof(ucpd_bus_t));
	LL_SYSCFG_DisableDBATT(LL_SYSCFG_UCPD1_STROBE);
	//bsp_ucpd->set_cc = bsp_set_cc;
	bsp_ucpd = bsp_ucpd;
	bsp_ucpd->init(NULL);

	bsp_hist_busy = 0;
	bsp_hist_sz = 0;

	//note: max fpwm=64Mhz/1000=64Khz
	const pwm_cfg_t pwm_cfg = {.hz = 100000, .fs = 999};
	bsp_scp_pwm->init(&pwm_cfg);
	bsp_scp_set_time(100);
	bsp_scp_set_curr(0.0);
}

void bsp_update(void)
{
}
