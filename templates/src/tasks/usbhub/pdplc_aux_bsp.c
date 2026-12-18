/**
 *  2022-07-20 miaofng initial version
 */

#include <intrinsics.h>
#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "linux/hashtable.h"
#include "linux/jhash.h"
#include "ulp/74hct595.h"
#include "ulp/spi.h"
#include "ulp/can.h"
#include "ulp/nvm.h"
#include "ulp/os.h"
#include "shell/cmd.h"
#include "shell/shell.h"
#include "pdplc_aux.h"
#include "common/bitops.h"
#include "ulp/eeprom.h"
#include "ulp/i2c.h"

#include "ch32f20x_gpio.h"
#include "ch32f20x_exti.h"
#include "ch32f20x_misc.h"
#include "ch32f20x_can.h"

const can_bus_t *bsp_can = &can1;
static time_t bsp_protect_timer = 0;
static uint32_t bsp_protect_regv = 0;

GPIO_DECLARE(GPIO_PP0, PC14, LED_R)
GPIO_DECLARE(GPIO_PP0, PC15, LED_G)

GPIO_DECLARE(GPIO_AFPP, PA09, UART1_TX)
GPIO_DECLARE(GPIO_AFIN, PA10, UART1_RX)

GPIO_DECLARE(GPIO_AFPP, PB09, CAN_TX)
GPIO_DECLARE(GPIO_AFPP, PB08, CAN_RX)

GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PA00, X20, SM+) //used for cover sensor
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PA01, X21, SM-) //used for cover sensor
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PA02, X22, SBN) //start button
GPIO_DECLARE_INV_WITH_ALIAS(GPIO_IPU, PA03, X23, EMG) //emergency stop button

GPIO_DECLARE(GPIO_PP0, PB01, Y20)
GPIO_DECLARE(GPIO_PP0, PB02, Y21)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PB10, Y22, CM+) //for cover open/close
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PB11, Y23, CM-) //not used
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PB12, Y24, EXT_LR)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PB13, Y25, EXT_LG)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PB14, Y26, EXT_LY)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PB15, Y27, EXT_BP)

/*1111 1100 0000 0110*/
#define BSP_Y2X_MSK 0xFC06
#define BSP_Y2X_OFF() do {GPIOB->BCR = BSP_Y2X_MSK;} while(0)
GPIO_DECLARE(GPIO_QPU, PA05, CFB)

/*sequece must identify with the seq@enum*/
#define BSP_GPIO_CH_NR (sizeof(bsp_gpio_list)/sizeof(bsp_gpio_list[0]))
static const int bsp_gpio_list[] = {
	GPIO_HANDLE(X20),
	GPIO_HANDLE(X21),
	GPIO_HANDLE(X22),
	GPIO_HANDLE(X23),
	GPIO_NONE,
	GPIO_NONE,
	GPIO_NONE,
	GPIO_NONE,

	GPIO_HANDLE(Y20),
	GPIO_HANDLE(Y21),
	GPIO_HANDLE(Y22),
	GPIO_HANDLE(Y23),
	GPIO_HANDLE(Y24),
	GPIO_HANDLE(Y25),
	GPIO_HANDLE(Y26),
	GPIO_HANDLE(Y27),
};

int bsp_set_gpio(int idx, int yes)
{
	int hgpio, ecode = -1;
	sys_verify(CH_IS_AUX(idx));
	hgpio = bsp_gpio_list[idx - AUX_CH_START];
	sys_verify(hgpio != GPIO_NONE);
	gpio_set_h(hgpio, yes);

	ecode = 0;
error:
	return ecode;
}

int bsp_get_gpio(int idx)
{
	int yes = 0;
	int hgpio = bsp_gpio_list[idx - AUX_CH_START];
	if(hgpio != GPIO_NONE) {
		yes = gpio_get_h(hgpio);
	}
	return yes;
}

int bsp_get_gpio_all(void)
{
	int image = 0;
	for(int i = 0; i < BSP_GPIO_CH_NR; i ++) {
		int hgpio = bsp_gpio_list[i];
		if(hgpio != GPIO_NONE) {
			int yes = gpio_get_h(hgpio);
			image |= yes ? (1 << i) : 0;
		}
	}

	return image;
}

/*
void led_hwSetStatus(led_t led, led_status_t status)
{
	int yes = (status == LED_ON) ? 1 : 0;
	switch(led) {
	case LED_SYS:
		gpio_set_fast(LED_G, yes);
		break;
	case LED_ERR:
		gpio_set_fast(LED_R, yes);
		break;
	case LED_EXT_R:
		bsp_set_gpio(BSP_GPO_EXT_LR, yes);
		break;
	case LED_EXT_G:
		bsp_set_gpio(BSP_GPO_EXT_LG, yes);
		break;
	case LED_EXT_Y:
		bsp_set_gpio(BSP_GPO_EXT_LY, yes);
		break;
	default:
		break;
	}
}
*/

/*
static int bsp_CMx_release(void)
{
	bsp_set_gpio(BSP_GPO_CMp, 0);
	bsp_set_gpio(BSP_GPO_CMn, 0);
	return 0;
}

int bsp_on_set_CMp(int gpio, int yes)
{
	int ecode = GPIO_ECND;
	if(yes) {
		if(bsp_cmx_ms) {
			bsp_set_gpio(BSP_GPO_CMn, 0);
			sys_alarm(bsp_cmx_ms, bsp_CMx_release);
		}
	}

	ecode = 0;
error:
	return ecode;
}

int bsp_on_set_CMn(int gpio, int yes)
{
	int ecode = GPIO_ECND;
	if(yes) {
		if(bsp_cmx_ms) {
			bsp_set_gpio(BSP_GPO_CMp, 0);
			sys_alarm(bsp_cmx_ms, bsp_CMx_release);
		}
	}

	ecode = 0;
error:
	return ecode;
}
*/

int bsp_cfg_can(void)
{
	can_filter_t filter_list[] = {
		{.cid = CAN_CMD_PING, .msk = 0x700},
	};

	return bsp_can->filt(filter_list,
		sizeof(filter_list)/sizeof(filter_list[0])
	);
}

void bsp_init_can(void)
{
	can_cfg_t cfg = CAN_CFG_DEF;
	cfg.baud = CAN_BAUD;
	bsp_can->init(&cfg);
	bsp_cfg_can();
}

void bsp_init(void)
{
	GPIO_PinRemapConfig(GPIO_Remap1_CAN1, ENABLE);

	/*
	led_combine(
		(1 << LED_EXT_R) |
		(1 << LED_EXT_G) |
		(1 << LED_EXT_Y)
	);
	*/
	bsp_init_can();

	/*according to experiment, 50MHz has no obvious
	effect than 2MHz */
#if 0
	//RLY_NOEN(PA08) = 50MHZ
	GPIO_InitTypeDef iocfg;
	GPIO_StructInit(&iocfg);
	iocfg.GPIO_Pin   = GPIO_Pin_8;
	iocfg.GPIO_Mode  = GPIO_Mode_Out_PP;
	iocfg.GPIO_Speed = GPIO_Speed_50MHz;
	GPIO_Init(GPIOA, &iocfg);
	gpio_set_fast(RLY_NOEN, 0);
#endif

	//CFB, for overcurrent/short circuit protection
	NVIC_InitTypeDef NVIC_InitStructure = {0};
	NVIC_InitStructure.NVIC_IRQChannel = EXTI9_5_IRQn;
	NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = SYS_PRIORITY_TOP;
	NVIC_InitStructure.NVIC_IRQChannelSubPriority = SYS_PRIORITY_TOP;
	NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
	NVIC_Init(&NVIC_InitStructure);
}

void bsp_update(void)
{
	//uln2803 restart
	if(bsp_protect_timer && (time_left(bsp_protect_timer) < 0)) {
		bsp_protect_timer = 0;
		GPIOB->BSHR = bsp_protect_regv & BSP_Y2X_MSK;
	}
}

//for over-current/short circuit protection
void EXTI9_5_IRQHandler(void)
{
	//disable uln2803 out
	bsp_protect_regv = GPIOB->OUTDR;
	BSP_Y2X_OFF();
	bsp_protect_timer = time_get(ULN2803_PROTECT_MS);
	EXTI_ClearITPendingBit(EXTI_Line5);
}
