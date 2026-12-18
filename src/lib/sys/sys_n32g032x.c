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

static uint8_t sys_halting;
static time_t sys_halt_t0;

//int sys_core_hz;
extern void SystemClock_Config(void);

__weak void sys_reset(void)
{
	NVIC_SystemReset();
}

int sys_uuid(void)
{
	const int *puuid = (const int *) UID_BASE;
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
#if CONFIG_SYS_LOWPOWER == 1
	if(!sys_halting)
#endif
	{
		time_isr();
		__sys_tick();
#if CONFIG_WITH_RTOS == 1
		__os_tick();
#endif
	}
}

static uint8_t FLAG_MEM_DETECT = 0;
static uint8_t FLAG_MEM_FAULT  = 0;

#if CONFIG_UV5 == 1
__asm inline void mem_detect_exit(void)
{
	/*must modify R7 or mem_detect_read will access [R7],
	hardfault again when hardfault() exit*/
	MOV R7, PC
	BX LR
}

__asm void mem_detect_read(uint32_t addr)
{
	//STMFD SP!, {R7}
	MOV R1, R7
	MOV R7, R0 //note: R0 is addr
	LDR R0, [R7]
	//LDMFD SP!, {R7}
	MOV R7, R1
	BX LR
}

void HardFault_Handler(void)
{
	if(FLAG_MEM_DETECT) {
		mem_detect_exit();
		FLAG_MEM_DETECT = 0;
		FLAG_MEM_FAULT  = 1;
		return;
	}

	while(1);
}

int __sys_mem_detect(uint32_t addr)
{
	FLAG_MEM_FAULT  = 0;
	FLAG_MEM_DETECT = 1;

	//printf("Detecting 0x%08X ...\n", addr);
	//register uint32_t *p = (volatile uint32_t *) addr;
	//*p;
	mem_detect_read(addr);

	FLAG_MEM_DETECT = 0;
	return FLAG_MEM_FAULT;
}
#endif

#if CONFIG_IAR == 1
void HardFault_Handler(void)
{
	long msp = __get_MSP();
	msp += 0x1c; //shift to PC pointer position

	if(FLAG_MEM_DETECT) {
		FLAG_MEM_DETECT = 0;
		FLAG_MEM_FAULT  = 1;

		//modify pc to next instr, to avoid deadloop on '*p'
		*(unsigned *) msp += 2;
		return;
	}

	while(1);
}

int __sys_mem_detect(uint32_t addr)
{
	FLAG_MEM_FAULT  = 0;
	FLAG_MEM_DETECT = 1;

	//printf("Detecting 0x%08X ...\n", addr);
	volatile uint32_t *p = (volatile uint32_t *) addr;
	*p;

	FLAG_MEM_DETECT = 0;
	return FLAG_MEM_FAULT;
}
#endif

void sys_init(void)
{
	//default enable all timer when in single step debug mode
	//M0P_DEBUG_ACTIVE->DEBUG_ACTIVE = 0;
	sys_halting = 0;
	//NVIC_PriorityGroupConfig( NVIC_PriorityGroup_2);
	//SystemClock_Config();
	SystemCoreClockUpdate();

	//resource init
	RCC_EnableAHBPeriphClk(RCC_AHB_PERIPH_DMA, ENABLE);
	sys_resource_register("DMA", 8); //DMA_CH1~8

	//clock @ adclk, max = 18MHz
	ADC_ConfigClk(ADC_CTRL3_CKMOD_AHB, RCC_ADCHCLK_DIV3);

	//clock @ adc_1mhz
#if CONFIG_WITH_HSE == 1
	#if CONFIG_HSE_VALUE == 16000000
	RCC_ConfigAdc1mClk(RCC_ADC1MCLK_SRC_HSE, RCC_ADC1MCLK_DIV16); //must always 1MHz
	#elif CONFIG_HSE_VALUE == 8000000
	RCC_ConfigAdc1mClk(RCC_ADC1MCLK_SRC_HSE, RCC_ADC1MCLK_DIV8); //must always 1MHz
	#else
	#error "HSE clock must be 8M/16MHZ!!"
	#endif
#else
	/*HSI always = 8MHZ*/
	RCC_ConfigAdc1mClk(RCC_ADC1MCLK_SRC_HSI, RCC_ADC1MCLK_DIV8);
#endif

#if CONFIG_SYS_TIMER == 1
	sys_timer_init();
#endif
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
	printf("  MCU = '%s'\n", "N32G032X");
	//printf("  RAM =		 20 K\n");
	printf("  ROM =		%03d K(Detected!)\n", sys_mem_detect_size(FLASH_BASE, 1024) >> 10);
	printf("  RAM =		%03d K(Detected!)\n", sys_mem_detect_size(SRAM_BASE, 1024) >> 10);
	printf("STACK = %10d B\n", CONFIG_STACK_SIZE);
	printf(" HEAP = %10d B\n", CONFIG_HEAP_SIZE);
	{
		RCC_ClocksType clks;
		RCC_GetClocksFreqValue(&clks);
		printf(" CORE = %10.6f MHz\n", clks.SysclkFreq / 1e6);
		printf(" HCLK = %10.6f MHz\n", clks.HclkFreq / 1e6);
		printf("PCLK1 = %10.6f MHz\n", clks.Pclk1Freq / 1e6);
		printf("PCLK2 = %10.6f MHz\n", clks.Pclk2Freq / 1e6);
		//printf("ADCLK = %10.6f MHz(should < 18, ASYNC_PLL)\n", clks.AdcPllClkFreq / 1e6);
		printf("ADCLK = %10.6f MHz(should < 18, SYNC_HCLK)\n", clks.AdcHclkFreq / 1e6);
	}
#endif
#if CONFIG_WITH_RTOS == 1
#else
	#if CONFIG_LIB_LWIP == 1
	net_init();
	#endif
#endif
	__sys_ready();
}

#include "shell/cmd.h"

#if CONFIG_LIB_SHELL == 1
static int cmd_mcu_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		//"mcu sram xx	xx=32/64/96/128, modify SRAM_CODE_MODE\n"
		//"mcu iwdg 1/0   enable/disable IWDG\n"
		"mcu fill addr  todo mem w(def = 64bytes)\n"
		"mcu dump addr  todo mem r(def = 64bytes)\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		hexdump("UUID", UID_BASE, UID_LENGTH);
		hexdump("UCID", UCID_BASE, UCID_LENGTH);
		return 0;
	}

	enum {
		CMD_SRAM,
		CMD_IWDG,
		CMD_FILL,
		CMD_DUMP,
	};

	const char *cmd_list[] = {"sram", "iwdg", "fill", "dump"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_FILL:
		{
			int addr, size = 16;
			sys_verify(argc >= 3);
			sys_verify(!xtoi(argv[2], &addr));
			if(argc > 3) {
				sys_verify(!xtoi(argv[3], &size));
			}

			uint8_t *paddr = (uint8_t *) addr;
			for(int i = 0; i < size;  i ++) {
				paddr[i] = i & 0xff;
			}
		}
		break;
	case CMD_DUMP:
		{
			int addr = 0x20000000, size = 64;
			if(argc > 2) sys_verify(!xtoi(argv[2], &addr));
			if(argc > 3) sys_verify(!xtoi(argv[3], &size));

			uint8_t *data = (uint8_t *) addr;
			hexdump(NULL, data, size);
		}
		break;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

DECLARE_CMD(cmd_mcu) = {"mcu", cmd_mcu_func, "cm32m10x mcu tools"};
#endif
