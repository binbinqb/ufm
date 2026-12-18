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
#include "ch32f20x.h"
#include "ch32f20x_rcc.h"
#include "ch32f20x_flash.h"
#include "ch32f20x_misc.h"
#include "ulp/net.h"
//#if CONFIG_LIB_LWIP == 1

//#endif

#define R8_USER_ADDR 0x1ffff802
#define sram_size_list_sz \
	(sizeof(sram_size_list) / sizeof(sram_size_list[0]))

#if (CONFIG_CPU_CH32F203xC == 1) || (CONFIG_CPU_CH32F207 == 1)
static const int sram_size_list[] = {128, 96, 64, 32};
#elif (CONFIG_CPU_CH32F208 == 1)
static const int sram_size_list[] = {64, 48, 32, 32};
#else
static int sram_size_list[0];
#endif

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
	const int *puuid = (const int *) 0x1FFFF7E8;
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
#if CONFIG_WITH_RTOS == 1
		__os_tick();
#endif
	}
}

static uint8_t FLAG_MEM_DETECT = 0;
static uint8_t FLAG_MEM_FAULT  = 0;

__asm inline void mem_detect_exit(void)
{
	/*must modify R7 or mem_detect_read will access [R7],
	hardfault again when hardfault() exit*/
	MOV R7, LR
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

void sys_init(void)
{
	//default enable all timer when in single step debug mode
	//M0P_DEBUG_ACTIVE->DEBUG_ACTIVE = 0;
	sys_halting = 0;
	NVIC_PriorityGroupConfig( NVIC_PriorityGroup_2);
	SystemClock_Config();
	SystemCoreClockUpdate();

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
	/*
	during power-up, mcu will copy code from flash to sram
	then it could 0 wait exec the code. the sram left will
	be used as user ram. size of code-flash is determined by
	SRAM_CODE_MODE:

	ROM=480K,RAM=320K //CH32F20xC(CH32F203RC/VC,CH32F207VC)
	00：CODE-192KB + RAM-128KB (192+128=320)
	01：CODE-224KB + RAM-96KB (224+96=320)
	10：CODE-256KB + RAM-64KB (256+64=320)
	11：CODE-288KB + RAM-32KB (288+32=320)

	ROM=???K,RAM=192K //D8W(CH32F208RB/WB)
	00：CODE-128KB + RAM-64KB (128+64=192)
	01：CODE-144KB + RAM-48KB (144+48=192)
	1x：CODE-160KB + RAM-32KB (160+32=192)
	*/

	printf("  MCU = '%s'\n", "CH32F20X");

#if (CONFIG_CPU_CH32F203x8 == 1)
	const volatile uint16_t *R16_ESIG_FLACAP = (const volatile uint16_t *) 0x1FFFF7E0;
	printf("  ROM =        %03d K(ZW)\n", *R16_ESIG_FLACAP);
	//printf("  RAM =         20 K\n");
#endif

#if (CONFIG_CPU_CH32F203xC == 1) || (CONFIG_CPU_CH32F207 == 1)
	{
		const uint8_t *pRUSER = (const uint8_t *) R8_USER_ADDR;
		uint8_t RUSER = *pRUSER;
		int sz_ram = sram_size_list[RUSER >> 6];
		int sz_rom = 320 - sz_ram;
		printf("  ROM =        %03d K(ZW)\n", sz_rom);
		//printf("  RAM =        %03d K\n", sz_ram);
	}
#endif

#if CONFIG_CPU_CH32F208 == 1
	{
		const uint8_t *pRUSER = (const uint8_t *) R8_USER_ADDR;
		uint8_t RUSER = *pRUSER;
		int sz_ram = sram_size_list[RUSER >> 6];
		int sz_rom = 192 - sz_ram;
		printf("  ROM =        %03d K(ZW)\n", sz_rom);
		//printf("  RAM =        %03d K\n", sz_ram);
	}
#endif

	printf("  ROM =        %03d K(ZW+NZW)\n", sys_mem_detect_size(FLASH_BASE, 16*1024) >> 10);
	printf("  RAM =        %03d K\n", sys_mem_detect_size(SRAM_BASE, 16*1024) >> 10);
	printf("STACK = %10d B\n", CONFIG_STACK_SIZE);
	printf(" HEAP = %10d B\n", CONFIG_HEAP_SIZE);
	{
		RCC_ClocksTypeDef clks;
		RCC_GetClocksFreq(&clks);
		printf(" CORE = %10.6f MHz\n", clks.SYSCLK_Frequency / 1e6);
		printf(" HCLK = %10.6f MHz\n", clks.HCLK_Frequency / 1e6);
		printf("PCLK1 = %10.6f MHz(should < 144)\n", clks.PCLK1_Frequency / 1e6);
		printf("PCLK2 = %10.6f MHz(should < 144)\n", clks.PCLK2_Frequency / 1e6);
		printf("ADCLK = %10.6f MHz(should <  14)\n", clks.ADCCLK_Frequency / 1e6);
	}
	net_init();
#endif
//#if CONFIG_WITH_RTOS == 1
//#else
//	#if CONFIG_LIB_LWIP == 1

//	#endif
//#endif
	__sys_ready();
}

static __weak void SystemClock_Config(void)
{
#if CONFIG_WITH_HSE == 1
	RCC->CTLR |= RCC_HSEON;
	for(int StartUpCounter = 0;; StartUpCounter ++) {
		if(RCC->CTLR & RCC_HSERDY)
			break;

		StartUpCounter ++;
		if(StartUpCounter > HSE_STARTUP_TIMEOUT) {
			hangup(); //HSE start-up fail
		}
	}
#endif

	/* HCLK = SYSCLK */
	RCC->CFGR0 |= (uint32_t)RCC_HPRE_DIV1;
	/* PCLK1 = HCLK */
	RCC->CFGR0 |= (uint32_t)RCC_PPRE1_DIV1; //max 144MHz
	/* PCLK2 = HCLK/2 */
	RCC->CFGR0 |= (uint32_t)RCC_PPRE2_DIV2; //72mhz, max 144MHz
	RCC->CFGR0 |= (uint32_t)RCC_ADCPRE_DIV6; //12Mhz, max 14Mhz

	//pll3 = 60Mhz for ETH_PHY
#if CONFIG_CPU_CH32F207 == 1
	#if HSE_VALUE == 8000000
	RCC_PREDIV2Config( RCC_PREDIV2_Div2 ); //8MHz / 2 = 4MHz
	#elif HSE_VALUE == 16000000
	RCC_PREDIV2Config( RCC_PREDIV2_Div4 ); //16MHz / 4 = 4MHz
	#else
	#error "HSE is not supported yet!!!"
	#endif
	RCC_PLL3Cmd( DISABLE );
	RCC_PLL3Config( RCC_PLL3Mul_15 ); //15*4 = 60MHz
	//RCC_MCOConfig( RCC_MCO_PLL3CLK );
	RCC_PLL3Cmd( ENABLE );
	while( RESET == RCC_GetFlagStatus( RCC_FLAG_PLL3RDY ) );
#endif

	//default pll in = HSI(8MHZ)
	RCC->CFGR0 &= ~(RCC_PLLSRC | RCC_PLLXTPRE | RCC_PLLMULL);
#if CONFIG_WITH_HSE == 1
	#if (HSE_VALUE == 8000000) || (HSE_VALUE == 12000000)
		RCC->CFGR0 |= RCC_PLLSRC_HSE | RCC_PLLXTPRE_HSE;
	#elif HSE_VALUE == 16000000 //prediv it to 8MHz
		RCC->CFGR0 |= RCC_PLLSRC_HSE | RCC_PLLXTPRE_HSE_Div2;
	#else
		#error "HSE is not supported yet!!!"
	#endif
#endif

#if CONFIG_CPU_CH32F207 == 1 //F207 is different with others
	#if CONFIG_CORE_MHZ == 144
		#if (HSE_VALUE == 8000000) || (HSE_VALUE == 16000000) //144MHz/8 = 18
		RCC->CFGR0 |= RCC_PLLMULL18_EXTEN;
		#elif HSE_VALUE == 12000000 //144MHZ/12=12
		RCC->CFGR0 |= RCC_PLLMULL12_EXTEN;
		#else
		RCC->CFGR0 |= RCC_PLLMULL18; //HSI=8MHZ
		#endif
	#elif CONFIG_CORE_MHZ == 72
		#if (HSE_VALUE == 8000000) || (HSE_VALUE == 16000000) //144MHz/8 = 18
		RCC->CFGR0 |= RCC_PLLMULL9_EXTEN;
		#elif HSE_VALUE == 12000000 //144MHZ/12=12
		RCC->CFGR0 |= RCC_PLLMULL6_EXTEN;
		#else
		RCC->CFGR0 |= RCC_PLLMULL9; //HSI=8MHZ
		#endif
	#else
		#error "CORE_MHZ is not supported yet!!!"
	#endif
#else
	#if CONFIG_CORE_MHZ == 144
		#if (HSE_VALUE == 8000000) || (HSE_VALUE == 16000000) //144MHz/8 = 18
		RCC->CFGR0 |= RCC_PLLMULL18;
		#elif HSE_VALUE == 12000000 //144MHZ/12=12
		RCC->CFGR0 |= RCC_PLLMULL12;
		#else
		RCC->CFGR0 |= RCC_PLLMULL18; //HSI=8MHZ
		#endif
	#elif CONFIG_CORE_MHZ == 72
		#if (HSE_VALUE == 8000000) || (HSE_VALUE == 16000000) //144MHz/8 = 18
		RCC->CFGR0 |= RCC_PLLMULL9;
		#elif HSE_VALUE == 12000000 //144MHZ/12=12
		RCC->CFGR0 |= RCC_PLLMULL6;
		#else
		RCC->CFGR0 |= RCC_PLLMULL9; //HSI=8MHZ
		#endif
//	#else
//		#error "CORE_MHZ is not supported yet!!!"
	#endif
#endif

	/* Enable PLL */
	RCC->CTLR |= RCC_PLLON;
	while((RCC->CTLR & RCC_PLLRDY) == 0);

	/* Select PLL as system clock source */
	RCC->CFGR0 &= (uint32_t)((uint32_t)~(RCC_SW));
	RCC->CFGR0 |= (uint32_t)RCC_SW_PLL;
	/* Wait till PLL is used as system clock source */
	while ((RCC->CFGR0 & (uint32_t)RCC_SWS) != (uint32_t)0x08);

	RCC_AHBPeriphClockCmd(RCC_AHBPeriph_DMA1, ENABLE);
	RCC_AHBPeriphClockCmd(RCC_AHBPeriph_DMA2, ENABLE);
	RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO, ENABLE);
}

#include "shell/cmd.h"

#if CONFIG_LIB_SHELL == 1
static int cmd_mcu_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"mcu sram xx    xx=32/64/96/128, modify SRAM_CODE_MODE\n"
		"mcu iwdg 1/0   enable/disable IWDG\n"
		"mcu fill addr  todo mem w(def = 64bytes)\n"
		"mcu dump addr  todo mem r(def = 64bytes)\n"
	};

	if(argc == 1) {
		printf("%s", usage);

		//usr options
		printf("[0x1FFFF800] = 0x%08X(USER|RDPR)\n", *(uint32_t *) 0x1FFFF800);
		printf("[0x1FFFF804] = 0x%08X(DAT1|DAT0)\n", *(uint32_t *) 0x1FFFF804);
		printf("[0x1FFFF808] = 0x%08X(WRP1|WRP0)\n", *(uint32_t *) 0x1FFFF808);
		printf("[0x1FFFF80C] = 0x%08X(WRP3|WRP2)\n", *(uint32_t *) 0x1FFFF80C);

		//vendor options
		printf("[0x1FFFF700] = 0x%08X(VENDOR0)\n", *(uint32_t *) 0x1FFFF700);
		printf("[0x1FFFF704] = 0x%08X(VENDOR1)\n", *(uint32_t *) 0x1FFFF704);
		printf("[0x1FFFF708] = 0x%08X(VENDOR2)\n", *(uint32_t *) 0x1FFFF708);
		printf("[0x1FFFF70C] = 0x%08X(VENDOR3)\n", *(uint32_t *) 0x1FFFF70C);

		//flash signature
		printf("[0x1FFFF7E0] = 0x%08X(FLASH_KB)\n", *(uint32_t *) 0x1FFFF7E0);
		printf("[0x1FFFF7E8] = 0x%08X(UID1)\n", *(uint32_t *) 0x1FFFF7E8);
		printf("[0x1FFFF7EC] = 0x%08X(UID2)\n", *(uint32_t *) 0x1FFFF7EC);
		printf("[0x1FFFF7F0] = 0x%08X(UID3)\n", *(uint32_t *) 0x1FFFF7F0);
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

	const uint8_t *pRUSER = (const uint8_t *) R8_USER_ADDR;
	uint8_t RUSER = *pRUSER;

	switch(cmd) {
	case CMD_SRAM:
		{
			int sram_size = 0;
			sys_verify(argc >= 3);
			sys_verify(!xtoi(argv[2], &sram_size));

			sram_size = in_list_int(sram_size, sram_size_list, sram_size_list_sz);
			sys_verify(sram_size != NOT_IN_LIST);
			RUSER &= ~0xC0;
			RUSER |= sram_size << 6;
		}
		break;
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

	if(*pRUSER != RUSER) {
		FLASH_Unlock();
		FLASH_ProgramOptionByteData((uint32_t)pRUSER, RUSER);
		FLASH_Lock();
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
	return 0;
}

DECLARE_CMD(cmd_mcu) = {"mcu", cmd_mcu_func, "ch32 mcu tools"};
#endif
