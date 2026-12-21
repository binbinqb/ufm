/**
 *  \file test.c
 *  \brief Brief description
 */

#include <intrinsics.h>
#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "linux/hashtable.h"
#include "linux/jhash.h"
#include "ulp/mbi5025.h"
#include "ulp/can.h"
#include "ulp/nvm.h"
#include "ulp/os.h"
#include "ulp/adc.h"
#include "pt.h"

#if CONFIG_LIB_SHELL == 1
#include "shell/cmd.h"
#include "shell/shell.h"
#endif

#ifndef CONFIG_DRIVER_CONSOLE
#define printf(...)
#endif

#if CONFIG_FLASH_NVM == 1
static int test_xx __nvm = 1;
#endif

//GPIO_DECLARE(GPIO_PP0, PD05, LED_G)
//GPIO_DECLARE(GPIO_PP0, PA05, LED_G)

#if CONFIG_CPU_HC32F460 == 1
GPIO_DECLARE(GPIO_PP0, PB14, LED_G)
//GPIO_DECLARE(GPIO_PP0, PB03, LED_G)
//GPIO_DECLARE(GPIO_PP0, PA15, LED_R)
GPIO_DECLARE_AF32(GPIO_AFPP, PA09, UART1_TXD)
GPIO_DECLARE_AF33(GPIO_AFIN, PA10, UART1_RXD)

#if CONFIG_DRIVER_CAN1 == 1
GPIO_DECLARE_AF51(GPIO_AFIN, PB08, CAN_RX)
GPIO_DECLARE_AF50(GPIO_AFPP, PB09, CAN_TX)
#endif

#if CONFIG_DRIVER_MBI5025 == 1
//SPI1
GPIO_DECLARE_AF43(GPIO_AFPP, PA05, MBI_SCLK)
GPIO_DECLARE_AF41(GPIO_AFIN, PA06, MBI_MISO)
GPIO_DECLARE_AF40(GPIO_AFPP, PA07, MBI_MOSI)

//MBI5024
GPIO_DECLARE(GPIO_PP0, PA04, MBI_LE)
GPIO_DECLARE(GPIO_PP1, PB00, MBI_OE)
#endif
#endif

#if CONFIG_STM32G071xx == 1
GPIO_DECLARE(GPIO_PP0, PA05, LED_G)
GPIO_DECLARE(GPIO_PP0, DUMMY, LED_R)
GPIO_DECLARE_AF1(GPIO_AFPP, PA02, UART2_TX)
GPIO_DECLARE_AF1(GPIO_AFIN, PA03, UART2_RX)
GPIO_DECLARE_AF1(GPIO_AFPP, PA09, UART1_TX)
GPIO_DECLARE_AF1(GPIO_AFIN, PA10, UART1_RX)
#endif

#if CONFIG_STM32G030xx == 1
GPIO_DECLARE(GPIO_PP0, PB00, LED_G)
GPIO_DECLARE(GPIO_PP0, DUMMY0, LED_R)
GPIO_DECLARE_AF0(GPIO_AFPP, PB06, UART1_TX)
GPIO_DECLARE_AF0(GPIO_AFIN, PB07, UART1_RX)
#endif

#if CONFIG_CPU_N32G032X == 1
GPIO_DECLARE_INV(GPIO_PP0, PA04, LED_G)
GPIO_DECLARE(GPIO_PP0, DUMMY0, LED_R)
GPIO_DECLARE_AF4(GPIO_AFPP, PA09, UART1_TX)
GPIO_DECLARE_AF4(GPIO_AFIN, PA10, UART1_RX)

const adc_t *bsp_adc = &adc0;

static const adc_ch_t bsp_adc_ch_list[] = {
	{.ainx = AIN_TS,    .gain =  1.0, .name = "TS"},
	{.ainx = AIN_1V2,   .gain =  1.0, .name = "VREF_1V20"},
	{.ainx = AIN_VREFP, .gain =  1.0, .name = "VREFP"},
};

static adc_cfg_t bsp_adc_cfg = {
	.vref = 3.300,
	.ibuf = 0,
	.gain = 1,
	.nr_of_ch = sizeof(bsp_adc_ch_list) / sizeof(bsp_adc_ch_list[0]),
	.ch_list = bsp_adc_ch_list,
};
#endif

#if CONFIG_CPU_STM32F10X == 1
GPIO_DECLARE(GPIO_AFPP, PA02, UART2_TX)
GPIO_DECLARE(GPIO_AFIN, PA03, UART2_RX)
#endif

#if CONFIG_CPU_CH579 == 1
#include "CH57x_gpio.h"
GPIO_DECLARE(GPIO_PP0, PB00, LED_G)
GPIO_DECLARE(GPIO_IPU, PA08, UART1_RX)
GPIO_DECLARE(GPIO_PP1, PA09, UART1_TX)
GPIO_DECLARE(GPIO_IPU, PA15, UART0_RX)
GPIO_DECLARE(GPIO_PP1, PA14, UART0_TX)
#endif

#if CONFIG_CPU_CH32F20X == 1
GPIO_DECLARE(GPIO_PP0, PB04, LED_G)
GPIO_DECLARE(GPIO_PP0, PA15, LED_R)
GPIO_DECLARE_AF1(GPIO_AFPP, PA09, UART1_TX)
GPIO_DECLARE_AF1(GPIO_AFIN, PA10, UART1_RX)
#endif

DECLARE_HASHTABLE(timers, 3);

typedef struct {
	int ms;
	struct hlist_node list;
} timer_t;

void test_init(void)
{
#if CONFIG_CPU_CH579 == 1
	GPIOPinRemap(ENABLE, RB_PIN_UART0);
	console_t *console = console_register_uart(&uart0, "UART0");
#if CONFIG_LIB_SHELL == 1
	shell_register(console, CONFIG_SHELL_LEN_CMD_MAX, CONFIG_SHELL_LEN_HIS_MAX);
#endif
#endif

#if CONFIG_DRIVER_CAN1 == 1 && CONFIG_LIB_SHELL == 1 && CONFIG_CAN_CMD == 1
	can_cmd = &can1;
#endif

#if CONFIG_DRIVER_MBI5025 == 1
	static const mbi5025_t mbi = {
		.spi = &spi1,
		.gpio_le = GPIO_HANDLE(MBI_LE),
		.gpio_oe = GPIO_HANDLE(MBI_OE),
	};
	mbi5025_debug = &mbi;
	mbi5025_init(mbi5025_debug);
	spi1.ioctl(SPI_IOCTL_SPEED, 1000*1000*10);
#endif

#if CONFIG_LIB_SHELL == 1 && CONFIG_ADC_CMD == 1
	adc_cmd = bsp_adc;
	bsp_adc->init(&bsp_adc_cfg);
#endif

	hash_init(timers);
	timer_t t0 = {.ms = 10};
	timer_t t1 = {.ms = 20};
	hash_add(timers, &t0.list, ((int)&t0));
	//hash_add(timers, &t0.list, ((int)&t0));
	hash_add(timers, &t1.list, ((int)&t1));

	struct hlist_node *pos = NULL;
	//hash_for_each(timers, pos) {
	for (int (bkt) = 0; (pos == NULL) && ((bkt) < HASH_SIZE(timers)); (bkt) ++) {
		hlist_for_each(pos, &timers[bkt]) {
			timer_t *timer = hlist_entry(pos, timer_t, list);
			printf("test: bkt=%d => ms=%d\n", bkt, timer->ms);
		}
	}

	hash_for_each_possible(timers, pos, &t0.list) {
		timer_t *timer = hlist_entry(pos, timer_t, list);
		printf("test: ms = %d\n", timer->ms);
	}
}

#if CONFIG_WITH_RTOS == 1
void thread_demo(void *args)
{
	while(1) {
		gpio_set_fast(LED_R, 1);
		os_sleep(1000);
		gpio_set_fast(LED_R, 0);
		os_sleep(1000);
	}
}
#endif

void thread_main(void *args)
{
#if CONFIG_WITH_RTOS == 1
	os_thread_new(
		"demo",
		thread_demo,
		NULL,
		512,
		3
	);
#endif

	test_init();
	while(1) {
		sys_update();
	}
}

#if CONFIG_WITH_RTOS == 1
#else
int main(void)
{
	sys_init();
	__enable_interrupt();
	thread_main(NULL);
}
#endif


static struct pt pt_led;
static time_t led_timer;
static int i, ecode = 5;

static int protothread_led(struct pt *pt)
{
	PT_BEGIN(pt);
	while(1) {
		led_n(LED_G);
		led_timer = time_get(2000);
		PT_WAIT_UNTIL(pt, time_left(led_timer) < 0);
		for(i = 0; i < ecode; i ++) {
			led_y(LED_G);
			led_timer = time_get(100);
			PT_WAIT_UNTIL(pt, time_left(led_timer) < 0);
			led_n(LED_G);
			led_timer = time_get(100);
			PT_WAIT_UNTIL(pt, time_left(led_timer) < 0);
		}
	}
	PT_END(pt);
}

int on_led_update(void)
{
	protothread_led(&pt_led);
	return 100;
}

#if CONFIG_LIB_SHELL == 1
static int cmd_test_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"test nvm [xx]     get/set xx\n"
		"test ptd          run protothread@led\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_NVM,
		CMD_PTD,
	};

	const char *cmd_list[] = {"nvm", "ptd"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
#if CONFIG_FLASH_NVM == 1
	case CMD_NVM:
		if(argc > 2) {
			sys_verify(!xtoi(argv[2], &test_xx));
		}
		printf("xx = %d\n", test_xx);
		return 0;
#endif
	case CMD_PTD:
		{
			PT_INIT(&pt_led);
			sys_alarm(100, on_led_update);
		}
		break;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_test = {"test", cmd_test_func, "test cmd i/f"};
DECLARE_SHELL_CMD(cmd_test)
#endif
