/**
 * @file sys_cvm0146.c
 * @brief CVM0146 startup, foreground service dispatch and shallow sleep.
 * @details The system owns startup admission, including Flash loading health
 *          and the WDG driver result.
 * @author  binbina <qingbinjia@qq.com>
 * @par File type
 * Platform implementation.
 */
#include "ulp/sys.h"
#include "ulp/wdg.h"
#include "ulp/led.h"
#include "ulp/gpio.h"
#include "ulp/sys_timer.h"
#include "shell/shell.h"
#if CONFIG_DRIVER_RST == 1
#include "ulp/rst.h"
#endif

McuType cvm_mcu;

/* Debugger-only raw startup evidence, not persisted across reset. */
static volatile uint32_t startup_flash_fstat;

void sys_reset(void)
{
#if CONFIG_DRIVER_CONSOLE == 1 && CONFIG_CONSOLE_UART2 == 1
	/* Drain the last echoed byte, with a bound even if SysTick is masked. */
	if (console_get(NULL)) {
		for (unsigned i = 0; i < 100000; ++i) {
#if CONFIG_UART2_TXFIFO_SZ > 0
			if (uart2_tx_pending()) {
				continue;
			}
#endif
			if (UartDrv_GetStatus(&cvm_mcu.uartDrv2, UARTDRV_STATUS_TC))
				break;
		}
	}
#endif
	NVIC_SystemReset();
}

void SysTick_Handler(void)
{
	time_isr();
	__sys_tick();
}

void sys_init(void)
{
	Mcu_Init(&cvm_mcu);
#if CONFIG_DRIVER_RST == 1
	/* Capture reset facts after the SDK binds the handle, before platform services. */
	rst_capture_startup();
#endif
	/* RM 32.4.1 and 32.5.2: FL_DONE confirms automatic loading;
	 * FL_ERRF reports a loading fault. Do not wait or clear evidence here.
	 * EEEVLD affects storage eligibility, not system startup health. */
	const uint32_t flash_status = cvm_mcu.flashDrv.reg->FSTAT;
	startup_flash_fstat = flash_status;
	if ((flash_status & (FTFC_FSTAT_FL_DONE_MASK | FTFC_FSTAT_FL_ERRF_MASK)) != FTFC_FSTAT_FL_DONE_MASK) {
		/* Keep normal product startup stopped; do not feed or reset. */
		for (;;) {
			__NOP();
		}
	}
#if CONFIG_SYS_TIMER == 1
	sys_timer_init();
#endif
	__sys_init();
	time_init();
#if CONFIG_DRIVER_GPIO == 1
	/* 此时串口还不可用，保留结果供调试器查看。 */
	static volatile int gpio_start_result;
	gpio_start_result = gpio_init();
	if (gpio_start_result != 0) {
		/* 引脚状态无法确认，禁止继续启动产品。 */
		for (;;) {
			__NOP();
		}
	}
#endif
	led_init();
#if CONFIG_DRIVER_CONSOLE == 1
	console_Init();
#if CONFIG_LIB_SHELL == 1
	shell_Init();
#endif
#endif
	if (!wdg_init()) {
		/* The required protection is unconfirmed: keep normal control stopped.
		 * A watchdog already running may still reset the device independently. */
		for (;;)
			__NOP();
	}
	__sys_ready();
}

void sys_feed(void)
{
	wdg_service();
}

__weak void __sys_on_halt(void) {}
__weak void __sys_on_wake(void) {}

void sys_halt(int32_t ms_to_wakeup)
{
	/* SysTick remains active in shallow sleep. */
	if (ms_to_wakeup > 0) {
		__sys_on_halt();
		__WFI();
		__sys_on_wake();
	}
}
