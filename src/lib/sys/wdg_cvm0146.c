#include "ulp/sys.h"
#include "wdg_cvm0146.h"
#if CONFIG_LIB_SHELL == 1 && CONFIG_WDG_CMD == 1
#include "shell/cmd.h"
#include <string.h>
#endif

__weak void cvm_external_wdg_init(void) {}
__weak void cvm_external_wdg_service(void) {}

#if CONFIG_IWDG_INTERVAL > 0
/* 128 kHz LPO, fixed /256 prescaler gives a nominal 2 ms tick. */
#if CONFIG_IWDG_INTERVAL < 10 || CONFIG_IWDG_INTERVAL > 131070
#error CVM0146 watchdog interval must be 10..131070 ms
#endif
#define WDG_TICKS ((CONFIG_IWDG_INTERVAL + 1U) / 2U)
static time_t next_feed;
static unsigned feeds;
static bool running;
static bool inhibit;
#endif

void cvm_wdg_init(void)
{
#if CONFIG_IWDG_INTERVAL > 0
	WdgDrv_ConfigureType cfg;
	WdgDrv_GetDefaultConfig(&cfg);
	cfg.clkSource = WDGDRV_CLK_SRC_LPO128K;
	cfg.prescalerEnable = true;
	cfg.timeoutValue = WDG_TICKS;
	cfg.updateEnable = true;
	cfg.enable = true;
	cfg.intEnable = false;
	cfg.winEnable = false;
	cfg.debugModeEnable = false;
	uint32_t mask = __get_PRIMASK();
	__disable_irq();
	WdgDrv_Configure(&cvm_mcu.wdgDrv, &cfg);
	__set_PRIMASK(mask);
	WdgDrv_GetCurrentConfig(&cvm_mcu.wdgDrv, &cfg);
	running = cfg.enable && cfg.prescalerEnable && !cfg.winEnable &&
		cfg.clkSource == WDGDRV_CLK_SRC_LPO128K && cfg.timeoutValue == WDG_TICKS;
	if (!running)
		sys_error("WDG configuration failed\n");
	next_feed = time_get(CONFIG_IWDG_INTERVAL / 4);
#endif
	cvm_external_wdg_init();
}

void sys_feed(void)
{
#if CONFIG_IWDG_INTERVAL > 0
	if (running && !inhibit && time_left(next_feed) <= 0) {
		WdgDrv_Refresh(&cvm_mcu.wdgDrv);
		++feeds;
		next_feed = time_get(CONFIG_IWDG_INTERVAL / 4);
	}
#endif
	cvm_external_wdg_service();
}

#if CONFIG_LIB_SHELL == 1 && CONFIG_WDG_CMD == 1
static int wdg_cmd(int argc, char **argv)
{
#if CONFIG_IWDG_INTERVAL > 0
	if (argc == 2 && !strcmp(argv[1], "test") && running && !inhibit) {
		WdgDrv_Refresh(&cvm_mcu.wdgDrv);
		inhibit = true;
		printf("WDG feed stopped, reset expected in %u ms\n", WDG_TICKS * 2);
		return 0;
	}
#endif
	if (argc != 1) {
		printf("WDG [test] - test triggers a hardware reset when enabled\n");
		return -1;
	}
	printf("WDG reset_source=%u", ResetDrv_IsResetCaused(&cvm_mcu.resetDrv, RESETDRV_SOURCE_WDG));
#if CONFIG_IWDG_INTERVAL > 0
	printf(" enabled=%u timeout_ms=%u feeds=%u count=%u inhibited=%u",
		running, WDG_TICKS * 2, feeds, WdgDrv_GetCnt(&cvm_mcu.wdgDrv), inhibit);
#else
	printf(" disabled");
#endif
	printf("\n");
	return 0;
}
DECLARE_CMD(entry_wdg) = {"WDG", wdg_cmd, "internal watchdog status, WDG test forces reset"};
#endif
