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
#include "common/bitops.h"
#include "ulp/eeprom.h"
#include "ulp/i2c.h"
#include "ulp/pwm.h"
#include "ulp/adc.h"
#include "ch32f20x_gpio.h"
#include "ch32f20x_rcc.h"
#include "ulp/uart.h"
#include "ulp/console.h"
#include "pdsig.h"
#include <string.h>

const can_bus_t *bsp_can = &can1;
const adc_t *bsp_adc = &adc0;
const i2c_bus_t *bsp_i2c_pca = &i2c2;
const uart_bus_t *bsp_uart_cnsl_win = &uart3;

/*we need this because pca9555 do not support open drain mode*/
static int bsp_gpio_hubw_rst_on_clr(void);
static int bsp_gpio_hubw_rst_on_set(int gpio, int yes);
static int bsp_gpio_hubl_rst_on_clr(void);
static int bsp_gpio_hubl_rst_on_set(int gpio, int yes);
static int bsp_gpio_hubh_rst_on_clr(void);
static int bsp_gpio_hubh_rst_on_set(int gpio, int yes);

GPIO_DECLARE(GPIO_PP0, PC14, LED_R)
GPIO_DECLARE(GPIO_PP0, PC15, LED_G)

GPIO_DECLARE_WITH_ALIAS(GPIO_AFPP, PA09, UART1_TX, L_RXD)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU , PA10, UART1_RX, L_TXD)
GPIO_DECLARE_WITH_ALIAS(GPIO_AFPP, PD08, UART3_TX, W_RXD)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU , PD09, UART3_RX, W_TXD)

//IOX
GPIO_DECLARE(GPIO_AFPP, PD01, CAN_TX)
GPIO_DECLARE(GPIO_AFIN, PD00, CAN_RX)
GPIO_DECLARE(GPIO_PP1 , PD02, IOX_ECAN)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP1 , PA15, SPI3_CSEL, IOX_CSEL)
GPIO_DECLARE_WITH_ALIAS(GPIO_AFPP, PC10, SPI3_SCLK, IOX_SCLK) //SPI3
GPIO_DECLARE_WITH_ALIAS(GPIO_AFPP, PC11, SPI3_MISO, IOX_MISO)
GPIO_DECLARE_WITH_ALIAS(GPIO_AFIN, PC12, SPI3_MOSI, IOX_MOSI)
GPIO_DECLARE_WITH_ALIAS(GPIO_AFOD, PB06, I2C1_SCL, IOX_SCL)
GPIO_DECLARE_WITH_ALIAS(GPIO_AFOD, PB07, I2C1_SDA, IOX_SDA)

//DMM
GPIO_DECLARE(GPIO_PP0, PE14, DMM_S2)
GPIO_DECLARE(GPIO_PP0, PE13, DMM_S1)
GPIO_DECLARE(GPIO_PP0, PE12, DMM_S0)
GPIO_DECLARE(GPIO_PP0, PE11, DMM_EUSB)
GPIO_DECLARE_INV(GPIO_PP0, PE10, DMM_ECDP)
GPIO_DECLARE_INV(GPIO_PP0, PE09, DMM_EGDT)
GPIO_DECLARE_INV(GPIO_PP0, PE08, DMM_EAUX)
GPIO_DECLARE_INV(GPIO_PP0, PE07, DMM_IAUX)
GPIO_DECLARE(GPIO_PP0, PE03, AUX_LMUTE)
GPIO_DECLARE(GPIO_PP1, PE02, AUX_RMUTE)

//MISC
GPIO_DECLARE_WITH_ALIAS(GPIO_AFOD, PB10, I2C2_SCL, PCA_SCL)
GPIO_DECLARE_WITH_ALIAS(GPIO_AFOD, PB11, I2C2_SDA, PCA_SDA)
GPIO_DECLARE(GPIO_PP0, PB12, GDET_EN) //to short BAT_GND and SIG_GND

GPIO_DECLARE_INV_WITH_CB(GPIO_PP0, PCA9555#0:P00, HUBH_RST, bsp_gpio_hubh_rst_on_set)
GPIO_DECLARE(GPIO_PP1, PCA9555#0:P01, UP2G_EN)
GPIO_DECLARE(GPIO_PP1, PCA9555#0:P02, UP1G_EN)
GPIO_DECLARE(GPIO_PP0, PCA9555#0:P03, HOST_SEL)
GPIO_DECLARE(GPIO_PP1, PCA9555#0:P04, USB0_nEN)
GPIO_DECLARE(GPIO_PP0, PCA9555#0:P05, USB0_VEN)
GPIO_DECLARE_INV_WITH_CB(GPIO_PP1, PCA9555#0:P06, HUBL_RST, bsp_gpio_hubl_rst_on_set)
GPIO_DECLARE_INV_WITH_CB(GPIO_PP1, PCA9555#0:P07, HUBW_RST, bsp_gpio_hubw_rst_on_set)

GPIO_DECLARE(GPIO_PP1, PCA9555#1:P00, VPMK_EN)
GPIO_DECLARE(GPIO_PP1, PCA9555#1:P01, DS3C_nEN)
GPIO_DECLARE(GPIO_PP0, PCA9555#1:P02, DS3C_S1)
GPIO_DECLARE(GPIO_PP0, PCA9555#1:P03, DS3C_S0)
GPIO_DECLARE(GPIO_PP1, PCA9555#1:P04, DS2C_nEN)
GPIO_DECLARE(GPIO_PP0, PCA9555#1:P05, DS2C_S1)
GPIO_DECLARE(GPIO_PP0, PCA9555#1:P06, DS2C_S0)
GPIO_DECLARE(GPIO_PP1, PCA9555#1:P07, USB3_nEN)

GPIO_DECLARE(GPIO_PP0, PCA9555#1:P10, USB3_S1)
GPIO_DECLARE(GPIO_PP0, PCA9555#1:P11, USB3_S0)
GPIO_DECLARE(GPIO_PP1, PCA9555#1:P12, USB2_nEN)
GPIO_DECLARE(GPIO_PP0, PCA9555#1:P13, USB2_S1)
GPIO_DECLARE(GPIO_PP0, PCA9555#1:P14, USB2_S0)
GPIO_DECLARE(GPIO_PP1, PCA9555#1:P15, USB1_nEN)
GPIO_DECLARE(GPIO_PP0, PCA9555#1:P16, USB1_S1)
GPIO_DECLARE(GPIO_PP0, PCA9555#1:P17, USB1_S0)

//ANALOG
GPIO_DECLARE_WITH_ALIAS(GPIO_AIN, PA00, AIN00, DMM_I)
GPIO_DECLARE_WITH_ALIAS(GPIO_AIN, PA01, AIN01, DMM_VX2)
GPIO_DECLARE_WITH_ALIAS(GPIO_AIN, PA02, AIN02, DMM_V)
GPIO_DECLARE_WITH_ALIAS(GPIO_AIN, PA03, AIN03, DMM_VX10)
GPIO_DECLARE_WITH_ALIAS(GPIO_AIN, PA04, DAC00, CDP_0V6)

static const adc_ch_t bsp_adc_ch_list[] = {
	{.ainx = AIN00, .gain=1.000, .name = "DMM_I"}, //i = vadc / 220R
	{.ainx = AIN01, .gain=2.000, .name = "DMM_VX2"},
	{.ainx = AIN02, .gain=1.000, .name = "DMM_V"},
	{.ainx = AIN03, .gain=11.00, .name = "DMM_VX10"},

	{.ainx = AIN_1V2, .gain=1.0, .name = "1V2"},
};

static const adc_cfg_t bsp_adc_cfg = {
	.vref = 2.500,
	.ibuf = 1,
	.gain = 1,
	.nr_of_ch = sizeof(bsp_adc_ch_list) / sizeof(bsp_adc_ch_list[0]),
	.ch_list = bsp_adc_ch_list,
};

int bsp_gpio_hubw_rst_on_clr(void)
{
	gpio_set_fast(HUBW_RST, 0);
	return 0;
}

int bsp_gpio_hubl_rst_on_clr(void)
{
	gpio_set_fast(HUBL_RST, 0);
	return 0;
}

int bsp_gpio_hubh_rst_on_clr(void)
{
	gpio_set_fast(HUBH_RST, 0);
	return 0;
}

int bsp_gpio_hubw_rst_on_set(int gpio, int yes)
{
	if(yes) sys_alarm(HUBX_RST_MS, bsp_gpio_hubw_rst_on_clr);
	return 0;
}

int bsp_gpio_hubl_rst_on_set(int gpio, int yes)
{
	if(yes) sys_alarm(HUBX_RST_MS, bsp_gpio_hubl_rst_on_clr);
	return 0;
}

int bsp_gpio_hubh_rst_on_set(int gpio, int yes)
{
	if(yes) sys_alarm(HUBX_RST_MS, bsp_gpio_hubh_rst_on_clr);
	return 0;
}

void bsp_mode(uut_mode_t mode)
{
	typedef struct {
		unsigned gdet : 1; //0=off   |
		unsigned host : 1; //0=off   V    1   2   3   4
		unsigned usb1 : 3; //0=off, mux: PMK H2H REV CDP
		unsigned usb2 : 3; //0=off, mux: PMK REV H2H CDP
		unsigned usb3 : 3; //0=off, mux: PMK REV --- CDP
		unsigned ds2c : 3; //0=off, mux: PMK REV VDP CDP
		unsigned ds3c : 3; //0=off, mux: PMK REV VDP CDP
	} usb_mux_t;

	//seq must identify with uut_mode_t
	static const usb_mux_t usb_mux_list[] = {
		/*GDET  */ {.gdet=1},
		/*OFF   */ {},
		/*REV   */ {},
		/*IQZ   */ {},
		/*IDL   */ {.host=1},
		/*PMK   */ {.host=1, .usb1=1, .usb2=1, .usb3=1},
		/*PMKC  */ {.host=1, .usb1=0, .ds2c=1, .ds3c=1},
		/*JLR   */ {.host=1, .usb1=1, .ds2c=1, .usb3=1},
		/*PMK1  */ {.host=1, .usb1=1},
		/*PMK2  */ {.host=1, .usb2=1},
		/*PMK3  */ {.host=1, .usb3=1},
		/*PMK2C */ {.host=1, .ds2c=1},
		/*PMK3C */ {.host=1, .ds3c=1},
		/*H21   */ {.host=1, .usb1=3, .usb2=3},
		/*H12   */ {.host=1, .usb1=2, .usb2=2},
		/*H13   */ {.host=1, .usb1=2, .usb3=2},
		/*H12C  */ {.host=1, .usb1=2, .ds2c=2},
		/*H13C  */ {.host=1, .usb1=2, .ds3c=2},
		/*CDP   */ {.host=1, .usb1=4, .usb2=4, .usb3=4, .ds2c=4, .ds3c=4},
		/*VDP   */ {.host=1, .usb1=1, .usb2=1, .usb3=1, .ds2c=3, .ds3c=3},
	};

	const usb_mux_t *mux = &usb_mux_list[mode];
	#define USB_MUX_LIST_SZ (sizeof(usb_mux_list) / sizeof(usb_mux_list[0]))
	sys_assert(USB_MUX_LIST_SZ == UUT_NR_OF_MODES);

	//gdet
	if(sig_status.uut_has_buck) {
		gpio_set_fast(GDET_EN, mux->gdet ? 1 : 0);
		gpio_set_fast(UP1G_EN, 0);
		gpio_set_fast(UP2G_EN, 0);
	}
	else {
		gpio_set_fast(GDET_EN, 0);
		gpio_set_fast(UP1G_EN, mux->gdet ? 1 : 0);
		gpio_set_fast(UP2G_EN, mux->gdet ? 1 : 0);
	}

	//usb_mux enable
	gpio_set_fast(USB0_VEN, mux->host ? 1 : 0);
	gpio_set_fast(USB0_nEN, mux->host ? 0 : 1);
	gpio_set_fast(USB1_nEN, mux->usb1 ? 0 : 1);
	gpio_set_fast(USB2_nEN, mux->usb2 ? 0 : 1);
	gpio_set_fast(USB3_nEN, mux->usb3 ? 0 : 1);
	gpio_set_fast(DS2C_nEN, mux->ds2c ? 0 : 1);
	gpio_set_fast(DS3C_nEN, mux->ds3c ? 0 : 1);

	#define _MUX(xx, bit) ((mux->xx - 1) & (1 << bit))
	gpio_set_fast(USB1_S1, _MUX(usb1, 1));
	gpio_set_fast(USB1_S0, _MUX(usb1, 0));
	gpio_set_fast(USB2_S1, _MUX(usb2, 1));
	gpio_set_fast(USB2_S0, _MUX(usb2, 0));
	gpio_set_fast(USB3_S1, _MUX(usb3, 1));
	gpio_set_fast(USB3_S0, _MUX(usb3, 0));
	gpio_set_fast(DS2C_S1, _MUX(ds2c, 1));
	gpio_set_fast(DS2C_S0, _MUX(ds2c, 0));
	gpio_set_fast(DS3C_S1, _MUX(ds3c, 1));
	gpio_set_fast(DS3C_S0, _MUX(ds3c, 0));
}

typedef struct {
	unsigned usb : 1;
	unsigned cdp : 1;
	unsigned gdt : 1;
	unsigned aux : 1;
	unsigned mux : 3;
} dmm_mux_t;

//seq must identify with uut_mode_t
static const dmm_mux_t dmm_mux_list[] = {
	/* NONE  */ {},

	/* USB1  */ {.usb = 1, .mux = 0},
	/* USB2  */ {.usb = 1, .mux = 1},
	/* USB3  */ {.usb = 1, .mux = 2},
	/* USB3C */ {.usb = 1, .mux = 3},
	/* USB2C */ {.usb = 1, .mux = 4},
	/* BATP  */ {.usb = 1, .mux = 5},
	/* LLP   */ {.usb = 1, .mux = 6},
	/* H2V5  */ {.usb = 1, .mux = 7},

	/* CDP1  */ {.cdp = 1, .mux = 0},
	/* CDP2  */ {.cdp = 1, .mux = 1},
	/* CDP3  */ {.cdp = 1, .mux = 2},
	/* CDP2C */ {.cdp = 1, .mux = 3},
	/* CDP3C */ {.cdp = 1, .mux = 4},
	/* 2V5   */ {.cdp = 1, .mux = 5},
	/* DP2C  */ {.cdp = 1, .mux = 6},
	/* DP3C  */ {.cdp = 1, .mux = 7},

	/* GUP1  */ {.gdt = 1, .mux = 0},
	/* GUP2  */ {.gdt = 1, .mux = 1},
	/* GUSB1 */ {.gdt = 1, .mux = 2},
	/* GUSB2 */ {.gdt = 1, .mux = 3},
	/* GUSB3 */ {.gdt = 1, .mux = 4},
	/* GUSB2C*/ {.gdt = 1, .mux = 5},
	/* GUSB3C*/ {.gdt = 1, .mux = 6},
	/* GND   */ {.gdt = 1, .mux = 7},

	/* AUXL  */ {.aux = 1, .mux = 0},
	/* AUXR  */ {.aux = 1, .mux = 1},
	/* G10K  */ {.aux = 1, .mux = 2},
	/* AUXD  */ {.aux = 1, .mux = 3},
	/* G1K   */ {.aux = 1, .mux = 4},
	/* SPKG  */ {.aux = 1, .mux = 5},
	/* SPKR  */ {.aux = 1, .mux = 6},
	/* SPKL  */ {.aux = 1, .mux = 7},
};

static dmm_ch_t bsp_dmm_ch;
static const dmm_mux_t *bsp_dmm_settings;
static char bsp_dmm_bank;
static const char *bsp_dmm_ch_names[] = DMM_CH_NAMES;

/*bank := V or R*/
int bsp_dmm_config(dmm_ch_t ch, char bank)
{
	int ecode = -1;
	const dmm_mux_t *settings = &dmm_mux_list[ch];
	#define DMM_MUX_LIST_SZ (sizeof(dmm_mux_list) / sizeof(dmm_mux_list[0]))
	sys_assert(DMM_MUX_LIST_SZ == DMM_NR_OF_CH);
	if((bsp_dmm_ch == ch) && (bsp_dmm_bank == bank)) {
		ecode = 0;
		goto error;
	}

	switch(bank) {
	case 'V':
		sys_verify(settings->gdt == 0);
		break;
	case 'R':
		sys_verify((settings->gdt == 1) || (settings->aux == 1));
		break;
	default:
		sys_verify(1 == 0);
	}

	if(bank == 'R') {
		gpio_set_fast(DMM_IAUX, settings->aux ? 1 : 0);
	}
	else {
		gpio_set_fast(DMM_IAUX, 0);
	}

	if(settings->usb) {
		gpio_set_fast(DMM_S0  , 1); //hw bug, S0<>EUSB
		gpio_set_fast(DMM_EUSB, (settings->mux & (1 << 0)) ? 1 : 0);
		gpio_set_fast(DMM_S2  , (settings->mux & (1 << 1)) ? 1 : 0); //S2 = S1
		gpio_set_fast(DMM_S1  , (settings->mux & (1 << 2)) ? 1 : 0);

		gpio_set_fast(DMM_ECDP, 0);
		gpio_set_fast(DMM_EGDT, 0);
		gpio_set_fast(DMM_EAUX, 0);
	}
	else {
		//chip enable
		gpio_set_fast(DMM_S0  , settings->usb ? 1 : 0);
		gpio_set_fast(DMM_ECDP, settings->cdp ? 1 : 0);
		gpio_set_fast(DMM_EGDT, settings->gdt ? 1 : 0);
		gpio_set_fast(DMM_EAUX, settings->aux ? 1 : 0);

		//mux
		gpio_set_fast(DMM_S2, (settings->mux & (1 << 2)) ? 1 : 0);
		gpio_set_fast(DMM_S1, (settings->mux & (1 << 1)) ? 1 : 0);
		gpio_set_fast(DMM_S0, (settings->mux & (1 << 0)) ? 1 : 0);
	}

	bsp_dmm_ch = ch;
	bsp_dmm_bank = bank;
	bsp_dmm_settings = settings;
	ecode = 0;
error:
	return ecode;
}

//only for debug purpose
static float bsp_dmm_v;
static float bsp_dmm_i;

#define _5V0 (5.0-0.1)
#define _2V5 (2.5-0.1)

float dmm_read(void)
{
	float result, v, i;
	if(bsp_dmm_settings->usb) { //support high voltage input
		v = bsp_adc->read("DMM_VX10");
		if(v < _5V0 * 1.5) {
			v = bsp_adc->read("DMM_VX2"); //range: 0-5v
			if(v < _2V5) v = bsp_adc->read("DMM_V"); //range: 0-2v5
			v *= 1.5;
		}
	}
	else {
		v = bsp_adc->read("DMM_VX2"); //range: 0-5v
		if(v < _2V5) v = bsp_adc->read("DMM_V");
	}

	i = bsp_adc->read("DMM_I");
	i /= 220; //unit: R

	result = v;
	if(bsp_dmm_bank == 'R') {
		if(i < 1e-9) i = 1e-9;
		result = v / i;
	}

	bsp_dmm_v = v;
	bsp_dmm_i = i;
	return result;
}

int bsp_cfg_can(void)
{
	can_filter_t filter_list[] = {
		{.cid = CAN_CMD_PING, .msk = 0x700},
#if DEBUG_CMD_FORWARD == 1
		{.cid = CAN_ACK_CNSL, .msk = 0x7F0},
#else
		{.cid = CAN_ACK_CNSL, .msk = 0x7FF}, //only rx plc
#endif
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
	can_cmd = bsp_can;
	bsp_cfg_can();
}

void bsp_init(void)
{
	adc_cmd = bsp_adc;
	bsp_adc->init(&bsp_adc_cfg);
	iox_init();

	//can init
	GPIO_PinRemapConfig(GPIO_Remap2_CAN1, ENABLE);
	bsp_init_can();

	//uart cnsl init
	GPIO_PinRemapConfig(GPIO_FullRemap_USART3, ENABLE);
	console_t *cnsl = console_register_uart(bsp_uart_cnsl_win, "WIN");
	shell_register_fast(cnsl);

	//init usbhub
	gpio_set_multi("HUB*_RST", 1);
	bsp_dmm_config(DMM_CH_NONE, 'V');
}

void bsp_update(void)
{
	iox_update();
}

void __sys_init(void)
{
	gpio_pca9555_init(bsp_i2c_pca);
}

static int cmd_dmm_func(int argc, char *argv[])
{
	const char *usage = {
		"dmm list             list all dmm channels\n"
		"dmm ch [ch]          set dmm channel\n"
		"dmm read [ch]        get dmm measure result\n"
		"dmm info             get dmm core info for debug use\n"
	};

	enum {
		CMD_LIST,
		CMD_CHAN,
		CMD_READ,
		CMD_INFO,
	};

	const char *cmd_list[] = {"list", "ch", "read", "info"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	switch(cmd) {
	case CMD_LIST:
		for(int ch = 0; ch < DMM_NR_OF_CH; ch ++) {
			const dmm_mux_t *settings = &dmm_mux_list[ch];
			printf("<+0, {'idx':'%02d', 'usb':%d, 'cdp':%d, 'gdt':%d, 'aux':%d, 'mux':%d, 'name':'%s'}\n",
				ch,
				settings->usb,
				settings->cdp,
				settings->gdt,
				settings->aux,
				settings->mux,
				bsp_dmm_ch_names[ch]
			);
		}
		return 0;
	case CMD_INFO:
		{
			float result = dmm_read();
			printf("<+0, {'result':%.3f, 'v':%.3f, 'i':%.6f, 'x1':%.3f, 'x2':%3.f, 'x10':%.3f}\n",
				result,
				bsp_dmm_v,
				bsp_dmm_i,
				bsp_adc->read("DMM_V"),
				bsp_adc->read("DMM_VX2"),
				bsp_adc->read("DMM_VX10")
			);
		}
		return 0;
	case CMD_READ:
		if(argc > 2) {
			char bank = 'V';
			char *ch_name = argv[2];
			int ch = in_list_str(ch_name, bsp_dmm_ch_names, DMM_NR_OF_CH);
			if(ch < 0) {
				bank = ch_name[0];
				ch_name = &argv[2][1];
				sys_verify((bank == 'V') || (bank == 'R'));
				ch = in_list_str(ch_name, bsp_dmm_ch_names, DMM_NR_OF_CH);
				sys_verify(ch >= 0);
			}

			emsg = CMD_ERR_EXEC;
			sys_verify(!bsp_dmm_config((dmm_ch_t) ch, bank));
		}
		{
			float result = dmm_read();
			if(result < 1000) {
				printf("<+0, {'bank':'%c', 'result':%.3f, 'v':%.3f, 'i':%.6f, 'ch':'%s'}\n",
					bsp_dmm_bank,
					result,
					bsp_dmm_v,
					bsp_dmm_i,
					bsp_dmm_ch_names[bsp_dmm_ch]
				);
			}
			else {
				printf("<+0, {'bank':'%c', 'result':%.0f, 'v':%.3f, 'i':%.6f, 'ch':'%s'}\n",
					bsp_dmm_bank,
					result,
					bsp_dmm_v,
					bsp_dmm_i,
					bsp_dmm_ch_names[bsp_dmm_ch]
				);
			}
		}
		return 0;

	case CMD_CHAN:
		sys_verify(argc > 2);
		{
			char bank = 'V';
			char *ch_name = argv[2];
			int ch = in_list_str(ch_name, bsp_dmm_ch_names, DMM_NR_OF_CH);
			if(ch < 0) {
				bank = ch_name[0];
				ch_name = &argv[2][1];
				sys_verify((bank == 'V') || (bank == 'R'));
				ch = in_list_str(ch_name, bsp_dmm_ch_names, DMM_NR_OF_CH);
				sys_verify(ch >= 0);
			}

			emsg = CMD_ERR_EXEC;
			sys_verify(!bsp_dmm_config((dmm_ch_t) ch, bank));
		}
		break;

	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_dmm = {"dmm", cmd_dmm_func, "dmm para config cmds"};
DECLARE_SHELL_CMD(cmd_dmm)
