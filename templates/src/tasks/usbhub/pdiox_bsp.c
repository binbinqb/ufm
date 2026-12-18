/**
 *  2022-07-20 miaofng initial version
 */

#include <intrinsics.h>
#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "linux/hashtable.h"
#include "linux/jhash.h"
#include "ulp/pca955x.h"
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

#define WITH_PCA_IRQ 0
const i2c_bus_t *bsp_i2c_pca = &i2c2;
const can_bus_t *bsp_can = &can1;
static time_t bsp_timer_protect = 0;
static hc595_t bsp_hc595;
static uint8_t bsp_hc595_image[2];
uint32_t bsp_pressed = 0;

static int bsp_on_set_CA (int gpio, int yes);
static int bsp_on_set_CP(int gpio, int yes);

//sys
GPIO_DECLARE(GPIO_PP0, PC14, LED_R)
GPIO_DECLARE(GPIO_PP0, PC15, LED_G)

GPIO_DECLARE(GPIO_AFPP, PA09, UART1_TX)
GPIO_DECLARE(GPIO_IPU, PA10, UART1_RX)

GPIO_DECLARE_WITH_ALIAS(GPIO_AFOD, PB10, I2C2_SCL, PCA_SCL)
GPIO_DECLARE_WITH_ALIAS(GPIO_AFOD, PB11, I2C2_SDA, PCA_SDA)
GPIO_DECLARE(GPIO_AFPP, PA12, CAN_TX)
GPIO_DECLARE(GPIO_AFPP, PA11, CAN_RX)

//gpo ctrl
#if CONFIG_BOARD_ERP == 3931
static int gpio_IOX_OEN_on_set(int gpio, int yes) {
	if(yes) mdelay(100); //B0505S about 70mS
	return 0;
}

GPIO_DECLARE_WITH_CB(GPIO_PP1, PE13, IOX_OEN, gpio_IOX_OEN_on_set)
#endif

#if WITH_PCA_IRQ == 1
GPIO_DECLARE_WITH_ALIAS(GPIO_QPU, PE15, EXTI15, PIO_IRQ#) //!!!
#else
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PE15, EXTI15, PIO_IRQ#)
#endif

/*
GPIO_DECLARE(GPIO_AFPP, PB13, RLY_SCLK)
GPIO_DECLARE(GPIO_AFPP, PB15, RLY_MOSI)
GPIO_DECLARE(GPIO_PP0, PB11, RLY_NRST)
GPIO_DECLARE(GPIO_PP0, PB12, RLY_CSEL)
GPIO_DECLARE(GPIO_PP1, PB14, RLY_NOEN)
*/

//Y00-07
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P07, Y00, CC)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P06, Y01, CR)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P05, Y02, CF)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P04, Y03, CB)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P03, Y04, CA)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P02, Y05, CX) //CT
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P01, Y06, CY) //CV
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P00, Y07, CZ)

//Y10-17
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P17, Y10, RL)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P16, Y11, GL)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P15, Y12, YL)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P14, Y13, RBL)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P13, Y14, TRL)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P12, Y15, TGL)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P11, Y16, TYL)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P10, Y17, TBP)

//X00-07
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P00, X00, UE)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P01, X01, SZ+) //EMG
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P02, X02, SC+)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P03, X03, SC-)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P04, X04, SR+)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P05, X05, SR-)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P06, X06, SF+)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P07, X07, SF-)

//X10-17
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P10, X10, SB+)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P11, X11, SB-)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P12, X12, SA+)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P13, X13, SA-)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P14, X14, SX+) //ST+
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P15, X15, SX-) //ST-
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P16, X16, SY+) //SBL
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P17, X17, SY-) //SBR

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
		int yes = bsp_get_gpio(i);
		image |= yes ? (1 << i) : 0;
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
	gpio_pca9555_init(bsp_i2c_pca);
	/*
	bsp_hc595.spi = &spi2;
	bsp_hc595.gpio_stcp = GPIO_HANDLE(RLY_CSEL);
	bsp_hc595.gpio_noen = GPIO_HANDLE(RLY_NOEN);
	bsp_hc595.gpio_nrst = GPIO_HANDLE(RLY_NRST);
	gpio_hc595_init(&bsp_hc595, &bsp_hc595_image, sizeof(bsp_hc595_image));
	*/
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

static void bsp_pca_on_gpi_status_change(void);
int bsp_init_can(void)
{
	can_cfg_t cfg = CAN_CFG_DEF;
	cfg.baud = CAN_BAUD;
	bsp_can->init(&cfg);
	can_cmd = bsp_can;
	bsp_cfg_can();
	return 0;
}

void bsp_init(void)
{
	//GPIO_PinRemapConfig(GPIO_Remap1_CAN1, ENABLE);
	//hc595_out_enable(&bsp_hc595, 1);
	bsp_init_can();

#if WITH_PCA_IRQ == 1
	NVIC_InitTypeDef NVIC_InitStructure = {0};
	NVIC_InitStructure.NVIC_IRQChannel = EXTI15_10_IRQn;
	NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = SYS_PRIORITY_DEF;
	NVIC_InitStructure.NVIC_IRQChannelSubPriority = SYS_PRIORITY_DEF;
	NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
	NVIC_Init(&NVIC_InitStructure);
#endif
}

void bsp_update(void)
{
	bsp_pca_on_gpi_status_change();
}

static void bsp_pca_on_gpi_status_change(void)
{
	int yes = !gpio_get_fast(EXTI15);
	if(yes) {
		gpio_pca9555_on_update();
		iox_report_status();
	}
	return 0;
}

#if WITH_PCA_IRQ == 1
//for over-current/short circuit protection
void EXTI15_10_IRQHandler(void)
{
	EXTI_ClearITPendingBit(EXTI_Line15);
	sys_alarm(0, bsp_pca_on_gpi_status_change);
}
#endif