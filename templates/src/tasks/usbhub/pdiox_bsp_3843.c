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
#include "pdiox.h"
#include "common/bitops.h"
#include "ulp/eeprom.h"
#include "ulp/i2c.h"

#include "ch32f20x_gpio.h"
#include "ch32f20x_exti.h"
#include "ch32f20x_misc.h"
#include "ch32f20x_can.h"

const can_bus_t *bsp_can = &can1;
static time_t bsp_timer_protect = 0;
static hc595_t bsp_hc595;
static uint8_t bsp_hc595_image[2];
uint32_t bsp_pressed = 0;

static int bsp_on_set_CA (int gpio, int yes);
static int bsp_on_set_CP(int gpio, int yes);

//sys
GPIO_DECLARE(GPIO_PP0, PB02, LED_G)
GPIO_DECLARE(GPIO_AFPP, PA09, UART1_TX)
GPIO_DECLARE(GPIO_IPU, PA10, UART1_RX)
GPIO_DECLARE_WITH_ALIAS(GPIO_AFOD, PA07, IOX_MOSI, EEP_SCL)
GPIO_DECLARE_WITH_ALIAS(GPIO_AFOD, PA05, IOX_SCLK, EEP_SDA)
GPIO_DECLARE(GPIO_AFPP, PB09, CAN_TX)
GPIO_DECLARE(GPIO_AFPP, PB08, CAN_RX)

//gpo ctrl
GPIO_DECLARE(GPIO_QPU, PB06, CFB) //!!!
GPIO_DECLARE(GPIO_AFPP, PB13, RLY_SCLK)
GPIO_DECLARE(GPIO_AFPP, PB15, RLY_MOSI)
GPIO_DECLARE(GPIO_PP0, PB11, RLY_NRST)
GPIO_DECLARE(GPIO_PP0, PB12, RLY_CSEL)
GPIO_DECLARE(GPIO_PP1, PB14, RLY_NOEN)

//for fast oe process(3uS@gpio_fast->280nS)
#define ULN2803_DISABLE() do {GPIOB->BSHR = GPIO_Pin_14;} while(0)

//virtual gpio
GPIO_DECLARE(GPIO_PP0, DUMMY0, LED_R)
//GPIO_DECLARE_WITH_CB(GPIO_PP0, DUMMY3, FORCE_NG, bcm_on_set_FORCE_NG)
#if WITH_EEPROM == 1
GPIO_DECLARE_WITH_CB(GPIO_PP0, DUMMY2, PCNT_CLR, bsp_on_set_PCNT_CLR)
#endif

//Y00-07
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, HC595#0:Q0, Y00, CC)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, HC595#0:Q1, Y01, CR)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, HC595#0:Q2, Y02, CF)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, HC595#0:Q3, Y03, CB)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, HC595#0:Q4, Y04, CA)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, HC595#0:Q5, Y05, CX) //CT
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, HC595#0:Q6, Y06, CY) //CV
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, HC595#0:Q7, Y07, CZ)

//Y10-17
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, HC595#1:Q0, Y10, RL)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, HC595#1:Q1, Y11, GL)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, HC595#1:Q2, Y12, YL)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, HC595#1:Q3, Y13, RBL)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, HC595#1:Q4, Y14, TRL)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, HC595#1:Q5, Y15, TGL)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, HC595#1:Q6, Y16, TYL)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, HC595#1:Q7, Y17, TBP)

//X00-07
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PC13, X00, UE)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PC14, X01, SZ+) //EMG
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PC15, X02, SC+)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PA00, X03, SC-)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PA01, X04, SR+)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PA02, X05, SR-)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PA03, X06, SF+)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PB00, X07, SF-)

//X10-17
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PB01, X10, SB+)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PB10, X11, SB-)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PB07, X12, SA+)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PB05, X13, SA-)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PB04, X14, SX+) //ST+
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PB03, X15, SX-) //ST-
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PA15, X16, SY+) //SBL
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PA08, X17, SY-) //SBR

/*sequece must identify with the seq@enum*/
#define BSP_GPIO_CH_NR (sizeof(bsp_gpio_list)/sizeof(bsp_gpio_list[0]))
static const int bsp_gpio_list[] = {
	/*0-7*/
	GPIO_HANDLE(X00),
	GPIO_HANDLE(X01),
	GPIO_HANDLE(X02),
	GPIO_HANDLE(X03),
	GPIO_HANDLE(X04),
	GPIO_HANDLE(X05),
	GPIO_HANDLE(X06),
	GPIO_HANDLE(X07),

	/*8-15*/
	GPIO_HANDLE(X10),
	GPIO_HANDLE(X11),
	GPIO_HANDLE(X12),
	GPIO_HANDLE(X13),
	GPIO_HANDLE(X14),
	GPIO_HANDLE(X15),
	GPIO_HANDLE(X16),
	GPIO_HANDLE(X17),

	/*16-23*/
	GPIO_HANDLE(Y00),
	GPIO_HANDLE(Y01),
	GPIO_HANDLE(Y02),
	GPIO_HANDLE(Y03),
	GPIO_HANDLE(Y04),
	GPIO_HANDLE(Y05),
	GPIO_HANDLE(Y06),
	GPIO_HANDLE(Y07),

	/*24-32*/
	GPIO_HANDLE(Y10),
	GPIO_HANDLE(Y11),
	GPIO_HANDLE(Y12),
	GPIO_HANDLE(Y13),
	GPIO_HANDLE(Y14),
	GPIO_HANDLE(Y15),
	GPIO_HANDLE(Y16),
	GPIO_HANDLE(Y17),
};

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

int bsp_get_gpio(int idx)
{
	int yes = 0;
	int hgpio = bsp_gpio_list[idx];
	if(hgpio != GPIO_NONE) {
		yes = gpio_get_h(hgpio);
	}
	return yes;
}

int bsp_set_gpio(int idx, int yes)
{
	int hgpio, ecode = -1;
	hgpio = bsp_gpio_list[idx];
	sys_verify(hgpio != GPIO_NONE);
	gpio_set_h(hgpio, yes);

	ecode = 0;
error:
	return ecode;
}

void __sys_init(void)
{
	bsp_hc595.spi = &spi2;
	bsp_hc595.gpio_stcp = GPIO_HANDLE(RLY_CSEL);
	bsp_hc595.gpio_noen = GPIO_HANDLE(RLY_NOEN);
	bsp_hc595.gpio_nrst = GPIO_HANDLE(RLY_NRST);
	gpio_hc595_init(&bsp_hc595, &bsp_hc595_image, sizeof(bsp_hc595_image));
}

int bsp_cfg_can(void)
{
	can_filter_t filter_list[] = {
		{.cid = CAN_CMD_PING, .msk = 0x700},
	};

	return bsp_can->filt(filter_list,
		sizeof(filter_list)/sizeof(filter_list[0])
	);
}

int bsp_init_can(void)
{
	can_cfg_t cfg = CAN_CFG_DEF;
	cfg.baud = CAN_BAUD;
	bsp_can->init(&cfg);
	bsp_cfg_can();
}

void bsp_init(void)
{
	GPIO_PinRemapConfig(GPIO_Remap1_CAN1, ENABLE);
	hc595_out_enable(&bsp_hc595, 1);
	bsp_init_can();

	//CFB, for overcurrent/short circuit protection
	NVIC_InitTypeDef NVIC_InitStructure = {0};
	NVIC_InitStructure.NVIC_IRQChannel = EXTI15_10_IRQn;
	NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = SYS_PRIORITY_TOP;
	NVIC_InitStructure.NVIC_IRQChannelSubPriority = SYS_PRIORITY_TOP;
	NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
	NVIC_Init(&NVIC_InitStructure);
}

void bsp_update(void)
{
	//hc595/uln2803 restart
	if(bsp_timer_protect && (time_left(bsp_timer_protect) < 0)) {
		bsp_timer_protect = 0;
		gpio_set_fast(RLY_NOEN, 0);
	}

	//for failsafe purpose(note: stm32 EXTI is edge trig not lvl)
	if(gpio_get_fast(CFB) == 0) {
		gpio_set_fast(RLY_NOEN, 1); //disable uln2803 out
		bsp_timer_protect = time_get(ULN2803_PROTECT_MS);
	}
}

//for over-current/short circuit protection
void EXTI9_5_IRQHandler(void)
{
	//disable uln2803 out
	ULN2803_DISABLE();
	//gpio_set_fast(RLY_NOEN, 1);

	//if( EXTI_GetITStatus(EXTI_Line11) != RESET ) {
		bsp_timer_protect = time_get(ULN2803_PROTECT_MS);
		EXTI_ClearITPendingBit(EXTI_Line6);
	//}
}
