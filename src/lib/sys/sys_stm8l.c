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
#include "stm8l15x.h"
#include "ulp/nvm.h"
#include "ulp/rtc.h"

__weak void __sys_init(void) {}
__weak void __sys_tick(void) {}
__weak void __sys_ready(void) {}
__weak void __sys_update(void) {}
__weak void sys_reset(void)
{
	WWDG->CR|=0x80;
	WWDG->CR&=~0x40;
}

static void SystemClock_Config(void);

INTERRUPT_HANDLER(TIM4_UPD_OVF_TRG_IRQHandler,25)
{
	/* In order to detect unexpected events during development,
	   it is recommended to set a breakpoint on the following instruction.
	*/
	TIM4_ClearITPendingBit(TIM4_IT_Update);
	time_isr();
	__sys_tick();
}

void sys_init(void)
{
#if CONFIG_CPU_STM8L == 1
	DMA_GlobalDeInit();
	CLK_SYSCLKDivConfig(CLK_SYSCLKDiv_1);
	/*
	CLK_SYSCLKSourceSwitchCmd(ENABLE);
	CLK_SYSCLKSourceConfig(CLK_SYSCLKSource_HSE);

	while (CLK_GetSYSCLKSource() != CLK_SYSCLKSource_HSE)
	{}
	*/
#endif

#if CONFIG_CPU_STM8S == 1
	CLK_HSIPrescalerConfig(CLK_PRESCALER_HSIDIV1);
#endif

	__sys_init();

#if (CONFIG_FLASH_NVM == 1)
	nvm_init();
#endif

	time_init();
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
	int khz = CLK_GetClockFreq() / 1000;
	printf("CORE = %10d KHz\n", khz);
#endif
	__sys_ready();
}

static void sys_on_halt_enter(void)
{
#if CONFIG_DRIVER_CONSOLE == 1
	console_on_halt_enter();
#endif

	//led_off(LED_SYS);
#if CONFIG_DRIVER_GPIO == 1
	//gpio_init();
#endif
}

static void sys_on_halt_exit(void)
{
	//led_on(LED_SYS);
	//led_flash(LED_SYS);

#if CONFIG_DRIVER_CONSOLE == 1
	console_on_halt_exit();
#endif
}

#if CONFIG_CPU_STM8L == 1
void sys_halt(int32_t ms_to_wakeup)
{
	sys_on_halt_enter();
	time_on_halt_enter();
	uint32_t t0 = rtc_calendar_ss_get();

	//srand(t0);
	//ms_to_wakeup = rand() >> 4;

	//-------sleep here -------
	rtc_wakeup_set_ms(ms_to_wakeup);
	CLK_HaltConfig(CLK_Halt_FastWakeup, ENABLE); //HSI = after wakeup
	PWR_FastWakeUpCmd(ENABLE);
	PWR_UltraLowPowerCmd(ENABLE);
	//asm("sim\n");
	asm("halt\n");
	//-------wakeup here-------------

	/*halt recovery auto set:
	- SYSCLK = HSI(CLK_SWR.SWI=0x01)
	- SYSCLK = DIV8(CLK_CKDIVR.CKM = 0x03)
	- RTCCLK = LSI(CLK_CRTCR.RTCSEL = 0b0010)
	- RTCCLK = DIV1(CLK_CRTCR.RTCDIV = 0b000)
	*/
	SystemClock_Config();

	uint32_t delta_ms = rtc_calendar_ss_elapsed(t0);
	time_on_sync(delta_ms);

	time_on_halt_exit();
	sys_on_halt_exit();
	//return delta_ms;
}
#endif

void sys_update(void)
{
	__sys_update();
	if(sys_ecode) led_on(LED_ERR);
	else led_off(LED_ERR);

	led_update();
#if CONFIG_LIB_SHELL == 1
	shell_Update();
#endif
}

#ifdef USE_FULL_ASSERT

/**
	* @brief	Reports the name of the source file and the source line number
	*	 where the assert_param error has occurred.
	* @param file: pointer to the source file name
	* @param line: assert_param error line source number
	* @retval None
	*/
void assert_failed(uint8_t* file, uint32_t line)
{
	/* User can add his own implementation to report the file name and line number,
		 ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */

	/* Infinite loop */
	while (1)
	{
	}
}
#endif

static __weak void SystemClock_Config(void)
{
#if CONFIG_CPU_STM8L == 1
	CLK_SYSCLKDivConfig(CLK_SYSCLKDiv_1);
	/*
	CLK_SYSCLKSourceSwitchCmd(ENABLE);
	CLK_SYSCLKSourceConfig(CLK_SYSCLKSource_HSE);

	while (CLK_GetSYSCLKSource() != CLK_SYSCLKSource_HSE)
	{}
	*/
#if CONFIG_WITH_LSE == 1
	CLK_LSEConfig(CLK_LSE_ON);
	while(CLK_GetFlagStatus(CLK_FLAG_LSERDY) == RESET);
	CLK_RTCClockConfig(CLK_RTCCLKSource_LSE, CLK_RTCCLKDiv_1);
#else
	//CLK_LSICmd(ENABLE); //38KHZ
	//while(CLK_GetFlagStatus(CLK_FLAG_LSIRDY) == RESET);
	CLK_RTCClockConfig(CLK_RTCCLKSource_LSI, CLK_RTCCLKDiv_1);
#endif
#endif

#if CONFIG_CPU_STM8S == 1
	CLK_HSIPrescalerConfig(CLK_PRESCALER_HSIDIV1);
#endif
}
