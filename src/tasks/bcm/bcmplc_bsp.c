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
#include "bcm.h"
#include "bcmplc.h"
#include "common/bitops.h"
#include "ulp/eeprom.h"
#include "ulp/i2c.h"

#include "ch32f20x_gpio.h"
#include "ch32f20x_exti.h"
#include "ch32f20x_misc.h"
#include "ch32f20x_can.h"

#if CONFIG_DRIVER_USB_CDC == 1
#include "usb/usb_cdc.h"
#endif

#define BSP_EEDAT_MAGIC 0xA0
#define BSP_EEDAT_ADDR  0x00

//for speed purpose, do not exceed ee page size(8bytes)
typedef struct {
	uint32_t signature : 8;
	uint32_t pressed : 24;
} bsp_eedat_t;

const can_bus_t *bsp_can = &can1;
static time_t bsp_timer_protect = 0;
static hc595_t bsp_hc595;
static uint8_t bsp_hc595_image;
uint32_t bsp_pressed = 0;
static bsp_eedat_t bsp_eedat;

static int bsp_on_set_CP (int gpio, int yes);
static int bsp_on_set_CAp(int gpio, int yes);
static int bsp_on_set_CAn(int gpio, int yes);
static int bsp_on_set_RCx(int gpio, int yes);
static int bsp_on_set_RFQ(int gpio, int yes);
static int bsp_on_set_PCNT_CLR(int gpio, int yes);

GPIO_DECLARE(GPIO_PP1, PC14, LED_R)
GPIO_DECLARE(GPIO_PP1, PC15, LED_G)
GPIO_DECLARE(GPIO_QPU, PB11, CFB)

GPIO_DECLARE(GPIO_AFPP, PA09, UART1_TX)
GPIO_DECLARE(GPIO_IPU, PA10, UART1_RX)

GPIO_DECLARE(GPIO_AFOD, PB07, I2C1_SDA)
GPIO_DECLARE(GPIO_AFOD, PB06, I2C1_SCL)

GPIO_DECLARE(GPIO_AFPP, PB09, CAN_TX)
GPIO_DECLARE(GPIO_AFPP, PB08, CAN_RX)

// USB CDC pins
GPIO_DECLARE(GPIO_AFPP, PA11, USB_DM)  // USB D-
GPIO_DECLARE(GPIO_AFPP, PA12, USB_DP)  // USB D+

GPIO_DECLARE(GPIO_AFPP, PB13, RLY_SCLK)
GPIO_DECLARE(GPIO_AFPP, PB15, RLY_MOSI)
GPIO_DECLARE(GPIO_PP1, PB14, RLY_NRST)
GPIO_DECLARE(GPIO_PP0, PB12, RLY_CSEL)

//for fast oe process(3uS@gpio_fast->280nS)
#define ULN2803_DISABLE() do {GPIOA->BSHR = GPIO_Pin_8;} while(0)
GPIO_DECLARE(GPIO_PP1, PA08, RLY_NOEN)

GPIO_DECLARE_INV(GPIO_IPU, PB10, IDX0)
GPIO_DECLARE_INV(GPIO_IPU, PB02, IDX1)
GPIO_DECLARE_INV(GPIO_IPU, PB01, IDX2)
GPIO_DECLARE_INV(GPIO_IPU, PB00, ONLN)

GPIO_DECLARE(GPIO_PP0, PC13, RCV)

#if CONFIG_BCMPLC_RCPP == 1
GPIO_DECLARE(GPIO_PP0, PB05, RC1)
GPIO_DECLARE(GPIO_PP0, PB04, RC2)
GPIO_DECLARE(GPIO_PP0, PB03, RC3)
GPIO_DECLARE(GPIO_PP0, PA15, RC4)
#else
GPIO_DECLARE_INV_WITH_CB(GPIO_OD0, PB05, RC1, bsp_on_set_RCx)
GPIO_DECLARE_INV_WITH_CB(GPIO_OD0, PB04, RC2, bsp_on_set_RCx)
GPIO_DECLARE_INV_WITH_CB(GPIO_OD0, PB03, RC3, bsp_on_set_RCx)
GPIO_DECLARE_INV_WITH_CB(GPIO_OD0, PA15, RC4, bsp_on_set_RCx)
#endif

GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PA00, GPI0, SP+)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PA01, GPI1, SP-)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PA02, GPI2, SA+)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PA03, GPI3, SA-)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PA04, GPI4, SM+)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PA05, GPI5, UE )
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PA06, GPI6, RST)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PA07, EMG, GPI7)

GPIO_DECLARE_EX(GPIO_PP0, HC595#0:Q00, CP, GPO0 , bsp_on_set_CP)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, HC595#0:Q01, GPO1, CM)
GPIO_DECLARE_EX(GPIO_PP0, HC595#0:Q02, GPO2, CA+, bsp_on_set_CAp)
GPIO_DECLARE_EX(GPIO_PP0, HC595#0:Q03, GPO3, CA-, bsp_on_set_CAn)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, HC595#0:Q04, GPO4, CX)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, HC595#0:Q05, GPO5, RL)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, HC595#0:Q06, GPO6, GL)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, HC595#0:Q07, GPO7, YL)

//virtual gpio
GPIO_DECLARE(GPIO_PP0, DUMMY0, RFA)
GPIO_DECLARE_WITH_CB(GPIO_PP0, DUMMY1, RFQ, bsp_on_set_RFQ)
GPIO_DECLARE_WITH_CB(GPIO_PP0, DUMMY2, PCNT_CLR, bsp_on_set_PCNT_CLR)
GPIO_DECLARE_WITH_CB(GPIO_PP0, DUMMY3, FORCE_NG, bcm_on_set_FORCE_NG)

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
		gpio_set_fast(GPO5, yes); //RL
		break;
	case LED_EXT_G:
		gpio_set_fast(GPO6, yes); //GL
		break;
	case LED_EXT_Y:
		gpio_set_fast(GPO7, yes); //YL
		break;
	default:
		break;
	}
}

static int bsp_on_set_PCNT_CLR(int gpio, int yes)
{
	if(yes) {
		bsp_eedat.pressed = bsp_pressed = 0;
		eeprom_write(BSP_EEDAT_ADDR, &bsp_eedat, sizeof(bsp_eedat));
	}
	return GPIO_OVER;
}

static int bsp_RCx_release(void)
{
	gpio_set_fast(RC1, 0);
	gpio_set_fast(RC2, 0);
	gpio_set_fast(RC3, 0);
	gpio_set_fast(RC4, 0);
	return 0;
}

static int bsp_CAx_release(void)
{
	gpio_set_fast(GPO2, 0); //CA+
	gpio_set_fast(GPO3, 0); //CA-
	return 0;
}

static int bsp_RFQ_release(void)
{
	gpio_set_fast(RFQ, 0);
	return 0;
}

int bsp_on_set_RFQ(int gpio, int yes)
{
	if(yes) sys_alarm(5000, bsp_RFQ_release);
	return 0;
}

int bsp_on_set_RCx(int gpio, int yes)
{
	if(yes) {
		if(bcm_rcx_ms) {
			sys_alarm(bcm_rcx_ms, bsp_RCx_release);
		}
	}
	return 0;
}

int bsp_on_set_CP(int gpio, int yes)
{
	if(yes) {
		bsp_pressed += 1;
		bsp_eedat.pressed = bsp_pressed;
		eeprom_write(BSP_EEDAT_ADDR, &bsp_eedat, sizeof(bsp_eedat));
	}
	return 0;
}

int bsp_on_set_CAp(int gpio, int yes)
{
	int ecode = GPIO_ECND;
	if(yes) {
		sys_verify(!gpio_get_fast(CP));
		gpio_set_fast(GPO3, 0); //CA-
		if(bcm_cax_ms) {
			sys_alarm(bcm_cax_ms, bsp_CAx_release);
		}
	}

	ecode = 0;
error:
	return ecode;
}

int bsp_on_set_CAn(int gpio, int yes)
{
	int ecode = GPIO_ECND;
	if(yes) {
		sys_verify(!gpio_get_fast(CP));
		gpio_set_fast(GPO2, 0); //CA+
		if(bcm_cax_ms) {
			sys_alarm(bcm_cax_ms, bsp_CAx_release);
		}
	}

	ecode = 0;
error:
	return ecode;
}

#define BSP_GPIO_CH_NR (sizeof(bsp_gpio_list)/sizeof(bsp_gpio_list[0]))
static const int bsp_gpio_list[] = {
	GPIO_HANDLE(CP),       //00 GPO0
	GPIO_HANDLE(GPO1),
	GPIO_HANDLE(GPO2),
	GPIO_HANDLE(GPO3),
	GPIO_HANDLE(GPO4),       //04
	GPIO_HANDLE(GPO5),       //05 RL
	GPIO_HANDLE(GPO6),       //06 GL
	GPIO_HANDLE(GPO7),       //07 YL

	GPIO_HANDLE(GPI0),       //08
	GPIO_HANDLE(GPI1),
	GPIO_HANDLE(GPI2),
	GPIO_HANDLE(GPI3),
	GPIO_HANDLE(GPI4),       //12
	GPIO_HANDLE(GPI5),
	GPIO_HANDLE(GPI6),
	GPIO_NONE,

	GPIO_HANDLE(RC1),        //16
	GPIO_HANDLE(RC2),
	GPIO_HANDLE(RC3),
	GPIO_HANDLE(RC4),

	GPIO_HANDLE(RCV),        //20
	GPIO_NONE,
	GPIO_NONE,
	GPIO_NONE,

	GPIO_HANDLE(PCNT_CLR),   //virtual gpio
	GPIO_HANDLE(FORCE_NG),   //virtual gpio
	GPIO_HANDLE(RFA),        //virtual gpio
	GPIO_HANDLE(RFQ),        //virtual gpio

	//do not exceed 28!!!, pls refer to bcmplc_rpt_t definition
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

int bsp_set_gpio(int idx, int yes)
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

int bsp_get_idx(void)
{
	int idx0 = gpio_get_fast(IDX0) ? 1 : 0;
	int idx1 = gpio_get_fast(IDX1) ? 2 : 0;
	int idx2 = gpio_get_fast(IDX2) ? 4 : 0;
	int onln = gpio_get_fast(ONLN);
	int idx = onln ? (idx0 + idx1 + idx2 + 1) : 0;
	return idx;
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
		{.cid = CAN_ID_PING, .msk = 0x700},
		{.cid = CAN_ID_CMD , .msk = CAN_MSK_SID},
	};

	return bsp_can->filt(filter_list,
		sizeof(filter_list)/sizeof(filter_list[0])
	);
}

void bsp_init(void)
{
	GPIO_PinRemapConfig(GPIO_Remap1_CAN1, ENABLE);
	hc595_out_enable(&bsp_hc595, 1);
	led_combine(
		(1 << LED_EXT_R) |
		(1 << LED_EXT_G) |
		(1 << LED_EXT_Y)
	);

	//eeprom
//	eeprom_chip = EEPROM_CHIP_AT24C02;
//	eeprom_addr = 0x01;
//	eeprom_i2c = &i2c1;
//	eeprom_i2c->init(100000);

//	eeprom_read(BSP_EEDAT_ADDR, &bsp_eedat, sizeof(bsp_eedat));
//	if(bsp_eedat.signature != BSP_EEDAT_MAGIC) {
//		eeprom_write(BSP_EEDAT_ADDR + 8, &bsp_eedat, sizeof(bsp_eedat)); //mov to backup area
//		bsp_eedat.signature = BSP_EEDAT_MAGIC;
//		bsp_eedat.pressed = 0;
//		eeprom_write(BSP_EEDAT_ADDR, &bsp_eedat, sizeof(bsp_eedat));
//	}

//	bsp_pressed = bsp_eedat.pressed;

	can_cfg_t cfg = CAN_CFG_DEF;
	cfg.baud = BCM_CAN_BAUD;
	bsp_can->init(&cfg);
	bsp_cfg_can();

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
	NVIC_InitStructure.NVIC_IRQChannel = EXTI15_10_IRQn;
	NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = SYS_PRIORITY_TOP;
	NVIC_InitStructure.NVIC_IRQChannelSubPriority = SYS_PRIORITY_TOP;
	NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
	NVIC_Init(&NVIC_InitStructure);

#if CONFIG_DRIVER_USB_CDC == 1
	// Initialize USB CDC for dual console support
	// Note: USB CDC console registration is handled in console_Init()
	// This ensures USB pins are properly configured at BSP level
	printf("USB CDC: Pins configured (PA11=D-, PA12=D+)\n");
#endif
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
		bsp_timer_protect = time_get(BCM_ULN2803_PROTECT_MS);
	}
}

//for over-current/short circuit protection
void EXTI15_10_IRQHandler(void)
{
	//disable uln2803 out
	ULN2803_DISABLE();
	//gpio_set_fast(RLY_NOEN, 1);

	//if( EXTI_GetITStatus(EXTI_Line11) != RESET ) {
		bsp_timer_protect = time_get(BCM_ULN2803_PROTECT_MS);
		EXTI_ClearITPendingBit(EXTI_Line11);
	//}
}

#include "shell/cmd.h"
static int cmd_bsp_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"bsp pressed [xxx]        set/get pressed count inside eeprom\n"
		"bsp rcms 0/100           config RC1..4 latch time\n"
		"bsp cams 0/5000          config CA+/- latch time\n"
		"bsp gpio [idx [val]      list/set/get gpio status\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_PRESSED,
		CMD_RCMS,
		CMD_CAMS,
		CMD_GPIO,
	};

	const char *cmd_list[] = {"pressed", "rcms", "cams", "gpio"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_PRESSED:
		if(argc > 2) {
			sys_verify(!xtoi(argv[2], &bsp_pressed));
			bsp_eedat.pressed = bsp_pressed;
			eeprom_write(BSP_EEDAT_ADDR, &bsp_eedat, sizeof(bsp_eedat));
		}
		else {
			bsp_eedat_t eedat;
			eeprom_read(BSP_EEDAT_ADDR, &eedat, sizeof(eedat));
			printf("<%+d, probe_counter\n", eedat.pressed);
			return 0;
		}
		break;

	case CMD_RCMS:
		if(argc > 2) {
			int rcms = 100;
			sys_verify(!xtoi(argv[2], &rcms));
			sys_verify((rcms >= 0) && (rcms <= 60*1000));
			bcm_rcx_ms = rcms;
			nvm_save();
		}
		else {
			printf("<%+d, RC1-4=%dmS\n", bcm_rcx_ms, bcm_rcx_ms);
			return 0;
		}
		break;

	case CMD_CAMS:
		if(argc > 2) {
			int cams = 5000;
			sys_verify(!xtoi(argv[2], &cams));
			sys_verify((cams >= 0) && (cams <= 60*1000));
			bcm_cax_ms = cams;
			nvm_save();
		}
		else {
			printf("<%+d, CA+/-=%dmS\n", bcm_cax_ms, bcm_cax_ms);
			return 0;
		}
		break;

	case CMD_GPIO:
		if(argc == 2) { //list
			for(int i = 0; i < BSP_GPIO_CH_NR; i ++) {
				printf("GPIO%02d: ", i);
				gpio_dump(bsp_gpio_list[i]);
				printf("\n");
			}
			return 0;
		}
		if(argc == 3) { //get
			int idx, img, yes;
			sys_verify(!xtoi(argv[2], &idx));
			sys_verify(idx < BSP_GPIO_CH_NR);
			img = bsp_get_gpio_all();
			yes = img & (1 << idx) ? 1 : 0;
			printf("<%+d, {'imag': '0x%08X'}\n",
				yes, img
			);
			return 0;
		}
		if(argc == 4) { //set
			int idx, yes;
			sys_verify(!xtoi(argv[2], &idx));
			sys_verify(idx < BSP_GPIO_CH_NR);
			sys_verify(!xtoi(argv[3], &yes));
			emsg = CMD_ERR_EXEC;
			sys_verify(!bsp_set_gpio(idx, yes));
		}
		break;

	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_bsp = {"bsp", cmd_bsp_func, "bsp debug cmds"};
DECLARE_SHELL_CMD(cmd_bsp)
