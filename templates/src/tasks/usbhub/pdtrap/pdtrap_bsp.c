/**
 *  \file test.c
 *  \brief Brief description
 */

#include <intrinsics.h>
#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "ulp/nvm.h"
#include "ulp/os.h"
#include "ulp/adc.h"
#include "ulp/dac.h"
#include "ulp/pwm.h"
#include "ulp/ucpd.h"
#include <string.h>
#include "shell/cmd.h"
#include "shell/shell.h"
#include "pdtrap.h"
#include "stm32g0xx_ll_system.h"
#include "ulp/spi.h"
#include "ulp/lcd.h"
#include "ulp/scope.h"
#include "ulp/can.h"

GPIO_DECLARE(GPIO_PP0, PC14, LED_R)
GPIO_DECLARE(GPIO_PP0, PC15, LED_G)

//pc communication
GPIO_DECLARE_AF0(GPIO_AFPP, PB06, UART1_TX)
GPIO_DECLARE_AF0(GPIO_AFIN, PB07, UART1_RX)

const can_bus_t *bsp_can = &can1;
GPIO_DECLARE_AF3(GPIO_AFPP, PD01, CAN1_TX)
GPIO_DECLARE_AF3(GPIO_AFIN, PD00, CAN1_RX)

//SCP
const pwm_bus_t *bsp_scp_pwm = &pwm31;
GPIO_DECLARE_AF1(GPIO_AFPP, PB04, SCP_PWM) //TIM3_CH1
GPIO_DECLARE(GPIO_PP1, PC06, SCP_OFF)

//VCONN
const pwm_bus_t *bsp_vconn_pwm = &pwm32;
GPIO_DECLARE_AF1(GPIO_AFPP, PB05, VCONN_PWM) //TIM3_CH2
GPIO_DECLARE(GPIO_PP1, PC04, VCONN_OFF)

//UUT_IF_CDP/QC
GPIO_DECLARE(GPIO_PP0, PC02, EN_CDP)
GPIO_DECLARE(GPIO_PP0, PB13, EN_VDP)
GPIO_DECLARE(GPIO_PP0, PC13, EN_VDN)
GPIO_DECLARE_WITH_ALIAS(GPIO_AOUT, PA04, DAC1, VDP)    //to vdp, *2
GPIO_DECLARE_WITH_ALIAS(GPIO_AOUT, PA05, DAC2, VDN)    //to vdn, *2

//UUT_IF_PD
GPIO_DECLARE(GPIO_PP0, PC00, EN_1K0)   //for vconn
GPIO_DECLARE(GPIO_PP0, PC05, EN_5K1)   //for cc
GPIO_DECLARE_INV(GPIO_PP0, PC01, EN_CCX)  //enable cc/vconn
GPIO_DECLARE(GPIO_PP0, PC03, EN_CC2) //select cc2 as cc(cc1 as vconn)
GPIO_DECLARE_WITH_ALIAS(GPIO_AIN, PA08, UCPD1_CC1, UUT_CC)
//GPIO_DECLARE(GPIO_DIN, PA08, UUT_CC)

//AIN
GPIO_DECLARE(GPIO_AIN, PA00, UUT_CC1)  //1M||1M
GPIO_DECLARE(GPIO_AIN, PA01, UUT_CC2)  //1M||1M
GPIO_DECLARE(GPIO_AIN, PA02, UUT_VDP)  //1M||1M
GPIO_DECLARE(GPIO_AIN, PA03, UUT_VDN)  //1M||1M
GPIO_DECLARE(GPIO_AIN, PA06, UUT_VDD)  //1M||100K
GPIO_DECLARE(GPIO_AIN, PA07, UUT_IVN)
GPIO_DECLARE(GPIO_AIN, PB00, UUT_IDD)

#if WITH_LCD == 1
const spi_bus_t *bsp_spi = &spi2;
lcd_t *bsp_lcd = NULL;
GPIO_DECLARE_AF1(GPIO_AFIN, PB02, LCD_MISO)
GPIO_DECLARE_AF5(GPIO_AFPP, PB10, LCD_SCLK)
GPIO_DECLARE_AF0(GPIO_AFPP, PB11, LCD_MOSI)

GPIO_DECLARE_WITH_ALIAS(GPIO_PP1, PB12, LCD_CSEL, LCD_CS#)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PC09, LCD_BLON, LCD_BL)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP1, PB09, LCD_NCMD, LCD_RS)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP1, PC10, LCD_NRST, LCD_RES#)
static int bsp_lcd_signal_idx = 0;
static int bsp_lcd_signal_timer = 0;
static const char *bsp_lcd_signals[] = {
	"VDD",
	"UD-",
	"UD+",
	"CC1",
	"CC2",
};

#endif

static const dac_ch_t bsp_dac_ch_list[] = {
	{.dacx = 0, .obuf=1, .gain=2.0, .name="VDP"},
	{.dacx = 1, .obuf=1, .gain=2.0, .name="VDN"},
};

static const dac_cfg_t bsp_dac_cfg = {
	.vref = 2.500,
	.ch_list = bsp_dac_ch_list,
	.nr_of_ch = sizeof(bsp_dac_ch_list) / sizeof(bsp_dac_ch_list[0]),
};

static const adc_ch_t bsp_adc_ch_list[] = {
	{.ainx = AIN00, .gain=2.0000, .name = "CC1"},
	{.ainx = AIN01, .gain=2.0000, .name = "CC2"},
	{.ainx = AIN02, .gain=2.0000, .name = "VDP"},
	{.ainx = AIN03, .gain=2.0000, .name = "VDN"},
	{.ainx = AIN06, .gain=11.000, .name = "VDD"},
	{.ainx = AIN07, .gain=0.4255, .name = "IVN"}, //i = v * 2 / 4.7R
	{.ainx = AIN08, .gain=4.0000, .name = "IDD"}, //i = v / G50 / 5e-3 = v * 100

	//{.ainx = AIN_TS,   .gain=1.00, .name = "TS"},
	{.ainx = AIN_1V2,  .gain=1.00, .name = "VREF_1V2"},
	//{.ainx = AIN_VBAT, .gain=3.00, .name = "VBAT"},
};

static const adc_cfg_t bsp_adc_cfg = {
	.vref = 2.500,
	.ibuf = 1,
	.gain = 1,
	.nr_of_ch = sizeof(bsp_adc_ch_list) / sizeof(bsp_adc_ch_list[0]),
	.ch_list = bsp_adc_ch_list,
};

static ucpd_bus_t bsp_ucpdx;
const ucpd_bus_t *bsp_ucpd = &bsp_ucpdx;
const dac_t *bsp_dac = &dac0;
const adc_t *bsp_adc = &adc0;
float bsp_scp_iset;
float bsp_scp_vtst;
int bsp_scp_time; //unit: mS
int bsp_scp_duty; //range: 0-1000

//vconn
float bsp_vconn_iset;
float bsp_vconn_itst;
float bsp_vconn_vtst;
int bsp_vconn_time; //unit: mS
int bsp_vconn_duty; //range: 0-1000

float bsp_vconn_read(void)
{
	return bsp_adc->read(
		gpio_get_fast(EN_CC2) ? "CC1" : "CC2"
	);
}

static int bsp_scp_on_clr(void)
{
	//bsp_stop_record();
	scope_stop();
	bsp_scp_vtst = bsp_adc->read("VDD");
	gpio_set_fast(SCP_OFF, 1);
	bsp_scp_set_curr(0.0);
	return 0;
}

static int bsp_vconn_on_clr(void)
{
	//bsp_stop_record();
	scope_stop();
	bsp_vconn_vtst = bsp_vconn_read();
	bsp_vconn_itst = bsp_adc->read("IVN");
	gpio_set_fast(VCONN_OFF, 1);
	bsp_vconn_set_curr(0.0);
	return 0;
}

int bsp_scp_set_time(int ms)
{
	bsp_scp_time = ms;
	return 0;
}

int bsp_vconn_set_time(int ms)
{
	bsp_vconn_time = ms;
	return 0;
}

int bsp_scp_set_curr(float i)
{
	int ecode = -1;
	int yes = bsp_scp_time && (i > 1e-3);
	sys_verify((i >= 0) && (i < BSP_SCP_IMAX));
	bsp_scp_iset = i;
	bsp_scp_duty = (int)(i * 1000 / BSP_SCP_IMAX);
	bsp_scp_pwm->set(bsp_scp_duty);
	if(yes) {
		gpio_set_fast(SCP_OFF, 0);
		bsp_scp_vtst = -1.0;
		sys_alarm(bsp_scp_time, bsp_scp_on_clr);
		{
			int depth;
			scope_prop_get(SCOPE_DEPTH, &depth);
			scope_prop_set(SCOPE_DTMS, bsp_scp_time/depth);

			scope_init();
			scope_probe("VDD");
			scope_probe("IDD");
			scope_start();
		}
	}

	ecode = 0;
error:
	return ecode;
}

int bsp_vconn_set_curr(float i)
{
	int ecode = -1;
	sys_verify((i >= 0) && (i < BSP_VCONN_IMAX));
	bsp_vconn_iset = i;
	bsp_vconn_duty = (int)(i * 1000 / BSP_VCONN_IMAX);
	bsp_vconn_pwm->set(bsp_vconn_duty);
	if(bsp_vconn_time && (i > 1e-3)) {
		gpio_set_fast(VCONN_OFF, 0);
		bsp_vconn_vtst = -1.0;
		bsp_vconn_itst = -1.0;
		sys_alarm(bsp_vconn_time, bsp_vconn_on_clr);
		{
			int depth;
			scope_prop_get(SCOPE_DEPTH, &depth);
			scope_prop_set(SCOPE_DTMS, bsp_vconn_time/depth);

			scope_init();
			scope_probe("IVN");
			gpio_get_fast(EN_CC2) ? "CC1" : "CC2",
			scope_start();
		}
	}

	ecode = 0;
error:
	return ecode;
}

int bsp_set_mode(trap_mode_t mode)
{
	int ecode = 0;
	switch(mode) {
	case TRAP_MODE_OFF:
		gpio_set_fast(EN_CDP, 1);
		gpio_set_fast(EN_VDP, 0);
		gpio_set_fast(EN_VDN, 0);
		gpio_set_fast(EN_CCX, 0);
		break;
	case TRAP_MODE_USB:
		gpio_set_fast(EN_CDP, 0);
		gpio_set_fast(EN_CCX, 0);
		break;
	case TRAP_MODE_PD1: //usb also work
		gpio_set_fast(EN_CDP, 0);
		gpio_set_fast(EN_CCX, 1);
		gpio_set_fast(EN_CC2, 0);
		break;
	case TRAP_MODE_PD2: //usb also work
		gpio_set_fast(EN_CDP, 0);
		gpio_set_fast(EN_CCX, 1);
		gpio_set_fast(EN_CC2, 1);
		break;
	case TRAP_MODE_CDP:
		gpio_set_fast(EN_CDP, 1);
		gpio_set_fast(EN_VDP, 1); //apply vdp, check vdn
		gpio_set_fast(EN_VDN, 0);
		gpio_set_fast(EN_CCX, 0);
		break;
	case TRAP_MODE_DCP:
	case TRAP_MODE_QC2:
	case TRAP_MODE_QC3:
		gpio_set_fast(EN_CDP, 1);
		gpio_set_fast(EN_VDP, 0); //apply vdn, check vdp
		gpio_set_fast(EN_VDN, 1);
		gpio_set_fast(EN_CCX, 0);
		break;
	default:
		ecode = -1;
	}

	return ecode;
}

#if 0
int bsp_set_cc(enum ucpd_pull cc_pull)
{
	switch(cc_pull) {
	case UCPD_PULL_RD: //sink
		gpio_set_fast(EN_5K1, 1);
		LL_SYSCFG_DisableDBATT(LL_SYSCFG_UCPD1_STROBE);
		break;
	case UCPD_PULL_OPEN:
		gpio_set_fast(EN_5K1, 0);
		LL_SYSCFG_DisableDBATT(LL_SYSCFG_UCPD1_STROBE);
		break;
	default:
		sys_assert(1 == 0);
	}
	return 0;
}
#endif

#define BSP_BGCOLOR_WAVE WH
#define BSP_BGCOLOR_INFO RGB(0xE0, 0xE0, 0xFF)

void bsp_trap_show_index(void)
{
	lcd_ioctl(bsp_lcd, LCD_IOCTL_FONT, (int) &font_asc28x14);
	lcd_ioctl(bsp_lcd, LCD_IOCTL_BGCOLOR, BSP_BGCOLOR_INFO);
	if(TRAP_INDEX_IS_VALID(can_idx)) {
		lcd_ioctl(bsp_lcd, LCD_IOCTL_FGCOLOR, GN);
		lcd_printf(bsp_lcd, 130, 40, "#%d", can_idx);
	}
	else {
		lcd_ioctl(bsp_lcd, LCD_IOCTL_FGCOLOR, RD);
		lcd_printf(bsp_lcd, 130, 40, "#%d", 0);
	}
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

void bsp_init(void)
{
	bsp_lcd = lcd_init_st7735s(bsp_spi, "LCD");
	lcd_ioctl(bsp_lcd, LCD_IOCTL_BGCOLOR, WH);
	lcd_ioctl(bsp_lcd, LCD_IOCTL_FGCOLOR, BK);

#if 0
	//show |
	lcd_line(bsp_lcd, 10, 10, 10, 70);
	lcd_line(bsp_lcd,  5, 15, 10, 10); // /
	lcd_line(bsp_lcd, 15, 15, 10, 10); // \
	//show -
	lcd_line(bsp_lcd, 10, 70, 110, 70);
	lcd_line(bsp_lcd, 105, 65, 110, 70); //'\'
	lcd_line(bsp_lcd, 105, 75, 110, 70); //'/'
#else
	lcd_ioctl(bsp_lcd, LCD_IOCTL_FONT, (int) &font_asc16x08);
	lcd_printf(bsp_lcd, 10, 16*1, "VDD: %4.1f", 0.0);
	lcd_printf(bsp_lcd, 10, 16*2, "UD-: %4.1f", 0.0);
	lcd_printf(bsp_lcd, 10, 16*3, "UD+: %4.1f", 0.0);
	lcd_printf(bsp_lcd, 10, 16*4, "CC1: %4.1f", 0.0);
	lcd_printf(bsp_lcd, 10, 16*5, "CC2: %4.1f", 0.0);
#endif

	rect_t r;
	lcd_get_screen(bsp_lcd, &r);
	r.x = 120; //160 * 3 / 4
	lcd_fill(bsp_lcd, &r, BSP_BGCOLOR_INFO);
	bsp_trap_show_index();

	#if 0
	{
		int w = 20;
		int h = 20;
		uint16_t *cube = sys_malloc(w*h*sizeof(uint16_t));
		int colors[] = {
			RGB565(255,0,0),
			RGB565(0,255,0),
			RGB565(0,0,255),
		};

		while(1) {
			for(int i = 0; i < 3; i ++) {
				sys_mdelay(1000);
				for(int k = 0; k < 400; k ++) cube[k] = colors[i];
				lcd_imgblt(bsp_lcd, 30, 30, 20, 20, cube);
			}
		}
	}
	#endif

	adc_cmd = bsp_adc;
	bsp_adc->init(&bsp_adc_cfg);
	dac_cmd = bsp_dac;
	bsp_dac->init(&bsp_dac_cfg);

	memcpy(bsp_ucpd, &ucpd1, sizeof(ucpd_bus_t));
	LL_SYSCFG_DisableDBATT(LL_SYSCFG_UCPD1_STROBE);
#if 0
	bsp_ucpd->set_cc = bsp_set_cc;
#endif
	bsp_ucpd = bsp_ucpd;
	bsp_ucpd->init(NULL);

	//note: max fpwm=64Mhz/1000=64Khz
	const pwm_cfg_t pwm_cfg = {.hz = 100000, .fs = 999};
	bsp_scp_pwm->init(&pwm_cfg);
	bsp_scp_set_time(100);
	bsp_scp_set_curr(0.0);

	bsp_vconn_pwm->init(&pwm_cfg);
	bsp_vconn_set_time(100);
	bsp_vconn_set_curr(0.0);

	//note: ucpd2 ccx are shared with canfd_tx/rx
	LL_SYSCFG_DisableDBATT(LL_SYSCFG_UCPD2_STROBE);
	can_cmd = bsp_can;
	can_cfg_t cfg = CAN_CFG_DEF;
	cfg.baud = CAN_BAUD;
	bsp_can->init(&cfg);
	bsp_cfg_can();

#if WITH_LCD == 1
	bsp_lcd_signal_idx = 0;
	bsp_lcd_signal_timer = time_get(100);
#endif
}

void bsp_update(void)
{
#if WITH_LCD == 1
	if(time_left(bsp_lcd_signal_timer) < 0) {
		bsp_lcd_signal_timer = time_get(100);
		float v = bsp_adc->read(bsp_lcd_signals[bsp_lcd_signal_idx]);

		lcd_ioctl(bsp_lcd, LCD_IOCTL_BGCOLOR, WH);
		lcd_ioctl(bsp_lcd, LCD_IOCTL_FGCOLOR, VT);
		lcd_ioctl(bsp_lcd, LCD_IOCTL_FONT, (int) &font_asc16x08);
		lcd_printf(bsp_lcd, 50, 16*(bsp_lcd_signal_idx + 1), "%5.2f", v);

		bsp_lcd_signal_idx ++;
		if(bsp_lcd_signal_idx >= 5)
			bsp_lcd_signal_idx = 0;
	}
#endif
}

#include "shell/cmd.h"
static int cmd_bsp_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"bsp trap [xxx]        set/get pdtrap index[1-6]\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_TRAP,
	};

	const char *cmd_list[] = {"trap"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_TRAP:
		if(argc > 2) {
			int index = 0;
			sys_verify(!xtoi(argv[2], &index));
			sys_verify(TRAP_INDEX_IS_VALID(index));
			can_idx = index;
			bsp_trap_show_index();
			nvm_save();
		}
		else {
			printf("<%+d, trap_index=%d\n", can_idx, can_idx);
			return 0;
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