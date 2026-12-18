/**
 *  hpcard_bsp.c
 *  miaofng@2019-06-20 initial version
 *
 *  irq_list:
 *  - IRQ_CHRG    wake-up, then do nothing
 *  - IRQ_SW      wake-up, then do nothing
 *  - IRQ_NFC     wake-up, then reset the mcu
 *
 */

#include "ulp/sys.h"
#include "shell/cmd.h"
#include "shell/shell.h"
#include "hpcard.h"
#include "bsp.h"
#include "nfc.h"
#include "ulp/led.h"
#include "ulp/gpio.h"
#include "lis3dh.h"
#include <string.h>
#include "nrf.h"

#define AUTO_CLR 1

static time_t bsp_vbat_timer = 0;
static time_t bsp_wake_timer = 0; //for adc wake-up
static time_t bsp_warn_timer = 0; //for motor use
static time_t bsp_chrg_timer = 0; //for charger detection

static const hpcard_config_t hpcard_config_def = {
	.key = NFC_KEY_VDBG,
	.cksum = NFC_KEY_VDBG,
	.option = NFC_OPT_MEMS | NFC_OPT_ARST | NFC_OPT_EPWR,

	.cid = 0x0000, //cid 0 is for debug purpose
	.mhz = HPOS_24G_FREQ,
	.kps = HPOS_24G_KBPS,
	.dbm = HPOS_24G_PDBM,

	.tms = HPCARD_TMS,
	.qms = HPCARD_QMS,

	.vbat_samp_s = 60,
	.vbat_min = 36,
	.vbat_max = 42,

	.alarm_ms = 3000,
	.warn_ms = HPCARD_WMS,

	.motionless_s = 180,
	.baselost_s = 180,

	.ch_list = {
		HPOS_HOP_CH0,
		HPOS_HOP_CH1,
		HPOS_HOP_CH2,
		HPOS_HOP_CH3,
	},

	.move_min_mG = 200,
	.move_min_mS = 0,
	.fall_max_mG = 372,
	.fall_min_mS = 450,
};

//gpios
GPIO_DECLARE(GPIO_OD1, PE0, LED_R)
#define LED_ERR_Y() GPIOE->ODR &= ~0x01
#define LED_ERR_N() GPIOE->ODR |= 0x01

//PE1/TIM1_CH2N
GPIO_DECLARE(GPIO_PP1, PE1, LED_G) //led
#define LED_SYS_Y() GPIOE->ODR &= ~0x02
#define LED_SYS_N() GPIOE->ODR |= 0x02

//PE2/TIM1_CH3N
#if CONFIG_BOARD_ERP >= 3562
GPIO_DECLARE(GPIO_PP1, PE2, LED_B) //led
#define LED_B_Y() GPIOE->ODR &= ~0x04
#define LED_B_N() GPIOE->ODR |= 0x04
#endif

#if CONFIG_BOARD_ERP < 3360
GPIO_DECLARE(GPIO_PP0, PE2, EN_MOTOR)
#define MOTOR_IS_WORKING() (GPIOE->ODR & (1 << 2))
#define MOTOR_Y() GPIOE->ODR |= (1 << 2)
#define MOTOR_N() GPIOE->ODR &= ~ (1 << 2)
#else
GPIO_DECLARE(GPIO_PP0, PD4, EN_MOTOR)
#define MOTOR_IS_WORKING() (GPIOE->ODR & (1 << 4))
#define MOTOR_Y() GPIOD->ODR |= (1 << 4)
#define MOTOR_N() GPIOD->ODR &= ~ (1 << 4)
#endif

//VBAT
#if CONFIG_BOARD_ERP < 3360
GPIO_DECLARE(GPIO_AIN, PD6, VBAT_FB) //ADC1_IN8
GPIO_DECLARE(GPIO_PP0, PD7, VBAT_SAMP) //vbat measurement
#define VBAT_SAMP_Y() GPIOD->ODR |= (1 << 7)
#define VBAT_SAMP_N() GPIOD->ODR &= ~ (1 << 7)
#else
GPIO_DECLARE(GPIO_AIN, PD5, VBAT_FB) //ADC1_IN9
GPIO_DECLARE(GPIO_PP0, PD6, VBAT_SAMP) //vbat measurement
#define VBAT_SAMP_Y() GPIOD->ODR |= (1 << 6)
#define VBAT_SAMP_N() GPIOD->ODR &= ~ (1 << 6)
#endif

//wake-up by alarm switch
GPIO_DECLARE(GPIO_QPU, PE7, IRQ_SW)
#define KEY_IS_PRESSED() ((GPIOE->IDR & (1 << 7)) == 0)
INTERRUPT_HANDLER(EXTI7_IRQHandler, 15)
{
	EXTI_ClearITPendingBit(EXTI_IT_Pin7);
}

//wake-up by NFC
#if CONFIG_WITH_NFC == 1
GPIO_DECLARE(GPIO_QPU, PF0, IRQ_NFC)
#define NFC_IS_BUSY() ((GPIOF->IDR & (1 << 0)) == 0)
INTERRUPT_HANDLER(EXTI0_IRQHandler, 8)
{
	EXTI_ClearITPendingBit(EXTI_IT_Pin0);

	/* WIP/BUSY
	_____    7mS   _____________    7mS   ______
	     |________|             |________|
		 ↑                      ↑
	    irq(mcu reset ..)      irq(mcu reset ..)

	note: nfc reader should not write block too fast!
	while(NFC_IS_BUSY());
	*/

	//reset
	WWDG->CR |= 0x80;
	WWDG->CR &= ~0x40;
}
#endif

#if CONFIG_WITH_CHRG == 1
GPIO_DECLARE(GPIO_QPD, PB1, IRQ_CHRG)
#define IS_CHARGING() ((GPIOB->IDR & (1 << 1)) ? 1 : 0)
INTERRUPT_HANDLER(EXTI1_IRQHandler, 9)
{
	EXTI_ClearITPendingBit(EXTI_IT_Pin1);
}
#endif

void __sys_init(void)
{
	//all unused port init = low level output
	GPIOA->CR1 = 0XFF; GPIOA->DDR = 0xFF; GPIOA->ODR = 0X00;
	GPIOB->CR1 = 0XFF; GPIOB->DDR = 0xFF; GPIOB->ODR = 0X00;
	GPIOC->CR1 = 0XFF; GPIOC->DDR = 0xFF; GPIOC->ODR = 0X00;
	GPIOD->CR1 = 0XFF; GPIOD->DDR = 0xFF; GPIOD->ODR = 0X00;
	GPIOE->CR1 = 0XFF; GPIOE->DDR = 0xFF; GPIOE->ODR = 0X00;
	GPIOF->CR1 = 0XFF; GPIOF->DDR = 0xFF; GPIOF->ODR = 0X00;
}

int bsp_on_halt_enter(void)
{
	int reject = bsp_wake_timer ? 1 : 0;
	return reject;
}

void bsp_on_halt_exit(void)
{
}

void led_hwSetStatus(led_t led, led_status_t status){
	switch(led) {
	case LED_G:
		if(status == LED_ON) LED_SYS_Y();
		else LED_SYS_N();
		break;
	case LED_R:
		if(status == LED_ON) LED_ERR_Y();
		else LED_ERR_N();
		break;
	case LED_B:
		if(status == LED_ON) LED_B_Y();
		else LED_B_N();
		break;
	default:
		break;
	}
};

static uint8_t led_red_is_on = 0;
static time_t led_red_timer = 0;
static char bsp_led_req_mask = 0;

void bsp_led(bsp_led_src_t req_src, char yes)
{
	if(yes) bsp_led_req_mask |= (char) req_src;
	else bsp_led_req_mask &= ~ (char) req_src;

	uint8_t g_yes = 0;
	uint8_t b_yes = 0;

	if(hpcard_vbat_is_low()) {
		if(bsp_led_req_mask & BSP_LED_SRC_NRF) b_yes = 1;
		if(bsp_led_req_mask & BSP_LED_SRC_KEY) g_yes = 1;
	}
	else {
		if(bsp_led_req_mask & BSP_LED_SRC_NRF) g_yes = 1;
		if(bsp_led_req_mask & BSP_LED_SRC_KEY) g_yes = 1;
	}

	if(g_yes) LED_SYS_Y();
	else LED_SYS_N();

#if CONFIG_BOARD_ERP >= 3562
	if(b_yes) LED_B_Y();
	else LED_B_N();
#endif
}

static void bsp_led_update(void)
{
	if(bsp_led_req_mask & BSP_LED_SRC_FALL) {
		LED_ERR_Y();
		led_red_is_on = 1;
	}
	else {
		if(bsp_led_req_mask & (BSP_LED_SRC_ALM | BSP_LED_SRC_MTL)) {
			if(led_red_timer == 0) {
				LED_ERR_Y();
				led_red_is_on = 1;
				led_red_timer = time_get(100);
			}
		}
		else {
			LED_ERR_N();
			led_red_is_on = 0;
			led_red_timer = 0;
		}
	}

	if(led_red_timer) {
		if(time_left(led_red_timer) < 0) {
			if(led_red_is_on) {
				led_red_timer = time_get(900);
				LED_ERR_N();
				led_red_is_on = 0;
			}
			else {
				led_red_timer = time_get(100);
				LED_ERR_Y();
				led_red_is_on = 1;
			}
		}
	}
}

//wake-up by charger
static void bsp_charger_update(void)
{
#if CONFIG_WITH_CHRG == 1
	if(IS_CHARGING()) {
		bsp_chrg_timer = time_get(500);
	}

	if(bsp_chrg_timer) {
		if(time_left(bsp_chrg_timer) < 0) {
			bsp_chrg_timer = 0;
		}
	}
#endif
}

char bsp_charger_exist(void)
{
	bsp_charger_update();
	return (bsp_chrg_timer != 0) ? 1 : 0;
}

static time_t bsp_key_timer;
static int16_t bsp_key_pressed_ms;

static void bsp_key_update(void)
{
	int16_t ms = - time_left(bsp_key_timer);
	bsp_key_timer = time_get(0);
	char pressed = KEY_IS_PRESSED();
	if(pressed) {
		bsp_key_pressed_ms += ms;
		if(bsp_key_pressed_ms >= hpcard_config.alarm_ms) {
			bsp_key_pressed_ms = hpcard_config.alarm_ms;
			bsp_led(BSP_LED_SRC_KEY, 0);
			bsp_led(BSP_LED_SRC_FALL, 0);
			bsp_led(BSP_LED_SRC_ALM, 1);
		}
		else {
			bsp_led(BSP_LED_SRC_KEY, 1);
		}
	}
	else {
		bsp_led(BSP_LED_SRC_KEY, 0);
		if(bsp_key_pressed_ms) {
			bsp_key_pressed_ms -= ms;
			if(bsp_key_pressed_ms < 0) {
				bsp_key_pressed_ms = 0;
#if AUTO_CLR == 1
				bsp_alarm_clr();
#endif
			}
		}
	}
}

void bsp_alarm_clr(void)
{
	char alarm_y = bsp_alarm_get();
	bsp_led(BSP_LED_SRC_ALM, 0);
	bsp_key_pressed_ms = 0;
	if(alarm_y) {
		if(hpcard_config.option & NFC_OPT_ARST) {
			WWDG->CR |= 0x80;
			WWDG->CR &= ~0x40;
		}
	}
}

char bsp_alarm_get(void)
{
	return (bsp_led_req_mask & BSP_LED_SRC_ALM) ? 1 : 0;
}

static time_t motion_timer = 0;
static uint16_t motionless_counter = 0;
static void bsp_mems_update(void)
{
	if((hpcard_config.option & NFC_OPT_MEMS) == 0)
		return;

#if CONFIG_WITH_MEMS == 1
	if(motion_timer == 0) motion_timer = time_get(1000);
	else {
		if(time_left(motion_timer) < 0) {
			motion_timer = time_get(1000);
			if(lis_has_freefall()) {
				bsp_led(BSP_LED_SRC_FALL, 1);
			}

			//detect charger 1st to avoid MTL error when charging
			if(bsp_charger_exist() == 0) {
				if(lis_has_motion()) {
					motionless_counter = 0;
					bsp_led(BSP_LED_SRC_MTL, 0);
				}
				else {
					motionless_counter ++;
					if(motionless_counter >= hpcard_config.motionless_s) {
						motionless_counter = hpcard_config.motionless_s;
						bsp_led(BSP_LED_SRC_MTL, 1);
					}
				}
			}
		}
	}
#endif
}

char bsp_motionless_get(void)
{
	return (bsp_led_req_mask & BSP_LED_SRC_MTL) ? 1 : 0;
}

char bsp_freefall_get(void)
{
	return (bsp_led_req_mask & BSP_LED_SRC_FALL) ? 1 : 0;
}

static void bsp_warn_update(void)
{
	if(bsp_warn_timer && (time_left(bsp_warn_timer) < 0)) {
		bsp_warn_timer = 0;
		MOTOR_N();
	}
}

void bsp_warn(void)
{
	if(bsp_warn_timer) { //to avoid error trig
		MOTOR_Y();
	}
	bsp_warn_timer = time_get(hpcard_config.warn_ms);
}

char bsp_warn_get(void)
{
	//return (bsp_warn_timer != 0) ? 1 : 0;
	return MOTOR_IS_WORKING() ? 1 : 0;
}

static void bsp_adc_wakeup(void)
{
	CLK_PeripheralClockConfig(CLK_Peripheral_ADC1, ENABLE);
	ADC_Init(ADC1, ADC_ConversionMode_Single, ADC_Resolution_12Bit, ADC_Prescaler_1);
	ADC_Cmd(ADC1, ENABLE);
	ADC_VrefintCmd(ENABLE);
}

static void bsp_adc_halt(void)
{
	ADC_DeInit(ADC1);
	CLK_PeripheralClockConfig(CLK_Peripheral_ADC1, DISABLE);
}

static uint16_t bsp_vdda_get(void)
{
	ADC_ChannelCmd(ADC1, ADC_Channel_Vrefint, ENABLE);
	ADC_SamplingTimeConfig(ADC1, ADC_Group_FastChannels, ADC_SamplingTime_24Cycles);

	ADC_ClearFlag(ADC1, ADC_FLAG_EOC);
	ADC_SoftwareStartConv(ADC1);
	while(!ADC_GetFlagStatus(ADC1, ADC_FLAG_EOC));
	ADC_ChannelCmd(ADC1, ADC_Channel_Vrefint, DISABLE);

	uint32_t trim = 0x0600 | (* (uint8_t *)0x4910);
	uint32_t vref = (trim * 3000) >> 12; //unit: mV
	uint16_t data = ADC_GetConversionValue(ADC1);
	uint16_t vdda = (vref << 12) / data; //unit: mV
	return vdda;
}

static uint16_t bsp_vbat_get(uint32_t vref)
{
	ADC_SamplingTimeConfig(ADC1, ADC_Group_SlowChannels, ADC_SamplingTime_24Cycles);
	VBAT_SAMP_Y();
#if CONFIG_BOARD_ERP < 3360
	ADC_ChannelCmd(ADC1, ADC_Channel_8, ENABLE);
#else
	ADC_ChannelCmd(ADC1, ADC_Channel_9, ENABLE);
#endif

	ADC_ClearFlag(ADC1, ADC_FLAG_EOC);
	ADC_SoftwareStartConv(ADC1);
	while(!ADC_GetFlagStatus(ADC1, ADC_FLAG_EOC));
	VBAT_SAMP_N();

	uint16_t data = ADC_GetConversionValue(ADC1);
	uint16_t vbat = (vref * data) >> (12 - 2); //unit: mV
	return vbat;
}

static void bsp_vbat_update(void)
{
	if(bsp_wake_timer && (time_left(bsp_wake_timer) < 0)) {
		bsp_wake_timer = 0;
		uint16_t vdda = bsp_vdda_get();
		uint16_t vbat = bsp_vbat_get(vdda);
		debug_printf("vdda = %d mV, vbat = %d mV\n", vdda, vbat);
		hpcard_status.vbat = (uint8_t)((vbat + 50) / 100);
		bsp_adc_halt();
	}

	if((bsp_vbat_timer == 0) || (time_left(bsp_vbat_timer) < 0)) {
		int32_t interval = hpcard_config.vbat_samp_s;
		bsp_vbat_timer = time_get(interval * 1000);
		bsp_adc_wakeup();
		bsp_wake_timer = time_get(30); //ADC_Tidle = 20mS
	}
}

static uint8_t bsp_nfc_cksum(const void *data, int bytes)
{
	uint8_t *p = (uint8_t *) data;
	uint8_t sum = 0;
	while(bytes -- > 0) sum += *p ++;
	return sum;
}

/*nfc write status needs about 1mS From Scope*/
void bsp_nfc_status_update(void)
{
	hpcard_status_t bsp_nfc_status;
	nfc_init();
	nfc_usr_rd(NFC_ADDR_STATUS, (uint8_t *)&bsp_nfc_status, sizeof(bsp_nfc_status));
	nfc_halt();

	hpcard_status.key = NFC_KEY_V1P1;
	hpcard_status.cksum = 0;
	uint8_t cksum = bsp_nfc_cksum(&hpcard_status, sizeof(hpcard_status));
	hpcard_status.cksum = 256 - cksum;

#if CONFIG_WITH_NFC == 1
	//write to nfc?
	uint32_t new = *(uint32_t *) &hpcard_status;
	uint32_t old = *(uint32_t *) &bsp_nfc_status;
	if(new != old) {
		nfc_init();
		nfc_usr_wr(NFC_ADDR_STATUS, &hpcard_status, sizeof(hpcard_status));
		nfc_halt();
		//memcpy(&bsp_nfc_status, &hpcard_status, sizeof(bsp_nfc_status));
	}
#endif
}

static void bsp_nfc_init(void)
{
	hpcard_status.ecode = E_OK;

#if CONFIG_WITH_NFC == 1
	uint8_t nfc_cfg_byte = 0x00;
	nfc_init();
	nfc_sys_rd(2320, &nfc_cfg_byte, 1);
	nfc_usr_rd(NFC_ADDR_CONFIG, (uint8_t *)&hpcard_config, sizeof(hpcard_config));
	nfc_halt();

	//auto enable energe harvesting and RF_WIP
	if((nfc_cfg_byte & 0x0F) != 0x08) {
		/* x x x x RF_WIP/BUSY EH_OFF EH_CFG1 EH_CFG0
		- When bit 3 of the Configuration byte is set to 1, the RF WIP/BUSY pin
		is configured in RF Write in progress mode
		- in order for RF_WIP work, energe harvesting must enabled! or VCC has no power
		- RF_WIP pulse width is about 7mS
		*/
		nfc_cfg_byte &= 0xF0;
		nfc_cfg_byte |= 0x08;
		nfc_init();
		nfc_sys_wr(2320, &nfc_cfg_byte, 1);
		nfc_halt();
	}

	switch(hpcard_config.key) {
	case NFC_KEY_V1P1:
		if(bsp_nfc_cksum(&hpcard_config, sizeof(hpcard_config)) != 0) {
			memcpy(&hpcard_config, &hpcard_config_def, sizeof(hpcard_config));
			hpcard_status.ecode |= E_CFG_CKSUM;
		}
		break;

	case NFC_KEY_EMPT: //empty card
		hpcard_status.ecode |= E_CFG_KEY;
		memcpy(&hpcard_config, &hpcard_config_def, sizeof(hpcard_config));
		nfc_init();
		nfc_usr_wr(NFC_ADDR_CONFIG, &hpcard_config, sizeof(hpcard_config));
		nfc_halt();
		break;

	case NFC_KEY_VDBG:
		hpcard_status.ecode |= E_CFG_KEY;
		if(hpcard_config.cksum != NFC_KEY_VDBG) {
			//it is not a real debug card, para is not reliable, load default
			memcpy(&hpcard_config, &hpcard_config_def, sizeof(hpcard_config));
		}
		break;

	default:
		hpcard_status.ecode |= E_CFG_KEY;
		memcpy(&hpcard_config, &hpcard_config_def, sizeof(hpcard_config));
		break;
	}

	//cid is legal?
	if((hpcard_config.cid <= 0) || (hpcard_config.cid > 8191)) {
		hpcard_status.ecode |= E_CFG_CID;
	}

	bsp_nfc_status_update();
#endif
}

/*do not call time related functions
because irq is disabled*/
void bsp_init(void)
{
	bsp_led_req_mask = 0;
	bsp_key_timer = 0;
	bsp_vbat_timer = 0;
	bsp_wake_timer = 0;
	bsp_warn_timer = 0;
	bsp_chrg_timer = 0;

	if(1){//!bsp_charger_exist()) {
		led_off(LED_R);
		led_off(LED_G);
		led_off(LED_B);

		led_on(LED_R);
		mdelay(3000);
		led_off(LED_R);

		led_on(LED_G);
		mdelay(3000);
		led_off(LED_G);

		led_on(LED_B);
		mdelay(3000);
		led_off(LED_B);
	}

	led_off(LED_SYS);
	led_on(LED_ERR);
	//led_flash(LED_SYS);

	if(hpcard_config.option & NFC_OPT_IWDG) {
#if CONFIG_WITH_WDG == 1
	IWDG->KR = 0xCC; //Enable IWDG
	IWDG->KR = 0x55; //unlock write protection of PR & RLR
	IWDG->PR = 0x06; //T = LSI(38KHZ) * 256 = 6.737mS
	IWDG->RLR = 200; //6.377mS * 200 = 1.2S
	IWDG->KR = 0xAA;

	//IWDG_HALT = 1(IWDG Stopped in Halt/Active-halt Mode)
	if(1) {
		/* OPT3 @ 0x004808
		X X X X WWDG_HALT WWDG_HW IWDG_HALT IWDG_HW */
		uint8_t opt_val = *(const uint8_t *) 0x004808;
		if((opt_val & 0x02) == 0x00) {
			opt_val |= 0x02;
			FLASH_Unlock(FLASH_MemType_Data);
			FLASH_EraseOptionByte(0x004808);
			FLASH_ProgramOptionByte(0x004808, opt_val);
			FLASH_Lock(FLASH_MemType_Data);
		}
	}
#endif
	}

	//default configuration
	//hpcard_bind = ; //??????
	hpcard_status.vbat = 3600/100;
	memcpy(&hpcard_config, &hpcard_config_def, sizeof(hpcard_config));

	//load configuration from nfc
	bsp_nfc_init();

	if(hpcard_config.option & NFC_OPT_MEMS) {
#if CONFIG_WITH_MEMS == 1
		lis_init(LIS_SCALE_02G, LIS_ODR_100HZ);
#endif
	}

	//nrf hw init
	//nrf_init(8, NRF_ARD_4000uS);
	nrf_init(1, NRF_ARD_1000uS);
	nrf_config(NRF_CH(hpcard_config.mhz), NRF_DBM(hpcard_config.dbm), NRF_KPS(hpcard_config.kps));
	nrf_config_addr(NRF_PIPE_TX0, HPOS_24G_ADDR, HPOS_24G_ALEN);
	nrf_config_addr(NRF_PIPE_RX0, HPOS_24G_ADDR, HPOS_24G_ALEN);

	//to measure vbat asap
	bsp_vbat_timer = time_get(-10);
	bsp_vbat_update();
}

void bsp_update(void)
{
#if 0
	static time_t timer = 0;
	lis_data_t data;
	lis_bus_init();
	lis_read(&data);
	lis_bus_halt();

	printf("x = %04dmG, y = %04dmG, z = %04dmG\n", data.x, data.y, data.z);
	if(data.z < 100) timer = time_get(1000);
	if(timer) {
		if(time_left(timer) < 0)
			while(1);
	}
#endif

	bsp_key_update();
	bsp_vbat_update();
	bsp_mems_update();
	bsp_warn_update();
	bsp_led_update();
	bsp_charger_update();
	bsp_nfc_status_update();

#if CONFIG_WITH_WDG == 1
	IWDG->KR = 0xAA; //update WDT
#endif
}

/*
int cmd_xxx_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"halt		cpu=active-halt-with-rtc mode\n"
		"mhz x		change freq to x Mhz\n"
		"dbm 0		change RF dbm 0/-6/-12/-18\n"
		"kps n		change RF n-kbps 2000/1000/250\n"
	};

	int show_usage = (argc > 0) ? 1 : 0;
	if(argc == 1) {
		if(!strcmp(argv[0], "halt")) {
			CLK_HaltConfig(CLK_Halt_FastWakeup,ENABLE); //HSI = after wakeup
			PWR_FastWakeUpCmd(ENABLE);
			PWR_UltraLowPowerCmd(ENABLE);
			CLK_HSICmd(DISABLE);
			__halt();
			show_usage = 0;
		}
	}

	if(argc == 2) {
		int para = atoi(argv[1]);
		if(!strcmp(argv[0], "mhz")) {
			//FLASH_Unlock(FLASH_MemType_Data);
			hpcard_mhz = para;
			//FLASH_WaitForLastOperation(FLASH_MemType_Data);
			//FLASH_Lock(FLASH_MemType_Data);
			show_usage = 0;
		}
		if(!strcmp(argv[0], "kps")) {
			//FLASH_Unlock(FLASH_MemType_Data);
			hpcard_kps = para;
			//FLASH_WaitForLastOperation(FLASH_MemType_Data);
			//FLASH_Lock(FLASH_MemType_Data);
			show_usage = 0;
		}
		if(!strcmp(argv[0], "dbm")) {
			//FLASH_Unlock(FLASH_MemType_Data);
			hpcard_dbm = para;
			//FLASH_WaitForLastOperation(FLASH_MemType_Data);
			//FLASH_Lock(FLASH_MemType_Data);
			show_usage = 0;
		}
	}

	if(show_usage) {
		printf("hpcard_mhz = %d\n", hpcard_mhz);
		printf("hpcard_kps = %d\n", hpcard_kps);
		printf("hpcard_dbm = %d\n", hpcard_dbm);
		printf(usage);
	}
	return 0;
}
*/
