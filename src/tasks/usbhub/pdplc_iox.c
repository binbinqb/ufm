/**
 *  virtual gpio driver to compatible with old cmplc card
 *  2023-03-11 miaofng initial version
 *
 */

#include <intrinsics.h>
#include "ulp/sys.h"
#include "ulp/led.h"
#include "ulp/can.h"
#include "ulp/nvm.h"
#include "ulp/os.h"
#include "shell/cmd.h"
#include "shell/shell.h"
#include "common/bitops.h"
#include "ulp/gpio.h"
#include "pdplc.h"

#include "ch32f20x.h"
#include "ch32f20x_gpio.h"

static pdiox_imag_t pdiox_imag;

GPIO_DECLARE(GPIO_PP0, PC14, LED_R)
GPIO_DECLARE(GPIO_PP0, PC15, LED_G)

GPIO_DECLARE(GPIO_AFPP, PD01, CAN_TX)
GPIO_DECLARE(GPIO_AFIN, PD00, CAN_RX)

//input @cmiox
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY00, X00, UE)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY01, X01, SZ+) //EMG
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY02, X02, SC+)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY03, X03, SC-)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY04, X04, SR+)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY05, X05, SR-)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY06, X06, SF+)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY07, X07, SF-)

GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY08, X10, SB+)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY09, X11, SB-)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY10, X12, SA+)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY11, X13, SA-)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY12, X14, SX+) //ST+
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY13, X15, SX-) //ST-
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY14, X16, SY+) //SBL
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY15, X17, SY-) //SBR

//output @cmiox
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY16, Y00, CC)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY17, Y01, CR)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY18, Y02, CF)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY19, Y03, CB)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY20, Y04, CA)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY21, Y05, CX) //CT
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY22, Y06, CY) //CV
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY23, Y07, CZ)

GPIO_DECLARE(GPIO_PP0, DUMMY24, Y10) //RL
GPIO_DECLARE(GPIO_PP0, DUMMY25, Y11) //GL
GPIO_DECLARE(GPIO_PP0, DUMMY26, Y12) //YL
GPIO_DECLARE(GPIO_PP0, DUMMY27, Y13) //RBL for reset button
GPIO_DECLARE(GPIO_PP0, DUMMY28, Y14) //TRL
GPIO_DECLARE(GPIO_PP0, DUMMY29, Y15) //TGL
GPIO_DECLARE(GPIO_PP0, DUMMY30, Y16) //TYL
GPIO_DECLARE(GPIO_PP0, DUMMY31, Y17) //TBP

//input @pdlc aux mcu
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY32, X20, SM+)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY33, X21, SM-)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY34, X22, SBN) //start button
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY35, X23, EMG)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY36, X24, NA)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY37, X25, NA)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY38, X26, NA)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY39, X27, NA)

//output @pdplc aux mcu
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY40, Y20, --)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY41, Y21, --)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY42, Y22, CM+)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY43, Y23, CM-)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY44, Y24, EXT_LR)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY45, Y25, EXT_LG)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY46, Y26, EXT_LY)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY47, Y27, EXT_BP)

GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY48, Y30, PCLR)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY49, Y31, CCLR)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY50, Y32, FCNG)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, DUMMY51, Y33, FCOK)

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
		gpio_set_fast(Y24, yes); //EXT_LR
		break;
	case LED_EXT_G:
		gpio_set_fast(Y25, yes); //EXT_LG
		break;
	case LED_EXT_Y:
		gpio_set_fast(Y26, yes); //EXT_LY
		break;
	default:
		break;
	}
}

int pdiox_on_init(void)
{
	/*cold start? wait for WRB2405 power-up(which supplies
	ca-3722hs & cos1042t/3) or can_init() fails, then system
	will deadloop at can_send(). according to experiment, delay
	100mS still not works */
	#define RCC_PORRSTF (1 << 27)
	#define RCC_RMVF (1 << 24)
	if(RCC->RSTSCKR & RCC_PORRSTF) {
		RCC->RSTSCKR |= RCC_RMVF;
		mdelay(5000);
	}

	GPIO_PinRemapConfig(GPIO_Remap2_CAN1, ENABLE);
	can_cfg_t cfg = CAN_CFG_DEF;
	cfg.baud = CAN_BAUD;
	bsp_can->init(&cfg);
	bsp_cfg_can();
}

void __sys_init(void)
{
	static gpio_dummy_t pdiox_dummy = {
		.init = pdiox_on_init,
		.set  = pdiox_on_set,
		.get  = NULL,
	};
	gpio_dummy_init(&pdiox_dummy, &pdiox_imag, sizeof(pdiox_imag));
}

int pdiox_on_rpt_aux(const can_msg_t *msg)
{
	const can_ack_gpio_t *rpt = (const can_ack_gpio_t *)msg->data;
	memcpy(pdiox_imag.aux, &rpt->gpio, sizeof(pdiox_imag.aux));
	return 0;
}

int pdiox_on_rpt_iox(const can_msg_t *msg)
{
	const can_ack_gpio_t *rpt = (const can_ack_gpio_t *)msg->data;
	memcpy(pdiox_imag.iox, &rpt->gpio, sizeof(pdiox_imag.iox));
	return 0;
}
