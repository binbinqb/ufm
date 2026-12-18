#include "ulp/sys.h"
#include "ulp/pwm.h"
#include "drivers/mft/mft_pwm/mft_pwm_drv.h"

static MftPwmDrvType pwm;
static unsigned ticks, scale;

static int init(const pwm_cfg_t *cfg)
{
	ClockDrv_ModuleClkConfigType clk = {.gating = true};
	MftDrv_ConfigType timer;
	MftPwmDrv_ConfigType base;
	MftPwmCh_ConfigType channel;
	uint32_t freq;
	if (!cfg || cfg->fs <= 0 || cfg->fs > 65535 || cfg->hz <= 0 ||
	    !ClockDrv_ConfigureClock(&cvm_mcu.clockDrv, CLOCKDRV_MFT2, &clk) ||
	    !ClockDrv_GetFreq(&cvm_mcu.clockDrv, CLOCKDRV_SYS, &freq))
		return -1;
	MftDrv_GetDefaultConfig(&timer);
	unsigned period = freq / cfg->hz;
	while (period > 65535 && timer.prescaler < MFTDRV_PRESCALE_DIV_BY_128) {
		timer.prescaler++;
		period /= 2;
	}
	if (period < 2 || period > 65535)
		return -1;
	timer.countingMode = MFTDRV_UP_COUNTING;
	MftDrv_Config(&cvm_mcu.mftDrv2, &timer);
	MftPwmDrv_Init(&pwm, &cvm_mcu.mftDrv2);
	MftPwmDrv_GetDefaultConfig(&base);
	base.periodValue = period - 1;
	base.syncMethod.minLoadingPoint = true;
	MftPwmDrv_Config(&pwm, &base);
	MftPwmCh_GetDefaultConfig(&channel);
	channel.pulseMode = MFTPWMCH_CLEAR_ON_MATCH_UP;
	const unsigned ids[] = {0, 6, 7};
	for (unsigned i = 0; i < 3; ++i) {
		unsigned id = ids[i];
		channel.hwChannelId = id;
		if (!MftPwmCh_Config(&pwm.channel[id], &channel))
			return -1;
		MftPwmCh_SetChannelValue(&pwm.channel[id], 0, 0);
	}
	MftPwmDrv_SetInitOutputCmd(&pwm, true);
	MftDrv_SoftWareTrigger(&cvm_mcu.mftDrv2);
	ticks = period;
	scale = cfg->fs;
	return 0;
}

static int set(unsigned id, int value)
{
	if (!scale || (unsigned)value > scale)
		return -1;
	MftPwmCh_SetChannelValue(&pwm.channel[id], ticks * value / scale, 0);
	MftDrv_SoftWareTrigger(&cvm_mcu.mftDrv2);
	return 0;
}

static int red(int v) { return set(0, v); }
static int green(int v) { return set(6, v); }
static int blue(int v) { return set(7, v); }

const pwm_bus_t pwm2 = {init, red};
const pwm_bus_t pwm20 = {init, red};
const pwm_bus_t pwm26 = {init, green};
const pwm_bus_t pwm27 = {init, blue};
