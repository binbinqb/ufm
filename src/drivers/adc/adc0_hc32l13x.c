/*
*	miaofng@2021-02-14 initial version
*/

#include "ulp/sys.h"
#include "ulp/adc.h"
#include <string.h>
#include "adc.h"
#include "bgr.h"

const adc_cfg_t *adc_cfg = NULL;
const adc_cfg_t *adc_cfg_get(void)
{
	return adc_cfg;
}

int adc_rank(const char *name)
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

int adc_init(const adc_cfg_t *cfg)
{
	adc_cfg = cfg;
	Sysctrl_SetPeripheralGate(SysctrlPeripheralAdcBgr, TRUE);

	stc_adc_cfg_t              stcAdcCfg;
	DDL_ZERO_STRUCT(stcAdcCfg);
	stcAdcCfg.enAdcMode         = AdcScanMode;
	stcAdcCfg.enAdcClkDiv       = AdcMskClkDiv1;
	stcAdcCfg.enAdcSampCycleSel = AdcMskSampCycle4Clk;
	stcAdcCfg.enAdcRefVolSel    = AdcMskRefVolSelInBgr2p5;
	stcAdcCfg.enAdcOpBuf        = cfg->ibuf ? AdcMskBufEnable : AdcMskBufDisable;
	stcAdcCfg.enInRef           = AdcMskInRefEnable;
	stcAdcCfg.enAdcAlign        = AdcAlignLeft;

#if CONFIG_ADC0_VREF_EXT == 1
	stcAdcCfg.enInRef           = AdcMskInRefDisable;
#else
	Bgr_BgrEnable();
	if((cfg->vref > 2.5-0.1) && (cfg->vref < 2.5+0.1))
		stcAdcCfg.enAdcRefVolSel    = AdcMskRefVolSelInBgr2p5;
	else if((cfg->vref > 1.5-0.1) && (cfg->vref < 1.5+0.1))
		stcAdcCfg.enAdcRefVolSel    = AdcMskRefVolSelInBgr1p5;
	else
		stcAdcCfg.enAdcRefVolSel    = AdcMskRefVolSelAVDD;

	int pclk = Sysctrl_GetPClkFreq();
	int prediv = 0;
	for(prediv = 0; prediv < 3; prediv ++) {
		int adc_ck = pclk >> prediv;
		if(adc_ck <= 4000000) break;
	}
	stcAdcCfg.enAdcClkDiv = (en_adc_clk_div_t) (prediv << 2); //bit 3:2
#endif

#if CONFIG_DRIVER_CONSOLE == 1
	if(1) {
		int pclk = Sysctrl_GetPClkFreq();
		int prediv = stcAdcCfg.enAdcClkDiv >> 2;
		printf("ADCK = %10.6f MHz\n", (pclk >> prediv) / 1e6);
		int sps = pclk >> prediv;
		switch(stcAdcCfg.enAdcSampCycleSel) {
		case AdcMskSampCycle4Clk: sps /= (4 + 16); break;
		case AdcMskSampCycle6Clk: sps /= (6 + 16); break;
		case AdcMskSampCycle8Clk: sps /= (8 + 16); break;
		default:
			 sps /= (12 + 16); break;
		}
		printf("KSPS = %10.3f\n", sps / 1e3);
	}
#endif
	Adc_Init(&stcAdcCfg);

	stc_adc_sqr_cfg_t          stcAdcSqrCfg;
	DDL_ZERO_STRUCT(stcAdcSqrCfg);
	stcAdcSqrCfg.bSqrDmaTrig = FALSE;
	stcAdcSqrCfg.enResultAcc = AdcResultAccEnable;
	stcAdcSqrCfg.u8SqrCnt    = cfg->nr_of_ch;
	Adc_SqrModeCfg(&stcAdcSqrCfg);
	for(int i = 0; i < cfg->nr_of_ch; i ++) {
		Adc_CfgSqrChannel((en_adc_sqr_chmux_t)i, (en_adc_samp_ch_sel_t)cfg->ch_list[i].ainx);
	}

	Adc_ClrIrqStatus(AdcMskIrqSqr);
	Adc_SQR_Start();
	while(!Adc_GetIrqStatus(AdcMskIrqSqr));
	return 0;
}

int adc_read_fast(int rank)
{
	int result = Adc_GetSqrResult((en_adc_sqr_chmux_t)rank);
	if(Adc_GetIrqStatus(AdcMskIrqSqr)) { //restart ..
		stc_adc_sqr_cfg_t          stcAdcSqrCfg;
		DDL_ZERO_STRUCT(stcAdcSqrCfg);
		stcAdcSqrCfg.bSqrDmaTrig = FALSE;
		stcAdcSqrCfg.enResultAcc = AdcResultAccEnable;
		stcAdcSqrCfg.u8SqrCnt    = adc_cfg->nr_of_ch;
		Adc_SqrModeCfg(&stcAdcSqrCfg);
		Adc_ClrIrqStatus(AdcMskIrqSqr);
		Adc_SQR_Start();
	}
	return result;
}

float adc_read(const char *name)
{
	float v = 0.0;
	int rank = adc_rank(name);
	if(rank >= 0) {
		int data = adc_read_fast(rank);
		v = adc_cfg->vref * data / (1 << 16);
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
