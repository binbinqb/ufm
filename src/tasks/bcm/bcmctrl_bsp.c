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
#include "bcm.h"
#include "bcmctrl.h"
#include "ulp/adc.h"

#include "ch32f20x_gpio.h"
#include "ch32f20x_exti.h"
#include "ch32f20x_misc.h"
#include "ch32f20x_can.h"

const adc_t *bsp_adc = &adc0;
const pwm_bus_t  *bsp_pwm = &pwm43;
const can_bus_t  *bsp_can = &can1;
const uart_bus_t *bsp_aux = &uart7;

static float bsp_load_iset = 0.0;
static int bsp_load_v_is_good = 0;

const char * const bsp_instr_names[] = BCM_INSTR_NAMES;
const uart_bus_t *const bsp_instr_list[] = {
	&uart2, /*dmm*/
	&uart3, /*dps*/
	&uart4, /*eld*/
};

#define BAUD_IS_VALID(baud) ((baud >= 1200) && (baud <= 921600))
static int bsp_instr_bauds[] __nvm = {
	BSP_BAUD_DMM, /*dmm*/
	BSP_BAUD_DPS, /*dps*/
	BSP_BAUD_ELD, /*eld*/
};

static hc595_t bsp_hc595;
static uint8_t bsp_hc595_image[3];

GPIO_DECLARE(GPIO_PP0, PD15, LED_R)
GPIO_DECLARE(GPIO_PP0, PD14, LED_G)

GPIO_DECLARE(GPIO_AFPP, PA09, UART1_TX)
GPIO_DECLARE(GPIO_IPU , PA10, UART1_RX)

GPIO_DECLARE_WITH_ALIAS(GPIO_AFPP, PA02, UART2_TX, DMM_TX)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU , PA03, UART2_RX, DMM_RX)

GPIO_DECLARE_WITH_ALIAS(GPIO_AFPP, PB10, UART3_TX, DPS_TX)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU , PB11, UART3_RX, DPS_RX)

GPIO_DECLARE_WITH_ALIAS(GPIO_AFPP, PC10, UART4_TX, ELD_TX)
GPIO_DECLARE_WITH_ALIAS(GPIO_IPU , PC11, UART4_RX, ELD_RX)

GPIO_DECLARE(GPIO_AFPP, PC02, UART7_TX)
GPIO_DECLARE(GPIO_IPU , PC03, UART7_RX)

GPIO_DECLARE(GPIO_AFPP, PA12, CAN_TX)
GPIO_DECLARE(GPIO_AFIN, PA11, CAN_RX)

GPIO_DECLARE(GPIO_AFPP, PB13, RLY_SCLK)
GPIO_DECLARE(GPIO_AFPP, PB15, RLY_MOSI)
GPIO_DECLARE(GPIO_PP1 , PD08, RLY_NOEN)
GPIO_DECLARE(GPIO_PP1 , PD09, RLY_NRST)
GPIO_DECLARE(GPIO_PP0 , PB12, RLY_CSEL)

//can matrix
GPIO_DECLARE(GPIO_PP0, PD03, EN_CAN_ATO1)
GPIO_DECLARE(GPIO_PP0, PD05, EN_CAN_ATO2)
GPIO_DECLARE(GPIO_PP0, PD07, EN_CAN_ATO3)
GPIO_DECLARE(GPIO_PP0, PD04, EN_CAN_BTO1)
GPIO_DECLARE(GPIO_PP0, PD06, EN_CAN_BTO2)
GPIO_DECLARE(GPIO_PP0, PB03, EN_CAN_BTO3)

//lin matrix
GPIO_DECLARE(GPIO_PP0, PB05, EN_LIN1)
GPIO_DECLARE(GPIO_PP0, PB04, EN_LIN2)
GPIO_DECLARE(GPIO_PP0, PB09, EN_LIN3)
GPIO_DECLARE(GPIO_PP0, PE00, EN_LIN4)

//misc
GPIO_DECLARE(GPIO_PP0, PE01, EN_PULSE)
GPIO_DECLARE(GPIO_PP0, PE02, EN_BUSH)
GPIO_DECLARE(GPIO_PP0, PE03, EN_BUSL)

//aux mcu ctrl
GPIO_DECLARE(GPIO_PP0, PE04, MCU1_BOOT)
GPIO_DECLARE(GPIO_PP0, PE05, MCU2_BOOT)
GPIO_DECLARE(GPIO_PP0, PC13, MCU3_BOOT)
GPIO_DECLARE(GPIO_PP0, PE06, MCUX_NRST)

//ain
GPIO_DECLARE(GPIO_AIN, PA00, RIDX)

//is
GPIO_DECLARE(GPIO_PP0 , PA04, EN_IS) //IS_Y
GPIO_DECLARE(GPIO_AFPP, PB08, IS_PWM)
GPIO_DECLARE(GPIO_AIN , PA01, IS_IFB)
GPIO_DECLARE(GPIO_AFIN, PA06, IS_FREQ)
GPIO_DECLARE(GPIO_AFIN, PA07, IS_DUTY)
GPIO_DECLARE(GPIO_DIN , PC04, IS_GOOD) //PG

//vbat current measure config
GPIO_DECLARE(GPIO_PP0, PE07, IMEN_VBAT2)
GPIO_DECLARE(GPIO_PP0, PE08, IMEN_VBAT1)
GPIO_DECLARE(GPIO_PP0, PE09, IMEN_VBAT0)
GPIO_DECLARE(GPIO_PP0, PE10, IMEN_VBATX)

//probe
GPIO_DECLARE_EX(GPIO_PP0, HC595#0:Q0, K00, PROBE_KBUS , bcm_on_set_gpio_PROBEx)
GPIO_DECLARE_EX(GPIO_PP0, HC595#0:Q1, K01, PROBE_ABUS , bcm_on_set_gpio_PROBEx)
GPIO_DECLARE_EX(GPIO_PP0, HC595#0:Q2, K02, PROBE_VBATX, bcm_on_set_gpio_PROBEx)
GPIO_DECLARE_EX(GPIO_PP0, HC595#0:Q3, K03, PROBE_VBUS , bcm_on_set_gpio_PROBEx)
GPIO_DECLARE_EX(GPIO_PP0, HC595#0:Q4, K04, PROBE_GBUS , bcm_on_set_gpio_PROBEx)
GPIO_DECLARE_EX(GPIO_PP0, HC595#0:Q5, K05, PROBE_PULSE, bcm_on_set_gpio_PROBEx)
GPIO_DECLARE_EX(GPIO_PP0, HC595#0:Q6, K06, PROBE_BUSHL, bcm_on_set_gpio_PROBEx)
GPIO_DECLARE_EX(GPIO_PP0, HC595#0:Q7, K07, PROBE_LIN3 , bcm_on_set_gpio_PROBEx)

GPIO_DECLARE_EX(GPIO_PP0, HC595#1:Q0, K08, PROBE_LIN4 , bcm_on_set_gpio_PROBEx)
GPIO_DECLARE_EX(GPIO_PP0, HC595#1:Q1, K09, PROBE_CAN3-, bcm_on_set_gpio_PROBEx)
GPIO_DECLARE_EX(GPIO_PP0, HC595#1:Q2, K10, PROBE_CAN3+, bcm_on_set_gpio_PROBEx)
GPIO_DECLARE_EX(GPIO_PP0, HC595#1:Q3, K11, PROBE_CAN2-, bcm_on_set_gpio_PROBEx)
GPIO_DECLARE_EX(GPIO_PP0, HC595#1:Q4, K12, PROBE_CAN2+, bcm_on_set_gpio_PROBEx)
GPIO_DECLARE_EX(GPIO_PP0, HC595#1:Q5, K13, PROBE_CAN1-, bcm_on_set_gpio_PROBEx)
GPIO_DECLARE_EX(GPIO_PP0, HC595#1:Q6, K14, PROBE_CAN1+, bcm_on_set_gpio_PROBEx)
GPIO_DECLARE_EX(GPIO_PP0, HC595#1:Q7, K15, PROBE_LIN1 , bcm_on_set_gpio_PROBEx)

GPIO_DECLARE_EX(GPIO_PP0, HC595#2:Q0, K16, PROBE_LIN2 , bcm_on_set_gpio_PROBEx)

/*ASR => FRONT_PANEL_I/F
J8.1    NRST        +3V3(jump to +3V3)
J8.2    BOOT0       BOOT0
J8.3    ASR_+5V     LED_EXT_R
J8.4    UART5_RX    BOOT0(jump to J8.2, ch32's boot0 has no GPIO function)
J8.5    GND         GND
J8.6    UART5_TX    LED_EXT_G
*/
GPIO_DECLARE_WITH_ALIAS(GPIO_IPD, PD02, BOOT0    , UART5_RX)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PD01, LED_EXT_G, ASR_5V)
GPIO_DECLARE_WITH_ALIAS(GPIO_PP0, PC12, LED_EXT_R, UART5_TX)

static const adc_ch_t bsp_adc_ch_list[] = {
	{.ainx = AIN00, .gain=1.000, .name = "IDX"},
	{.ainx = AIN01, .gain=0.125, .name = "VIS"}, //i = v/G8/1R

//	{.ainx = AIN_1V2,  .gain=1.00, .name = "1V2"},
};

static const adc_cfg_t bsp_adc_cfg = {
	.vref = 2.500,
	.ibuf = 1,
	.gain = 1,
	.nr_of_ch = sizeof(bsp_adc_ch_list) / sizeof(bsp_adc_ch_list[0]),
	.ch_list = bsp_adc_ch_list,
};

#define KEY_UPDAE_MS 10
#define KEY_DEBOUNCE_MS 100

static struct {
	uint32_t debounce_ms : 10; //range: 0-1024mS, for debounce purpose
	uint32_t pressed : 1;
	time_t pressed_time; //1st time pressed
} bsp_key;

static int bsp_key_status_update(void)
{
	int yes = gpio_get_fast(BOOT0);
	if(yes) {
		if(bsp_key.debounce_ms < KEY_DEBOUNCE_MS) bsp_key.debounce_ms += KEY_UPDAE_MS;
		else { //pressed now?
			if(!bsp_key.pressed) {
				bsp_key.pressed_time = time_get(0);
				bsp_key.pressed = 1;
			}
		}
	}
	else {
		if(bsp_key.debounce_ms > KEY_UPDAE_MS) bsp_key.debounce_ms -= KEY_UPDAE_MS;
		else { //released now?
			if(bsp_key.pressed) {
				bsp_key.pressed = 0;
				bsp_key.pressed_time = 0;
			}
		}
	}

	return KEY_UPDAE_MS;
}

/*return 0 in case of not pressed,
else return mS in pressed state*/
int bsp_key_is_pressed(void)
{
	int ms = bsp_key.pressed ? time_expired(bsp_key.pressed_time) : 0;
	return ms;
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
		{.cid = CAN_ID_ESTOP, .msk = 0x7FF},
		{.cid = CAN_ID_xRPT, .msk = 0x700},
		{.cid = CAN_ID_xACK, .msk = 0x7F0},
	};

	return bsp_can->filt(filter_list,
		sizeof(filter_list)/sizeof(filter_list[0])
	);
}

void bsp_init(void)
{
	//GPIO_PinRemapConfig(GPIO_Remap1_CAN1, ENABLE);
	hc595_out_enable(&bsp_hc595, 1);

	can_cfg_t cfg = CAN_CFG_DEF;
	cfg.baud = BCM_CAN_BAUD;
	bsp_can->init(&cfg);
	bsp_cfg_can();

	adc_cmd = bsp_adc;
	bsp_adc->init(&bsp_adc_cfg);
	const pwm_cfg_t pwm_cfg = {.hz = 100000, .fs = 999};
	bsp_pwm->init(&pwm_cfg);
	bsp_pwm->set(400);

	uart_init(bsp_aux, 115200, NULL);
	for(int instr = 0; instr < NR_OF_INSTR; instr ++) {
		int baud = bsp_instr_bauds[instr];
		baud = nvm_is_null() ? 115200 : baud;
		baud = BAUD_IS_VALID(baud) ? baud : 115200;
		uart_init(bsp_instr_list[instr], baud, NULL);
	}
	sys_alarm(KEY_UPDAE_MS, bsp_key_status_update);
}

int bsp_load_set(float i)
{
	int duty = (int)(i * 1000 / BSP_LOAD_IMAX);
	bsp_pwm->set(duty);
	gpio_set_fast(EN_IS, (duty > 0) ? 1 : 0);
	return 0;
}

void bsp_update(void)
{
	int v_is_good = gpio_get_fast(IS_GOOD);
	if(v_is_good != bsp_load_v_is_good) {
		bsp_load_v_is_good = v_is_good;
		if(bsp_load_v_is_good) {
			bsp_load_set(bsp_load_iset);
		}
		else {
			bsp_load_set(0);
		}
	}
}

#include "shell/cmd.h"
static int cmd_bsp_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"bsp baud DMM 115200      config baud of DMM/DPS/ELD\n"
		"bsp load [A]            get/set on board eload_IS=xxA\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_BAUD,
		CMD_LOAD,
	};

	static const char *cmd_list[] = {"baud", "load"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;
	int instr, baud;

	switch(cmd) {
	case CMD_BAUD:
		instr = BCM_INSTR_INVALID;
		if(argc >= 3) {
			instr = in_list_str(argv[2], bsp_instr_names, NR_OF_INSTR);
			sys_verify(instr >= 0);
		}

		if(argc > 3) { //set
			sys_verify(!xtoi(argv[3], &baud));
			sys_verify(BAUD_IS_VALID(baud));
			if(baud != bsp_instr_bauds[instr]) {
				//baud changed
				bsp_instr_bauds[instr] = baud;
				nvm_save();
				uart_init(bsp_instr_list[instr], baud, NULL);
			}
		}
		else { //get
			if(instr != BCM_INSTR_INVALID) {
				printf("<%+d, BAUD_%s\n",
					bsp_instr_bauds[instr],
					bsp_instr_names[instr]
				);
			}
			else {
				printf("<+0, {'%s':%d, '%s':%d, '%s':%d}\n",
					bsp_instr_names[BCM_DMM], bsp_instr_bauds[BCM_DMM],
					bsp_instr_names[BCM_DPS], bsp_instr_bauds[BCM_DPS],
					bsp_instr_names[BCM_ELD], bsp_instr_bauds[BCM_ELD]
				);
			}
			return 0;
		}
		break;
	case CMD_LOAD:
		if(argc > 2) {
			float i;
			sys_verify(sscanf(argv[2], "%f", &i) == 1);
			sys_verify((i >= 0) && (i <= BSP_LOAD_IMAX));
			bsp_load_iset = i;
			bsp_load_set(i);
			break;
		}

		printf("<+0, {'iget': %.4f, 'iset': %.4f, 'busy':%d, 'good':%d}\n",
			bsp_adc->read("VIS"),
			bsp_load_iset,
			gpio_get_fast(EN_IS),
			bsp_load_v_is_good
		);
		return 0;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_bsp = {"bsp", cmd_bsp_func, "bsp debug cmds"};
DECLARE_SHELL_CMD(cmd_bsp)
