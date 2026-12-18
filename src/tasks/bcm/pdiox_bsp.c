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
#include "bcmplc.h"
#include "common/bitops.h"
#include "ulp/eeprom.h"
#include "ulp/i2c.h"

#include "ch32f20x_gpio.h"
#include "ch32f20x_exti.h"
#include "ch32f20x_misc.h"
#include "ch32f20x_can.h"

#define WITH_PCA_IRQ 0

const i2c_bus_t *bsp_i2c = &i2c2;
const can_bus_t *bsp_can = &can1;
static time_t bsp_timer_protect = 0;
uint32_t bsp_pressed = 0;

#define BSP_EEDAT_MAGIC 0xA0
#define BSP_EEDAT_ADDR  0x00

//for speed purpose, do not exceed ee page size(8bytes)
typedef struct {
	uint32_t signature : 8;
	uint32_t pressed : 24;
} bsp_eedat_t;

const i2c_bus_t *eeprom_i2c = &i2c2;
static bsp_eedat_t bsp_eedat;

static int bsp_on_set_CP(int gpio, int yes);
static int bsp_on_set_CAp(int gpio, int yes);
static int bsp_on_set_CAn(int gpio, int yes);
//static int bsp_on_set_RCx(int gpio, int yes);
static int bsp_on_set_RFQ(int gpio, int yes);
static int bsp_on_set_PCNT_CLR(int gpio, int yes);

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
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P06, Y01, ANT1)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P05, Y02, ANT2)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P04, Y03, ANT3)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P03, Y04, ANT4)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P02, Y05, ANT5)
GPIO_DECLARE_EX(GPIO_PP0, PCA9555#1:P01, Y06, CA+, bsp_on_set_CAp)
GPIO_DECLARE_EX(GPIO_PP0, PCA9555#1:P00, Y07, CA-, bsp_on_set_CAn)

//Y10-17
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P17, Y10, RL)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P16, Y11, GL)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P15, Y12, YL)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P14, Y13, RBL)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P13, Y14, KEY1)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P12, Y15, KEY2)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P11, Y16, KEY3)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PCA9555#1:P10, Y17, TBP)

//X00-07
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P00, X00, UE)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P01, X01, EMG)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P02, X02, SP+)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P03, X03, SP-)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P04, X04, UG1)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P05, X05, UG2)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P06, X06, JOK)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P07, X07, --)

//X10-17
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P10, X10, --)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P11, X11, --)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P12, X12, SA+)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P13, X13, SA-)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P14, X14, SG)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P15, X15, RB)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P16, X16, SBL) //SBL
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU, PCA9555#0:P17, X17, SBR) //SBR

//virtual gpio
GPIO_DECLARE(GPIO_PP0, DUMMY0, RFA)
GPIO_DECLARE_WITH_CB(GPIO_PP0, DUMMY1, RFQ, bsp_on_set_RFQ)
GPIO_DECLARE_WITH_CB(GPIO_PP0, DUMMY2, PCNT_CLR, bsp_on_set_PCNT_CLR)
GPIO_DECLARE_WITH_CB(GPIO_PP0, DUMMY3, FORCE_NG, bcm_on_set_FORCE_NG)
GPIO_DECLARE(GPIO_PP0, DUMMY4, LOCKED) //safe door is locked
GPIO_DECLARE(GPIO_PP0, DUMMY5, UNDEF) //undefined, for future use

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
		bsp_set_gpio(BSP_GPO_RL, yes);
		break;
	case LED_EXT_G:
		bsp_set_gpio(BSP_GPO_GL, yes);
		break;
	case LED_EXT_Y:
		bsp_set_gpio(BSP_GPO_YL, yes);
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

#if 0
static int bsp_RCx_release(void)
{
	gpio_set_fast(RC1, 0);
	gpio_set_fast(RC2, 0);
	gpio_set_fast(RC3, 0);
	gpio_set_fast(RC4, 0);
	return 0;
}
#endif

static int bsp_CAx_release(void)
{
	bsp_set_gpio(BSP_GPO_CAp, 0); //CA+
	bsp_set_gpio(BSP_GPO_CAn, 0); //CA-
	return 0;
}

static int bsp_RFQ_release(void)
{
	bsp_set_gpio(BSP_GPO_RFQ, 0);;
	return 0;
}

int bsp_on_set_RFQ(int gpio, int yes)
{
	if(yes) sys_alarm(5000, bsp_RFQ_release);
	return 0;
}

#if 0
int bsp_on_set_RCx(int gpio, int yes)
{
	if(yes) {
		if(bcm_rcx_ms) {
			sys_alarm(bcm_rcx_ms, bsp_RCx_release);
		}
	}
	return 0;
}
#endif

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
		sys_verify(!bsp_get_gpio(BSP_GPO_CP));
		bsp_set_gpio(BSP_GPO_CAn, 0); //CA-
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
		sys_verify(!bsp_get_gpio(BSP_GPO_CP));
		bsp_set_gpio(BSP_GPO_CAp, 0); //CA+
		if(bcm_cax_ms) {
			sys_alarm(bcm_cax_ms, bsp_CAx_release);
		}
	}

	ecode = 0;
error:
	return ecode;
}

/*map table to compatible with the traditional bcmplc board*/
#define BSP_GPIO_MAP_SZ (sizeof(bsp_gpio_map)/sizeof(bsp_gpio_map[0]))
static const int bsp_gpio_map[] = {
	//00-07
	BSP_GPO_CP,    // GPIO_HANDLE(CP),         //CP
	BSP_GPI_SBL,   // GPIO_HANDLE(GPO1),       //CM
	BSP_GPO_CAp,   // GPIO_HANDLE(GPO2),       //CA+
	BSP_GPO_CAn,   // GPIO_HANDLE(GPO3),       //CA-
	BSP_GPI_SBR,   // GPIO_HANDLE(GPO4),       //CX
	BSP_GPO_RL,    // GPIO_HANDLE(GPO5),       //05 RL
	BSP_GPO_GL,    // GPIO_HANDLE(GPO6),       //06 GL
	BSP_GPO_YL,    // GPIO_HANDLE(GPO7),       //07 YL

	//08-15
	BSP_GPI_SPp,   // GPIO_HANDLE(GPI0),       //08 SP+
	BSP_GPI_SPn,   // GPIO_HANDLE(GPI1),       //SP-
	BSP_GPI_SAp,   // GPIO_HANDLE(GPI2),       //SA+
	BSP_GPI_SAn,   // GPIO_HANDLE(GPI3),       //SA-
	BSP_GPI_UE,    // GPIO_HANDLE(GPI4),       //SM+
	BSP_GPI_UG1,   // GPIO_HANDLE(GPI5),       //UE
	BSP_GPI_UG2,   // GPIO_HANDLE(GPI6),       //RST
	BSP_GPI_JOK,   // GPIO_NONE,

	//16-23
	BSP_GPO_KEY1,  // GPIO_HANDLE(RC1),        //16
	BSP_GPO_KEY2,  // GPIO_HANDLE(RC2),
	BSP_GPO_KEY3,  // GPIO_HANDLE(RC3),
	BSP_GPO_ANT1,  // GPIO_HANDLE(RC4),
	BSP_GPO_ANT2,  // GPIO_HANDLE(RCV),        //20
	BSP_GPO_ANT3,  // GPIO_NONE,
	BSP_GPO_ANT4,  // GPIO_NONE,
	BSP_GPO_ANT5,  // GPIO_NONE,

	//24..27
	BSP_GPO_RPCNT, // GPIO_HANDLE(PCNT_CLR),   //virtual gpio
	BSP_GPO_FNG,   // GPIO_HANDLE(FORCE_NG),   //virtual gpio
	BSP_GPO_LOCKED,// GPIO_HANDLE(RFA),        //virtual gpio
	BSP_GPO_UNDEF, // GPIO_HANDLE(RFQ),        //virtual gpio

	//do not exceed 28!!!, pls refer to bcmplc_rpt_t definition
};

int bsp_gpio_remap(int map_idx)
{
	int gpio = -1;
	sys_verify((map_idx >= 0) && (map_idx < BSP_GPIO_MAP_SZ));
	gpio = bsp_gpio_map[map_idx];
error:
	return gpio;
}

int bsp_get_gpio_all(void)
{
	int image = 0;
	for(int i = 0; i < BSP_GPIO_MAP_SZ; i ++) {
		int idx = bsp_gpio_map[i];
		int yes = bsp_get_gpio(idx);
		image |= yes ? (1 << i) : 0;
	}

	return image;
}

/*sequece must identify with enum@bsp_gpio_t*/
static const int bsp_gpio_list[] = {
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

	GPIO_HANDLE(RFA),
	GPIO_HANDLE(RFQ),
	GPIO_HANDLE(PCNT_CLR),
	GPIO_HANDLE(FORCE_NG),
	GPIO_HANDLE(LOCKED),
	GPIO_HANDLE(UNDEF),
};

int bsp_get_gpio(int idx)
{
	int yes = 0;
	sys_verify((idx >= 0) && (idx < BSP_NR_OF_GPIO));
	{
		int hgpio = bsp_gpio_list[idx];
		sys_verify(hgpio != GPIO_NONE);
		yes = gpio_get_h(hgpio);
	}

error:
	return yes;
}

int bsp_set_gpio(int idx, int yes)
{
	int ecode = -1;
	sys_verify((idx >= 0) && (idx < BSP_NR_OF_GPIO));
	{
		int hgpio = bsp_gpio_list[idx];
		sys_verify(hgpio != GPIO_NONE);
		gpio_set_h(hgpio, yes);
	}

	ecode = 0;
error:
	return ecode;
}

int bsp_get_idx(void)
{
	int yes = bsp_get_gpio(BSP_GPI_JOK) ? 1 : 0;
	return yes;
}

void __sys_init(void)
{
	gpio_pca9555_init(bsp_i2c);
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

static void bsp_pca_on_gpi_status_change(void);
void bsp_init(void)
{
	//GPIO_PinRemapConfig(GPIO_Remap1_CAN1, ENABLE);
	//hc595_out_enable(&bsp_hc595, 1);
	gpio_set_fast(PIO_OEN, 1);
	gpio_pca9555_on_update();

	led_combine(
		(1 << LED_EXT_R) |
		(1 << LED_EXT_G) |
		(1 << LED_EXT_Y)
	);

	//eeprom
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

	bsp_pressed = bsp_eedat.pressed;

	can_cmd = bsp_can;
	can_cfg_t cfg = CAN_CFG_DEF;
	cfg.baud = BCM_CAN_BAUD;
	bsp_can->init(&cfg);
	bsp_cfg_can();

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

void bsp_update(void)
{
	bsp_pca_on_gpi_status_change();
}

static void bsp_pca_on_gpi_status_change(void)
{
	int yes = !gpio_get_fast(EXTI15);
	if(yes) {
		gpio_pca9555_on_update();
		bcm_report_status();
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

#include "shell/cmd.h"
static int cmd_bsp_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"bsp pressed [xxx]        set/get pressed count inside eeprom\n"
		//"bsp rcms 0/100           config RC1..4 latch time\n"
		"bsp cams 0/5000          config CA+/- latch time\n"
		"bsp gpio [idx [val]      list/set/get gpio in bcm_status_report\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_PRESSED,
		//CMD_RCMS,
		CMD_CAMS,
		CMD_GPIO,
	};

	const char *cmd_list[] = {"pressed", "cams", "gpio"};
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

#if 0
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
#endif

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
			for(int i = 0; i < BSP_GPIO_MAP_SZ; i ++) {
				printf("GPIO%02d: ", i);
				gpio_dump(bsp_gpio_list[bsp_gpio_map[i]]);
				printf("\n");
			}
			return 0;
		}
		if(argc == 3) { //get
			int idx, img, yes;
			sys_verify(!xtoi(argv[2], &idx));
			sys_verify(idx < BSP_GPIO_MAP_SZ);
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
			sys_verify(idx < BSP_GPIO_MAP_SZ);
			sys_verify(!xtoi(argv[3], &yes));
			emsg = CMD_ERR_EXEC;
			sys_verify(!bsp_set_gpio(bsp_gpio_map[idx], yes));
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
