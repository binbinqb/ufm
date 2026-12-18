/**
 *  hpbase.c
 *  miaofng@2019-04-01 initial version
 *  low power modes:
 *  1, normal -> 34.9mA
 *  2, idle   -> 34.9mA * 0.2S + 16.5mA * 1.8S
 *  3, stop   -> 34.9mA * 0.2S + 1.32mA * 1.8S
 *
 *  todos:
 *  1, stop2 mode with RTC on, still has 1.3mA, why?
 *  - A7139 IDLE = 0.450mA
 *  - 2 EXTI QPU(40KR)?
 *  - RTC Back-up domain should be closed after access?
 *  - battery detect 100K pull-up = 0.033mA
 *  - other?
 *  2, NRF IRQ is Turned Off in NVIC, but still wake-up MCU, why?
 *  3, NRF wake-up the MCU, time&RTC in correct
 *
 */

#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "hpbase.h"
#include <string.h>
#include "shell/shell.h"
#include "shell/cmd.h"
#include "bsp.h"
#include "ulp/nvm.h"
#include "hp433.h"
#include "hp24g.h"

#include "stm32l4xx_ll_bus.h"
#include "stm32l4xx_ll_system.h"
#include "stm32l4xx_ll_pwr.h"
#include "stm32l4xx_ll_rcc.h"
#include "stm32l4xx_ll_utils.h"
#include "stm32l4xx_ll_cortex.h"
#include "stm32l4xx_ll_rcc.h"
#include "stm32l4xx_ll_lptim.h"
#include "stm32l4xx_ll_iwdg.h"

#define HPBASE_BOOT_MS (hpbase_config.boot_delay * 1000)

hpbase_mode_t hpbase_mode;
uint8_t hpbase_lost; //1 indicates lost link with hpsub
uint8_t hpbase_stop; //requested by remote hpsub
uint8_t hpbase_stop_halt; //now is in 2.4g halt state@stop_mode
uint8_t hpbase_warn; //1 indicates base in warn state
uint8_t hpbase_boot; //1 indicates booting
uint8_t hpbase_vlow; //1 indicates battery voltage is low
static time_t hpbase_timer_reboot_on_lost;
static time_t hpbase_timer_reboot_on_ncid;
uint8_t hpbase_lost_tick_send;

/*only for debug purpose*/
hpbase_debug_t hpbase_debug;
int core_clk = 0;

hpbase_config_t hpbase_config __nvm;
const hpbase_config_t hpbase_config_def = {
	.bid = 0x0001,
	.sid = 0x0001,
	.mhz = HPOS_24G_FREQ,
	.kps = HPOS_24G_KBPS,
	.dbm = 7, //HPOS_24G_PDBM,
	.threshold_come = 24,
	.threshold_lost = 16,
	.kps_433 = HPOS_433_KBPS,
	.dbm_433 = HPOS_433_PDBM,
	.magic = HPBASE_MAGIC_V12,
#if 0
	.idle_ms = 30*1000,
	.stop_ms = 30*60*1000, //not used
	.work_ms = 100+20, //not used
	.halt_ms = 1800-20, //not used
#else
	.work_cards_min = 10,
	.boot_delay = 60, //unit: S

	.stop_work_ms = HPBASE_STOP_WORK_MS,
	.stop_halt_ms = HPBASE_STOP_HALT_MS,

	//.hpsub_txch = HPOS_433_CH_BROADCAST_DEF,
	.qos_min = HPBASE_QOS_MIN_DEF,

	.vlow = 3100,

	.reboot_on_lost = 3, //unit: min, 0=no reboot
	.reboot_on_ncid = 10,
#endif
};

const char *const hpbase_mode_names[] = {
	"INIT",
	"ERROR",
	"WORK",
	"IDLE",
	"STOP",
};

const sys_emsg_t sys_emsg_list[] = {
	{HPBASE_E_CFG,      "CFG"},
	{HPBASE_E_VLOW,     "VBAT_LOW"},
	//end of list
	{HPBASE_E_OK,       "OK"},
};

static void hpbase_print_config(void)
{
	int32_t addr = HPOS_433_ACMD(hpbase_config.sid);
	float mhz = HPOS_433_FREQ(hpbase_config.sid);

	printf("----433MHZ-----\n");
	printf("  freq = %3.6f MHz\n", mhz);
	printf("  kbps = %d\n", hpbase_config.kps_433);
	printf("  pdbm = %d\n", hpbase_config.dbm_433);
	printf("  addr = 0x%08X\n", addr);
	printf("----2.4GHZ-----\n");
	printf("   mhz = %04d\n", hpbase_config.mhz);
	printf("   kps = %d\n", hpbase_config.kps);
	printf("   dbm = %d\n", hpbase_config.dbm);
	printf("  addr = 0x%08X\n", HPOS_24G_ADDR);
	printf("----hpbase-----\n");
	printf("   bid = #%d\n", hpbase_config.bid);
	printf("  ssid = #%d(%d@hwid)\n", SID2SSID(hpbase_config.sid), hpbase_config.sid);
	printf("   qos = %d.min\n", hpbase_config.qos_min);
	printf("  come = %d\n", hpbase_config.threshold_come);
	printf("  lost = %d\n", hpbase_config.threshold_lost);
	printf("  boot = %d S\n", hpbase_config.boot_delay);
	printf("reboot = %d min@ncid(%d min@lost)\n",
		hpbase_config.reboot_on_ncid,
		hpbase_config.reboot_on_lost
	);
	printf("  vlow = %d mV\n", hpbase_config.vlow);
	printf("  work = %d cards at least\n", hpbase_config.work_cards_min);
	printf("  stop = %d.halt+%d.work mS\n",
		hpbase_config.stop_halt_ms,
		hpbase_config.stop_work_ms
	);
}

int hpbase_is_warned(void)
{
	return hpbase_warn;
}

static int on_warn_base_timeout(void)
{
	hpbase_warn = 0;
	return 0;
}

static int on_boot_timer(void) {
	hpbase_boot = 0;
	return 0;
}

void hpbase_warn_base(int mS)
{
	hpbase_warn = 1;
	sys_alarm(mS, on_warn_base_timeout);
}

void hpbase_core_speed(int mhz)
{
	switch(mhz) {
	case 80:
		LL_FLASH_SetLatency(LL_FLASH_LATENCY_4);
		while(LL_FLASH_GetLatency() != LL_FLASH_LATENCY_4);
		LL_PWR_SetRegulVoltageScaling(LL_PWR_REGU_VOLTAGE_SCALE1);

		//16MHZ / 2 * 10 = 80MHZ
		LL_RCC_HSE_Enable();
		while(LL_RCC_HSE_IsReady() != 1);
		LL_RCC_PLL_ConfigDomain_SYS(LL_RCC_PLLSOURCE_HSE, LL_RCC_PLLM_DIV_1, 10, LL_RCC_PLLR_DIV_2);
		LL_RCC_PLL_Enable();
		while(LL_RCC_PLL_IsReady() != 1);
		LL_RCC_PLL_EnableDomain_SYS();

		LL_RCC_SetSysClkSource(LL_RCC_SYS_CLKSOURCE_PLL);
		while(LL_RCC_GetSysClkSource() != LL_RCC_SYS_CLKSOURCE_STATUS_PLL);
		break;

	case 40:
		LL_FLASH_SetLatency(LL_FLASH_LATENCY_4);
		while(LL_FLASH_GetLatency() != LL_FLASH_LATENCY_4);
		LL_PWR_SetRegulVoltageScaling(LL_PWR_REGU_VOLTAGE_SCALE1);

		//16MHZ / 2 * 10 = 80MHZ
		LL_RCC_HSE_Enable();
		while(LL_RCC_HSE_IsReady() != 1);
		LL_RCC_PLL_ConfigDomain_SYS(LL_RCC_PLLSOURCE_HSE, LL_RCC_PLLM_DIV_1, 5, LL_RCC_PLLR_DIV_2);
		LL_RCC_PLL_Enable();
		while(LL_RCC_PLL_IsReady() != 1);
		LL_RCC_PLL_EnableDomain_SYS();

		LL_RCC_SetSysClkSource(LL_RCC_SYS_CLKSOURCE_PLL);
		while(LL_RCC_GetSysClkSource() != LL_RCC_SYS_CLKSOURCE_STATUS_PLL);
		break;
	case 16:
		//LL_RCC_PLL_Disable();
		LL_RCC_SetSysClkSource(LL_RCC_SYS_CLKSOURCE_HSE);
		while(LL_RCC_GetSysClkSource() != LL_RCC_SYS_CLKSOURCE_STATUS_HSE);
		LL_FLASH_SetLatency(LL_FLASH_LATENCY_1);
		while(LL_FLASH_GetLatency() != LL_FLASH_LATENCY_1);
		LL_PWR_SetRegulVoltageScaling(LL_PWR_REGU_VOLTAGE_SCALE2);
		break;
	default:
		break;
	}

	SystemCoreClockUpdate();
	time_on_halt_exit();
}

static int hpbase_on_halt_switch(void)
{
	int ms_wait = 0;
	sys_verify(hpbase_mode == HPBASE_MODE_STOP);

	hpbase_stop_halt = !hpbase_stop_halt;
	ms_wait = hpbase_stop_halt ? \
		hpbase_config.stop_halt_ms : hpbase_config.stop_work_ms;

	if(hpbase_debug.list_stop) {
		if(!shell_is_paused(NULL)) {
			printf("<+0, {'tick':%08d, 'halt':%d, 'wait':%04d}\n",
				(int)time_get(0),
				hpbase_stop_halt,
				ms_wait
			);
		}
	}

error:
	return ms_wait;
}

int hpbase_switch(hpbase_mode_t mode_new)
{
	int ecode = -1;
	if(hpbase_mode == HPBASE_MODE_WORK) {
		if(mode_new != HPBASE_MODE_WORK) {
			//only work mode is allowed during boot stage
			sys_verify(!hpbase_boot);
			//only work mode is allowed during shell active
			sys_verify(shell_is_muted(NULL));
		}
	}

	if(mode_new != hpbase_mode) {
		switch(mode_new) {
		case HPBASE_MODE_WORK:
			sys_low_power(0);
			//hpbase_core_speed(80);
			//led_flash(LED_SYS);
			break;

		case HPBASE_MODE_IDLE:
			sys_low_power(0);
			//hpbase_core_speed(80);
			//led_flash(LED_SYS);
			hpbase_boot = 1;
			sys_alarm(10000, on_boot_timer);
			break;

		case HPBASE_MODE_STOP:
			sys_verify(!hpbase_boot);
			//led_off(LED_SYS);
			sys_low_power(1);
			//hpbase_core_speed(16);
			sys_alarm(0, hpbase_on_halt_switch);
			break;

		default:
			sys_assert(1 == 0);
		}

		hpbase_mode = mode_new;
		if(hpbase_debug.list_mode) {
			printf("<+0, {'tick': %08d, 'mode': '%s'}\n",
				(int)time_get(0),
				hpbase_mode_names[hpbase_mode]
			);
		}
	}

	ecode = 0;
error:
	return ecode;
}

//run period = 1s
void hpbase_mode_update(void)
{
	//power mode update
	int req_idle = 0; //hpbase_cards_used < hpbase_config.work_cards_min;
	int req_stop = 0; //hpbase_stop || hpbase_lost || (hpbase_cards_used == 0);

	int reboot = 0;
	hpbase_lost_tick_send ++;
	if(hpbase_lost_tick_send > 3)
		reboot = 1;

	if(hpbase_timer_reboot_on_lost) {
		if(!hpbase_lost) {
			hpbase_timer_reboot_on_lost = time_get(hpbase_config.reboot_on_lost * 60 * 1000);
		}

		if(time_left(hpbase_timer_reboot_on_lost) < 0) {
			reboot = 1;
		}
	}

	if(hpbase_timer_reboot_on_ncid) {
		if(hpbase_stop || (hpbase_cards_used != 0)) {
			hpbase_timer_reboot_on_ncid = time_get(hpbase_config.reboot_on_ncid * 60 * 1000);
		}

		if(time_left(hpbase_timer_reboot_on_ncid) < 0) {
			reboot = 1;
		}
	}

	//feed dog
	if(!reboot) sys_feed();

	switch(hpbase_mode) {
	case HPBASE_MODE_WORK:
		if( req_idle) hpbase_switch(HPBASE_MODE_IDLE);
		break;
	case HPBASE_MODE_IDLE:
		if(!req_idle) hpbase_switch(HPBASE_MODE_WORK);
		if( req_stop) hpbase_switch(HPBASE_MODE_STOP);
		break;
	case HPBASE_MODE_STOP:
		if(!req_stop) hpbase_switch(HPBASE_MODE_IDLE);
		break;
	default:
		sys_assert(1 == 0);
	}
}

static void hpbase_init(void)
{
	sys_emsg = NULL; //force to use sys_emsg_list
	memset(&hpbase_debug, 0x00, sizeof(hpbase_debug));
	hpbase_lost = 1;
	hpbase_stop = 0;
	hpbase_stop_halt = 0;
	hpbase_warn = 0;
	hpbase_vlow = 0;
	hpbase_lost_tick_send = 0;

	hpbase_mode = HPBASE_MODE_INIT;
	led_on(LED_SYS);
	led_on(LED_ERR);

	{
		if(!nvm_is_null()) {
			if(hpbase_config.magic == HPBASE_MAGIC_V12) {
				//convert to V20
				uint16_t bid_old = hpbase_config.bid;
				uint16_t sid_old = hpbase_config.sid;
				memcpy(&hpbase_config, &hpbase_config_def, sizeof(hpbase_config));
				hpbase_config.sid = SSID2SID(sid_old);
				hpbase_config.bid = bid_old;
				hpbase_config.magic = HPBASE_MAGIC_V20;
			}
		}

		if(nvm_is_null() || (hpbase_config.magic != HPBASE_MAGIC_V20)) {
			sys_error("hpbase_config is corrupt, using default ...\n");
			memcpy(&hpbase_config, &hpbase_config_def, sizeof(hpbase_config));
			sys_ecode = HPBASE_E_CFG;
		}

		if(hpbase_config.qos_min >16) { //invalid, original wait_work(=20)
			hpbase_config.qos_min = 3;
		}
		hpbase_print_config();
	}

	hpbase_timer_reboot_on_lost = 0;
	hpbase_timer_reboot_on_ncid = 0;
	if(hpbase_config.reboot_on_lost)
		hpbase_timer_reboot_on_lost = time_get(hpbase_config.reboot_on_lost * 60 * 1000);
	if(hpbase_config.reboot_on_ncid)
		hpbase_timer_reboot_on_ncid = time_get(hpbase_config.reboot_on_ncid * 60 * 1000);

	//apply boot delay in case not rst by iwdg
	hpbase_boot = 0;
	if(!LL_RCC_IsActiveFlag_IWDGRST()) {
		LL_RCC_ClearResetFlags();
		hpbase_boot = 1;
		int boot_delay = hpbase_config.boot_delay * 1000;
		boot_delay = (boot_delay < 5000) ? 5000 : boot_delay;
		sys_alarm(boot_delay, on_boot_timer);
	}
	else {
		hpbase_boot = 1;
		sys_alarm(5000, on_boot_timer);
	}

	sys_verify(!hpbase_cards_init());
	sys_verify(!bsp_init());
	sys_verify(!hp24g_init());
#if WITH_REPORT == 1
	sys_verify(!hp433_init());
#endif

error:
	/*always enter into work mode during boot stage to avoid:
	- swd re-flash failure during halt
	- nvm configuration through cnsl is unusable during halt
	*/
	led_off(LED_ERR);
	led_flash(LED_SYS);
	hpbase_switch(HPBASE_MODE_WORK);
}

void hpbase_halt(void)
{
	if(hpbase_mode == HPBASE_MODE_STOP) {
		if(hpbase_stop_halt) hp24g_on_halt_enter();
	}
	bsp_on_halt_enter();
}

void hpbase_wake(void)
{
	bsp_on_halt_exit();
	if(hpbase_mode == HPBASE_MODE_STOP) {
		if(hpbase_stop_halt) hp24g_on_halt_exit();
	}
}

#if CONFIG_SYS_LOWPOWER == 1
//callback @ sys_halt just before sleep
void __sys_on_halt(void)
{
	__disable_irq();
	hpbase_halt();
	BSP_LED_SYS_N(); //led_off(LED_SYS);
	__enable_irq();
}

//callback @ sys_halt after wake-up
void __sys_on_wake(void)
{
	__disable_irq();
	BSP_LED_SYS_Y(); //led_on(LED_SYS);
	if(hpbase_debug.y) {
		//core clk is 48MHz already
		//note: uart baudrate incorrect during core_clk=48MHZ
		hpbase_core_speed(80);
	}
	hpbase_wake();
#if 0
	if(hpbase_debug.list_halt) {
		printf("<+0, {'tick':%08d, 'halt_ms':%04d}\n",
			(int)time_get(0),
			last_sleep
		);
	}
#endif
	__enable_irq();
}
#endif

int main(void)
{
	sys_init();
	hpbase_init();
	shell_mute(NULL);

	while(1) {
		sys_update();
	}
}

static int cmd_list_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"list base            get base current status\n"
		"list rpts [cid]      list card info when nrf recv a card rpt\n"
		"list card [cid]      list card info when qos changed\n"
		"list stat [cid]      list card info when status changed\n"
		"list echo            list hpsub echo\n"
		"list halt            list halt mode last sleep time\n"
		"list mode            list mode changes\n"
		"list send            list send interval when lost\n"
		"list stop            list stop mode halt switch\n"
	};

	memset(&hpbase_debug, 0x00, sizeof(hpbase_debug));
	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_LIST_BASE,
		CMD_LIST_RPTS,
		CMD_LIST_CARD,
		CMD_LIST_STAT,
		CMD_LIST_ECHO,
		CMD_LIST_HALT,
		CMD_LIST_MODE,
		CMD_LIST_SEND,
		CMD_LIST_STOP,
	};

	const char *cmd_list[] = {
		"base",
		"rpts", "card", "stat",
		"echo",
		"halt", "mode", "send", "stop"
	};

	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	if(argc > 2) {
		int cid;
		sys_verify(!xtoi(argv[2], &cid));
		sys_verify(HPOS_CID_IS_VALID(cid));
		hpbase_debug.cid = cid;
		hpbase_debug.cid_y = 1;
	}

	switch(cmd) {
	case CMD_LIST_BASE:
		printf("<+0, {'bid':%d, 'vbat':%d, 'ncid':%d}\n",
			hpbase_config.bid,
			bsp_vbat_get(),
			hpbase_cards_used
		);
		printf("================card_list================\n");
		hpbase_print_card_all();
		break;

	case CMD_LIST_RPTS:
		hpbase_debug.y = 1;
		hpbase_debug.list_rpts = 1;
		break;
	case CMD_LIST_CARD:
		hpbase_debug.y = 1;
		hpbase_debug.list_card = 1;
		break;
	case CMD_LIST_STAT:
		hpbase_debug.y = 1;
		hpbase_debug.list_stat = 1;
		break;

	case CMD_LIST_ECHO:
		hpbase_debug.y = 1;
		hpbase_debug.list_echo = 1;
		break;

	case CMD_LIST_HALT:
		hpbase_debug.y = 1;
		hpbase_debug.list_halt = 1;
		break;

	case CMD_LIST_MODE:
		hpbase_debug.y = 1;
		hpbase_debug.list_mode = 1;
		break;

	case CMD_LIST_SEND:
		hpbase_debug.y = 1;
		hpbase_debug.list_send = 1;
		break;

	case CMD_LIST_STOP:
		hpbase_debug.y = 1;
		hpbase_debug.list_stop = 1;
		break;

	default:
		sys_verify(1 == 0);
		break;
	}

	emsg = CMD_ERR_NONE;
	shell_pause(NULL, 0);

error:
	if(cmd == CMD_LIST_MODE) printf("<+0, {'mode':'%s'}\n", hpbase_mode_names[hpbase_mode]);
	else cmd_error(emsg);
}

const cmd_t cmd_list = {"list", cmd_list_func, "hpbase debug cmds"};
DECLARE_SHELL_CMD(cmd_list)

static int cmd_warn_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"warn base [mS]\n"
		"warn card 0x1234	 	warn card of specified cid(hex or dec)\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_BASE,
		CMD_CARD,
	};

	const char *cmd_list[] = {"base", "card"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_BASE:
		{
			int ms = HPOS_WARN_MS;
			if(argc > 2) {
				sys_verify(!xtoi(argv[2], &ms));
				sys_verify(ms > 0);
			}
			hpbase_warn_base(ms);
		}
		break;
	case CMD_CARD:
		{
			int cid;
			sys_verify(argc > 2);
			sys_verify(!xtoi(argv[2], &cid));
			sys_verify(HPOS_CID_IS_VALID(cid));
			hpbase_warn_card(cid);
		}
		break;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_warn = {"warn", cmd_warn_func, "warn emulate"};
DECLARE_SHELL_CMD(cmd_warn)

static int cmd_hpbase_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"hpbase  bid xx            hpbase_config.bid = xxx\n"
		"hpbase ssid xx            hpbase_config.sid = xxx\n"
		"hpbase come xx            xx = 1~31, threshold for CARD_COME\n"
		"hpbase lost xx            xx = 1~31, threshold for CARD_LOST\n"
		"hpbase work 10            min cards to maintain base at work mode\n"
		"hpbase stop 1850 [150]    stop mode time settings(2.4g=Off)\n"
		"hpbase vlow 3100          config low vbat alarm threshold\n"
		"hpbase boot 60            config boot delay(unit: S)\n"
		"hpbase reboot 10 [3]      config no card reboot(unit: min, 0=disable)\n"
		"----2.4GHZ-----\n"
		"hpbase  mhz xx            @2.4G, xx = 2420, 2400~2527\n"
		"hpbase  kps xx            @2.4G, xx = 250/1000/2000\n"
		"hpbase  dbm xx            @2.4G, xx = -12/-6/-4/0/1/3/4/7\n"
		"----433MHZ-----\n"
		"hpbase kbps xx            @433M, xx = 2~100\n"
		"hpbase pdbm xx            @433M, xx = 0/5/10/15/20\n"
		"hpbase txch 0-63          @433M, config hpsub broadcast channel\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_MHZ,
		CMD_KPS,
		CMD_DBM,
		CMD_BID,
		CMD_QOS,

		CMD_HWID,
		CMD_SSID,
		CMD_KBPS,
		CMD_PDBM,
		CMD_TXCH,

		CMD_COME,
		CMD_LOST,

		CMD_WORK, //minimum card to maintain work mode
		CMD_STOP,
		CMD_BOOT, //boot delay
		CMD_REBOOT, //reboot_on_lost/ncid
		CMD_VLOW,
	};

	const char *cmd_list[] = {
		"mhz" , "kps" , "dbm" , "bid" , "qos",
		"hwid", "ssid", "kbps", "pdbm", "txch",
		"come", "lost",
		"work", "stop", "boot", "reboot", "vlow"
	};

	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;
	int ival;

	switch(cmd) {
	case CMD_MHZ:
		sys_verify(argc > 2);
		sys_verify(!xtoi(argv[2], &ival));
		sys_verify((ival >= 2400) && (ival <= 2400 + 127));
		hpbase_config.mhz = ival;
		break;
	case CMD_KPS:
		sys_verify(argc > 2);
		sys_verify(!xtoi(argv[2], &ival));
		sys_verify((ival >= 100) && (ival <= 2000));
		hpbase_config.kps = ival;
		break;
	case CMD_DBM:
		sys_verify(argc > 2);
		sys_verify(!xtoi(argv[2], &ival));
		hpbase_config.dbm = ival;
		break;
	case CMD_BID:
		sys_verify(argc > 2);
		sys_verify(!xtoi(argv[2], &ival));
		sys_verify(HPOS_BID_IS_VALID(ival));
		hpbase_config.bid = ival;
		break;

	case CMD_HWID:
	case CMD_SSID:
		if(argc > 2) {
			sys_verify(!xtoi(argv[2], &ival));
			sys_verify(HPOS_SID_IS_VALID(ival));
			if(cmd == CMD_SSID) ival = SSID2SID(ival);
			hpbase_config.sid = ival;
		}
		else {
			printf("<+0, {'ssid':%d, 'pdbm':%d, 'kbps':%d}\n",
				SID2SSID(hpbase_config.sid),
				hpbase_config.dbm_433,
				hpbase_config.kps_433
			);
			return 0;
		}
		break;
	case CMD_KBPS:
		sys_verify(argc > 2);
		sys_verify(!xtoi(argv[2], &ival));
		hpbase_config.kps_433 = ival;
		break;
	case CMD_PDBM:
		sys_verify(argc > 2);
		sys_verify(!xtoi(argv[2], &ival));
		hpbase_config.dbm_433 = ival;
		break;

#if 0
	case CMD_TXCH:
		sys_verify(argc > 2);
		sys_verify(!xtoi(argv[2], &ival));
		sys_verify((ival >= 0) && (ival <= 63));
		hpbase_config.hpsub_txch = ival;
		break;
#endif

	case CMD_QOS:
		sys_verify(argc > 2);
		sys_verify(!xtoi(argv[2], &ival));
		sys_verify((ival >= 0) && (ival <= 16));
		hpbase_config.qos_min = ival;
		break;
	case CMD_COME:
		sys_verify(argc > 2);
		sys_verify(!xtoi(argv[2], &ival));
		sys_verify((ival >= 0) && (ival <= 32));
		hpbase_config.threshold_come = ival;
		break;
	case CMD_LOST:
		sys_verify(argc > 2);
		sys_verify(!xtoi(argv[2], &ival));
		sys_verify((ival >= 0) && (ival <= 32));
		hpbase_config.threshold_lost = ival;
		break;

	case CMD_BOOT:
		sys_verify(argc > 2);
		sys_verify(!xtoi(argv[2], &ival));
		sys_verify((ival >= 10) && (ival < 256));
		hpbase_config.boot_delay = ival;
		break;
	case CMD_REBOOT:
		sys_verify(argc > 2);
		sys_verify(!xtoi(argv[2], &ival));
		sys_verify(ival >= 1);
		hpbase_config.reboot_on_ncid = ival;
		if(argc > 3) {
			sys_verify(!xtoi(argv[3], &ival));
			sys_verify(ival >= 1);
			hpbase_config.reboot_on_lost = ival;
		}
		break;
	case CMD_WORK:
		sys_verify(argc > 2);
		sys_verify(!xtoi(argv[2], &ival));
		sys_verify((ival <= HPBASE_NCID) && (ival >= 0));
		hpbase_config.work_cards_min = ival;
		break;
	case CMD_VLOW:
		sys_verify(argc > 2);
		sys_verify(!xtoi(argv[2], &ival));
		sys_verify(ival >= 1000);
		hpbase_config.vlow = ival;
		break;
	case CMD_STOP:
		sys_verify(argc > 2);
		sys_verify(!xtoi(argv[2], &ival));
		sys_verify(ival >= 0);
		hpbase_config.stop_halt_ms = ival;
		if(argc > 3) {
			sys_verify(!xtoi(argv[3], &ival));
			sys_verify(ival >= 0);
			hpbase_config.stop_work_ms = ival;
		}
		break;
	default:
		sys_verify(1 == 0);
		break;
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

const cmd_t cmd_hpbase = {"hpbase", cmd_hpbase_func, "hpbase cmds"};
DECLARE_SHELL_CMD(cmd_hpbase)

static int cmd_debug_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"debug idle [S]        forced to idle mode(default=10s, auto reboot)\n"
		"debug stop [S]        forced to stop mode(default=10s, auto_reboot)\n"
		"debug vbat            measure current battery voltage\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_IDLE, //forced hpbase to idle mode(duration = mS)
		CMD_STOP, //forced hpbase to stop mode(duration = mS)
		CMD_VBAT,
	};

	const char *cmd_list[] = {
		"idle", "stop",
		"vbat"
	};

	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
#if CONFIG_SYS_LOWPOWER == 1
	case CMD_IDLE:
		{
			int wait_s = 10;
			if(argc > 2) sys_verify(!xtoi(argv[2], &wait_s));
			sys_verify(wait_s > 0);
			//BSP_LED_SYS_N();
			//BSP_LED_ERR_N();
			hpbase_mode = HPBASE_MODE_IDLE;
			sys_halt(wait_s*1000);
			BSP_LED_ERR_Y();
			BSP_LED_SYS_Y();
			mdelay(100);
			sys_reset();
		}
		break;
	case CMD_STOP:
		{
			int wait_s = 10;
			if(argc > 2) sys_verify(!xtoi(argv[2], &wait_s));
			sys_verify(wait_s > 0);
			//BSP_LED_SYS_N();
			//BSP_LED_ERR_N();
			hpbase_mode = HPBASE_MODE_STOP;
			hpbase_stop_halt = 1;
			sys_halt(wait_s*1000);
			//BSP_LED_ERR_Y();
			//BSP_LED_SYS_Y();
			mdelay(100);
			sys_reset();
		}
		break;
#endif
	case CMD_VBAT:
		{
			int vbat = bsp_measure();
			printf("<%+d, vbat=%dmV\n", vbat, vbat);
		}
		return 0;
	default:
		sys_verify(1 == 0);
		break;
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

const cmd_t cmd_debug = {"debug", cmd_debug_func, "cmds for hw debug"};
DECLARE_SHELL_CMD(cmd_debug)
