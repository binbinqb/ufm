/**
 *  \file led.c
 *  \brief
 *  2018-07-23 initial version by miaofng
 */
#include "ulp/sys.h"
#include "ulp/led.h"
#include "ulp/console.h"
#include "shell/shell.h"
#include "ulp/gpio.h"
#include "ulp/rtc.h"
#include "ulp/nvm.h"
//#include "ulp/flash.h"
#include "ulp/sys_timer.h"
#include "intrinsics.h"
#include "CH57x_clk.h"

static uint8_t sys_low_power_mode;
static uint8_t sys_halting;
static time_t sys_halt_t0;

//int sys_core_hz;
static void SystemClock_Config(void);

int sys_low_power(int low_power_mode)
{
	sys_low_power_mode = low_power_mode;
	return 0;
}

__weak void sys_reset(void)
{
	NVIC_SystemReset();
}

int sys_uuid(void)
{
	const int *puuid = (const int *) ROM_UUID_ADDR;
	return *puuid;
}

void hangup(void)
{
	while(1);
}

void HardFault_IrqHandler(void)
{
	long msp = __get_MSP();
	msp += 0x18; //shift to PC pointer position

	*(unsigned *) msp = (unsigned) hangup;
}

__weak void __sys_wdt_init(void)
{
}

__weak void sys_feed(void)
{
#if CONFIG_IWDG_INTERVAL > 0
#endif
}

__weak void __sys_wakeup_init(void) {}
__weak uint32_t __sys_wakeup_set(int ms_to_wakeup){return 0;}
__weak uint32_t __sys_wakeup_get(uint32_t t0){return 0;}
__weak void __sys_on_halt(void){}
__weak void __sys_on_wake(void)
{
	//SystemClock_Config();
}

void __sys_halt(int ms_to_wakeup)
{
	__sys_on_halt();

#if CONFIG_DRIVER_CONSOLE == 1
	console_on_halt_enter();
#endif

	sys_halting = 1;
	sys_halt_t0 = __sys_wakeup_set(ms_to_wakeup);
	time_on_halt_enter();
}

void sys_wake(void)
{
	if(!sys_halting)
		return;

	__sys_on_wake();

	/*get current time and disable wake-up timer*/
	time_on_halt_exit();
	{
		int delta_ms = __sys_wakeup_get(sys_halt_t0);
		time_on_sync(delta_ms);
	}
	sys_halting = 0;

#if CONFIG_DRIVER_CONSOLE == 1
	console_on_halt_exit();
#endif

#if 0
	printf("last_sleep = %u mS\n", delta_ms);
#endif
}

void sys_halt(int32_t ms_to_wakeup)
{
	/*
	STOP0 100uA@4.5uS
	STOP1 4.6uA@6uS   +LPTIM1/2 +LPUART1/USARTx +USB
	STOP2 1.3uA@7uS   +LPTIM1   +LPUART1
	*/

	__sys_halt(ms_to_wakeup);
	//-------sleep here -------
	//HAL_PWREx_EnterSTOP1Mode(PWR_STOPENTRY_WFI);
	//-------wakeup here-------------
	sys_wake();
}

void SysTick_Handler(void)
{
	if(!sys_halting) {
		time_isr();
		__sys_tick();
	}
}

#ifndef NVIC_PRIORITYGROUP_0
#define NVIC_PRIORITYGROUP_0         ((uint32_t)0x00000007) /*!< 0 bit  for pre-emption priority, 4 bits for subpriority */
#define NVIC_PRIORITYGROUP_1         ((uint32_t)0x00000006) /*!< 1 bit  for pre-emption priority, 3 bits for subpriority */
#define NVIC_PRIORITYGROUP_2         ((uint32_t)0x00000005) /*!< 2 bits for pre-emption priority, 2 bits for subpriority */
#define NVIC_PRIORITYGROUP_3         ((uint32_t)0x00000004) /*!< 3 bits for pre-emption priority, 1 bit  for subpriority */
#define NVIC_PRIORITYGROUP_4         ((uint32_t)0x00000003) /*!< 4 bits for pre-emption priority, 0 bit  for subpriority */
#endif

void sys_init(void)
{
	//default enable all timer when in single step debug mode
	//M0P_DEBUG_ACTIVE->DEBUG_ACTIVE = 0;
	sys_halting = 0;
	sys_low_power_mode = 0;
	//NVIC_SetPriorityGrouping(NVIC_PRIORITYGROUP_3);
	SystemClock_Config();

	sys_timer_init();
	__sys_init();
	__sys_wdt_init();
	__sys_wakeup_init();

#if (CONFIG_FLASH_NVM == 1)
	nvm_init();
#endif

	time_init();
#if CONFIG_DRIVER_RTC == 1
	rtc_init();
#endif

#if CONFIG_DRIVER_GPIO == 1
	gpio_init();
#endif

	led_init();
	led_on(LED_SYS);
	led_flash(LED_SYS);

#if CONFIG_DRIVER_CONSOLE == 1
	console_Init();
#endif

#if CONFIG_LIB_SHELL == 1
	shell_Init();
#endif

#if CONFIG_DRIVER_CONSOLE == 1
	printf("  MCU = '%s'\n", "CH579");
	printf("  ROM =        250 K\n");
	printf("  NVM =          2 K\n");
	printf("  RAM =         32 K\n");
	printf("STACK = %10d B\n", CONFIG_STACK_SIZE);
	printf(" HEAP = %10d B\n", CONFIG_HEAP_SIZE);
	{
		int core_hz = GetSysClock();
		printf(" CORE = %10.6f MHz\n", core_hz / 1e6);
	}
#endif
	__sys_ready();
}

void sys_update(void)
{
	if(sys_low_power_mode == 0) { //traditional mode
		__sys_update();

		#if CONFIG_LED_SYS_ECODE == 1
		if(sys_ecode) led_on(LED_ERR);
		else led_off(LED_ERR);
		#endif

		#if CONFIG_LIB_SHELL == 1
		shell_Update();
		#endif
	}

	sys_timer_update();
	if(sys_low_power_mode) {
		int ms_to_wakeup = sys_timer_ms_left_min();
		if(ms_to_wakeup > 0) {
			sys_halt(ms_to_wakeup);
		}
		else {
			//don't sleep! get up and work first ...
		}
	}
}

static __weak void SystemClock_Config(void)
{
	uint16_t r16_clk_sys_cfg = 0;

#if CONFIG_CH579_NET == 1
	PWR_UnitModCfg(ENABLE, UNIT_SYS_PLL);
	udelay(3000);
#endif

#if CONFIG_WITH_HSE == 1
	#if CONFIG_HSE_VALUE != 32000000
	#error "CH579 only support 32M crystal!!!"
	#endif
	r16_clk_sys_cfg |= RB_CLK_OSC32M_XT;
#endif

#if CONFIG_CORE_MHZ == 8
	r16_clk_sys_cfg |= ((0 << 6) | 4); //32M/4 = 8
#elif CONFIG_CORE_MHZ == 16
	r16_clk_sys_cfg |= ((0 << 6) | 2);
#elif CONFIG_CORE_MHZ == 32
	r16_clk_sys_cfg |= ((2 << 6) | 8);
#elif CONFIG_CORE_MHZ == 40
	r16_clk_sys_cfg |= ((1 << 6) | 12); //480M / 12 = 40M
#else
	#error "Invalid CORE_MHZ setting!!!"
#endif

	R8_SAFE_ACCESS_SIG = SAFE_ACCESS_SIG1;
	R8_SAFE_ACCESS_SIG = SAFE_ACCESS_SIG2;
	R16_CLK_SYS_CFG = r16_clk_sys_cfg;
}
