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
#include "../hvt.h"
#include "hvplc.h"
#include "common/bitops.h"
#include "ulp/eeprom.h"
#include "ulp/i2c.h"

#include "ch32f20x_gpio.h"
#include "ch32f20x_exti.h"
#include "ch32f20x_misc.h"
#include "ch32f20x_can.h"

#if defined(__CC_ARM)
#pragma diag_suppress 1296 /*suppress warning: extended constant initialiser ..*/
#endif

#define WITH_PCA_IRQ 0

/*ul2803 short circuit protection time*/
#define BSP_SCP_MS 100

#if WITH_EEPROM == 1
bsp_eedat_t bsp_eedat;
#endif

const i2c_bus_t *bsp_i2c = &i2c2;
const can_bus_t *bsp_can = &can1;

static int bsp_on_set_CP(int gpio, int yes);
static int bsp_on_set_PCNT_CLR(int gpio, int yes);
static int bsp_on_set_FORCE_NG(int gpio, int yes);

//sys
GPIO_DECLARE(GPIO_PP0, PC14, LED_R)
GPIO_DECLARE(GPIO_PP0, PC15, LED_G)

GPIO_DECLARE(GPIO_AFPP, PA09, UART1_TX)
GPIO_DECLARE(GPIO_IPU , PA10, UART1_RX)

GPIO_DECLARE_WITH_ALIAS(GPIO_AFOD, PB10, I2C2_SCL, PIO_SCL)
GPIO_DECLARE_WITH_ALIAS(GPIO_AFOD, PB11, I2C2_SDA, PIO_SDA)

GPIO_DECLARE(GPIO_AFPP, PA12, CAN1_TX)
GPIO_DECLARE(GPIO_AFIN, PA11, CAN1_RX)

//gpio ctrl
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PE13, PIO_OEN, PIO_NRST)
#if WITH_PCA_IRQ == 1
GPIO_DECLARE_WITH_ALIAS(GPIO_QPU, PE15, EXTI15, PIO_IRQ#) //!!!
#else
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PE15, EXTI15, PIO_IRQ#)
#endif

//Y00-07
GPIO_DECLARE_EX(GPIO_PP0, PCA9555#1:P07, Y00, CP, bsp_on_set_CP)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P06, Y01, --)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P05, Y02, --)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P04, Y03, --)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P03, Y04, --)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P02, Y05, --)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P01, Y06, --)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P00, Y07, LCY)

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
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P01, X01, EMG)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P02, X02, --)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P03, X03, --)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P04, X04, --)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P05, X05, --)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P06, X06, --)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P07, X07, --)

//X10-17
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P10, X10, --)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P11, X11, --)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P12, X12, --)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P13, X13, --)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P14, X14, LC)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P15, X15, RB)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P16, X16, SBL)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P17, X17, SBR)

//virtual gpio
GPIO_DECLARE_WITH_CB(GPIO_PP0, DUMMY2, PCNT_CLR, bsp_on_set_PCNT_CLR)
GPIO_DECLARE_WITH_CB(GPIO_PP0, DUMMY3, FORCE_NG, bsp_on_set_FORCE_NG)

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

	//test pass/fail/busy led
	case LED_EXT_R:
		bsp_gpio_set(BSP_GPO_RL, yes);
		break;
	case LED_EXT_G:
		bsp_gpio_set(BSP_GPO_GL, yes);
		break;
	case LED_EXT_Y:
		bsp_gpio_set(BSP_GPO_YL, yes);
		break;

	//tower led & beeper
	case LED_EXT_TR:
		bsp_gpio_set(BSP_GPO_TRL, yes);
		break;
	case LED_EXT_TG:
		bsp_gpio_set(BSP_GPO_TGL, yes);
		break;
	case LED_EXT_TY:
		bsp_gpio_set(BSP_GPO_TYL, yes);
		break;

	case LED_BP_CH0:
		plc_status.beep_ch0 = yes;
		break;
	case LED_BP_CH1:
		plc_status.beep_ch1 = yes;
		break;

	default:
		break;
	}
}

static int bsp_on_set_PCNT_CLR(int gpio, int yes)
{
#if WITH_EEPROM == 1
	if(yes) {
		bsp_eedat.pressed = 0;
		eeprom_write(BSP_EEDAT_ADDR, &bsp_eedat, sizeof(bsp_eedat));
	}
#endif
	return GPIO_OVER;
}

static int bsp_on_set_FORCE_NG(int gpio, int yes)
{
	if(yes) {
		plc_status.test_ng  = 1;
		plc_status.test_end = 1;
	}
	return GPIO_OVER;
}

int bsp_on_set_CP(int gpio, int yes)
{
#if WITH_EEPROM == 1
	if(yes) {
		bsp_eedat.pressed += 1;
		eeprom_write(BSP_EEDAT_ADDR, &bsp_eedat, sizeof(bsp_eedat));
	}
#endif
	return 0;
}

#define BSP_GPIO_CH_NR (sizeof(bsp_gpio_list)/sizeof(bsp_gpio_list[0]))
static const int bsp_gpio_list[] = {
	GPIO_HANDLE(Y00),
	GPIO_HANDLE(Y01),
	GPIO_HANDLE(Y02),
	GPIO_HANDLE(Y03),
	GPIO_HANDLE(Y04),
	GPIO_HANDLE(Y05),
	GPIO_HANDLE(Y06),
	GPIO_HANDLE(Y07),

	GPIO_HANDLE(Y10),
	GPIO_HANDLE(Y11),
	GPIO_HANDLE(Y12),
	GPIO_HANDLE(Y13),
	GPIO_HANDLE(Y14),
	GPIO_HANDLE(Y15),
	GPIO_HANDLE(Y16),
	GPIO_HANDLE(Y17),

	GPIO_HANDLE(X00),
	GPIO_HANDLE(X01),
	GPIO_HANDLE(X02),
	GPIO_HANDLE(X03),
	GPIO_HANDLE(X04),
	GPIO_HANDLE(X05),
	GPIO_HANDLE(X06),
	GPIO_HANDLE(X07),

	GPIO_HANDLE(X10),
	GPIO_HANDLE(X11),
	GPIO_HANDLE(X12),
	GPIO_HANDLE(X13),
	GPIO_HANDLE(X14),
	GPIO_HANDLE(X15),
	GPIO_HANDLE(X16),
	GPIO_HANDLE(X17),

	GPIO_HANDLE(PCNT_CLR),
	GPIO_HANDLE(FORCE_NG),
};

int bsp_gpio_get_all(void)
{
	int image = 0;
	int nr_of_ch = BSP_GPIO_CH_NR;
	nr_of_ch = (nr_of_ch > 32) ? 32 : nr_of_ch;
	for(int i = 0; i < nr_of_ch; i ++) {
		int yes = bsp_gpio_get(i);
		image |= yes ? (1 << i) : 0;
	}

	return image;
}

int bsp_gpio_get(int idx)
{
	int yes = 0;
	int hgpio = bsp_gpio_list[idx];
	if(hgpio != GPIO_NONE) {
		yes = gpio_get_h(hgpio);
	}
	return yes;
}

int bsp_gpio_set(int idx, int yes)
{
	int hgpio, ecode = -1;
	sys_verify(idx < BSP_GPIO_CH_NR);
	hgpio = bsp_gpio_list[idx];
	sys_verify(hgpio != GPIO_NONE);
	gpio_set_h(hgpio, yes);

	ecode = 0;
error:
	return ecode;
}

void __sys_init(void)
{
	gpio_pca9555_init(bsp_i2c);
}

void bsp_init(void)
{
	//GPIO_PinRemapConfig(GPIO_Remap1_CAN1, ENABLE);
	//hc595_out_enable(&bsp_hc595, 1);
	gpio_set_fast(PIO_OEN, 1);
	gpio_pca9555_on_update();

#if WITH_EEPROM == 1
	//eeprom
	eeprom_i2c  = bsp_i2c;
	eeprom_chip = EEPROM_CHIP_AT24C02;
	eeprom_addr = 0x01;
	//eeprom_i2c->init(100000);

	eeprom_read(BSP_EEDAT_ADDR, &bsp_eedat, sizeof(bsp_eedat));
	if(bsp_eedat.signature != BSP_EEDAT_MAGIC) {
		eeprom_write(BSP_EEDAT_ADDR + 8, &bsp_eedat, sizeof(bsp_eedat)); //mov to backup area
		bsp_eedat.signature = BSP_EEDAT_MAGIC;
		bsp_eedat.pressed = 0;
		eeprom_write(BSP_EEDAT_ADDR, &bsp_eedat, sizeof(bsp_eedat));
	}
#endif

#if WITH_PCA_IRQ == 1
	//for gpio_pca9555 gpi status change
	NVIC_InitTypeDef NVIC_InitStructure = {0};
	NVIC_InitStructure.NVIC_IRQChannel = EXTI15_10_IRQn;
	NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = SYS_PRIORITY_DEF;
	NVIC_InitStructure.NVIC_IRQChannelSubPriority = SYS_PRIORITY_DEF;
	NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
	NVIC_Init(&NVIC_InitStructure);
#endif
}

static int bsp_gpio_on_input_change(void);
void bsp_update(void)
{
	bsp_gpio_on_input_change();

	int beep_status = \
		plc_status.beep_ch0 | \
		plc_status.beep_ch1;

	if(plc_status.beep_status != beep_status) {
		plc_status.beep_status = beep_status;
		bsp_gpio_set(BSP_GPO_TBP, beep_status);
	}
}

static int bsp_gpio_on_input_change(void)
{
	int yes = !gpio_get_fast(EXTI15);
	if(yes) {
		gpio_pca9555_on_update();
		plc_can_report_status();
	}
	return 0;
}

#if WITH_PCA_IRQ == 1
//for over-current/short circuit protection
void EXTI15_10_IRQHandler(void)
{
	EXTI_ClearITPendingBit(EXTI_Line15);
	sys_alarm(0, bsp_gpio_on_input_change);
}
#endif

#include "shell/cmd.h"
static int cmd_bsp_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
#if WITH_EEPROM == 1
		"bsp pressed [xxx]        set/get pressed count inside eeprom\n"
#endif
		"bsp list                 list all gpio\n"
		"bsp gpio [idx [val]      get/set gpio status\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_PRESSED,
		CMD_CPMS,
		CMD_LIST,
		CMD_GPIO,
	};

	const char *cmd_list[] = {"pressed", "cpms", "list", "gpio"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
#if WITH_EEPROM == 1
	case CMD_PRESSED:
		if(argc == 2) {
			eeprom_read(BSP_EEDAT_ADDR, &bsp_eedat, sizeof(bsp_eedat));
			cmd_return("{'pressed':'%d'}", bsp_eedat.pressed);
		}

		{
			int pressed;
			sys_verify(!xtoi(argv[2], &pressed));
			bsp_eedat.pressed = pressed;
		}
		eeprom_write(BSP_EEDAT_ADDR, &bsp_eedat, sizeof(bsp_eedat));
		break;
#endif

	case CMD_LIST:
		for(int i = 0; i < BSP_GPIO_CH_NR; i ++) {
			printf("GPIO%02d: ", i);
			gpio_dump(bsp_gpio_list[i]);
			printf("\n");
		}
		return 0;
	case CMD_GPIO:
		if(argc == 2) { //get all
			int imag = bsp_gpio_get_all();
			cmd_return("{'imag':'%08X'}", imag);
		}

		if(argc == 3) { //get
			int idx;
			const gpio_t *gpio;
			sys_verify(!xtoi(argv[2], &idx));
			sys_verify(idx < BSP_GPIO_CH_NR);
			gpio = (const gpio_t *) bsp_gpio_list[idx];
			cmd_echo(
				bsp_gpio_get(idx),
				gpio->name
			);
			return 0;
		}

		if(argc == 4) { //set
			int idx, yes;
			sys_verify(!xtoi(argv[2], &idx));
			sys_verify(idx < BSP_GPIO_CH_NR);
			sys_verify(!xtoi(argv[3], &yes));
			emsg = CMD_ERR_EXEC;
			sys_verify(!bsp_gpio_set(idx, yes));
		}
		break;

	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

DECLARE_CMD(cmd_bsp) = {"bsp", cmd_bsp_func, "bsp debug cmds"};
