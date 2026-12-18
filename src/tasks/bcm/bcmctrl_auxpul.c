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
#include "bcmctrl.h"
#include <string.h>
#include "ulp/adc.h"
#include "common/dds.h"

#define WITH_DDS 0

GPIO_DECLARE(GPIO_PP0, PC15, LED_G)
GPIO_DECLARE(GPIO_PP0, PC14, LED_R)

#if CONFIG_CPU_CM32M10X == 1
GPIO_DECLARE_AF4(GPIO_AFPP, PA09, UART1_TX)
GPIO_DECLARE_AF4(GPIO_AFIN, PA10, UART1_RX)
#else
GPIO_DECLARE(GPIO_AFPP, PA09, UART1_TX)
GPIO_DECLARE(GPIO_AFIN, PA10, UART1_RX)
#endif

#if CONFIG_BOARD_ERP == 3784
GPIO_DECLARE(GPIO_PP0, PB13, EN_VBAT0)
GPIO_DECLARE(GPIO_PP0, PB14, EN_VBAT1)
GPIO_DECLARE(GPIO_PP0, PB15, EN_VBAT2)
#else
GPIO_DECLARE_INV(GPIO_PP0, PB13, EN_VBAT0)
GPIO_DECLARE_INV(GPIO_PP0, PB14, EN_VBAT1)
GPIO_DECLARE_INV(GPIO_PP0, PB15, EN_VBAT2)
#endif

GPIO_DECLARE(GPIO_AIN, PA02, VBAT0_VFB)
GPIO_DECLARE(GPIO_AIN, PA01, VBAT1_VFB)
GPIO_DECLARE(GPIO_AIN, PA00, VBAT2_VFB)

/* Once the DAC channel is enabled, the corresponding GPIO pin
is automatically connected to the DAC converter. In order to avoid
parasitic consumption, the GPIO pin should be configured in analog */
GPIO_DECLARE(GPIO_DIN, PA04, PULSE_DAC)

static const adc_ch_t bcm_adc_ch_list[] = {
	{.ainx = AIN03, .name = "VBAT0_VFB"},
	{.ainx = AIN02, .name = "VBAT1_VFB"},
	{.ainx = AIN01, .name = "VBAT2_VFB"},

#if CONFIG_CPU_CM32M10X == 1
	{.ainx = AIN_1V2,   .name = "VREF_1V20"},
	{.ainx = AIN_2V048, .name = "VREF_2048"},
	{.ainx = AIN_TS,    .name = "TS"},
#endif
#if CONFIG_CPU_CH32F20X == 1
	{.ainx = AIN_TS,    .name = "TS"},
	{.ainx = AIN_1V2,   .name = "VREF_1V20"},
#endif
};

static const adc_cfg_t bcm_adc_cfg = {
	.vref = 2.500,
	.ibuf = 1,
	.nr_of_ch = sizeof(bcm_adc_ch_list) / sizeof(bcm_adc_ch_list[0]),
	.ch_list = bcm_adc_ch_list,
};

static const adc_t *bcm_adc = &adc0;

#if WITH_DDS == 1
static dds_t *bcm_dds;
#define BCM_AWG_SIZE 256
static uint16_t bcm_awg[BCM_AWG_SIZE];

static void bcm_init_awg(void)
{
	TIM_TimeBaseInitType TIM_TimeBaseStructure;
	RCC_EnableAPB1PeriphClk(RCC_APB1_PERIPH_TIM4, ENABLE); // RCC_APB2_PERIPH_TIM8
	TIM_InitTimBaseStruct(&TIM_TimeBaseStructure);
	TIM_TimeBaseStructure.Period    = 53;
	TIM_TimeBaseStructure.Prescaler = 0x0;
	TIM_TimeBaseStructure.ClkDiv    = 0x0;
	TIM_TimeBaseStructure.CntMode   = TIM_CNT_MODE_UP;
	TIM_InitTimeBase(TIM4, &TIM_TimeBaseStructure);
	TIM_SelectOutputTrig(TIM4, TIM_TRGO_SRC_UPDATE);

	DAC_InitType DAC_InitStructure;
	DAC_ClearStruct(&DAC_InitStructure);
	DAC_DeInit();
	RCC_EnableAPB1PeriphClk(RCC_APB1_PERIPH_DAC, ENABLE);
	DAC_InitStructure.Trigger      = DAC_TRG_T4_TRGO;
	DAC_InitStructure.WaveGen      = DAC_WAVEGEN_NONE;
	DAC_InitStructure.BufferOutput = DAC_BUFFOUTPUT_DISABLE;
	DAC_Init(&DAC_InitStructure);

	#define DMA_CHx DMA_CH8
	DMA_InitType DMA_InitStructure;
	RCC_EnableAHBPeriphClk(RCC_AHB_PERIPH_DMA, ENABLE);
	DMA_DeInit(DMA_CHx);
	DMA_InitStructure.PeriphAddr     = 0x40007408;
	DMA_InitStructure.MemAddr        = (uint32_t) &bcm_awg;
	DMA_InitStructure.Direction      = DMA_DIR_PERIPH_DST;
	DMA_InitStructure.BufSize        = BCM_AWG_SIZE;
	DMA_InitStructure.PeriphInc      = DMA_PERIPH_INC_DISABLE;
	DMA_InitStructure.DMA_MemoryInc  = DMA_MEM_INC_ENABLE;
	DMA_InitStructure.PeriphDataSize = DMA_PERIPH_DATA_SIZE_HALFWORD;
	DMA_InitStructure.MemDataSize    = DMA_MemoryDataSize_HalfWord;
	DMA_InitStructure.CircularMode   = DMA_MODE_CIRCULAR;
	DMA_InitStructure.Priority       = DMA_PRIORITY_HIGH;
	DMA_InitStructure.Mem2Mem        = DMA_M2M_DISABLE;
	DMA_Init(DMA_CHx, &DMA_InitStructure);
	DMA_RequestRemap(DMA_REMAP_DAC1, DMA, DMA_CHx, ENABLE);
	DMA_ConfigInt(DMA_CHx, DMA_INT_TXC | DMA_INT_HTX, ENABLE);
	DMA_EnableChannel(DMA_CHx, ENABLE);

	NVIC_InitType NVIC_InitStructure = {0};
	NVIC_InitStructure.NVIC_IRQChannel = DMA_Channel8_IRQn;
	NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = SYS_PRIORITY_DEF;
	NVIC_InitStructure.NVIC_IRQChannelSubPriority = SYS_PRIORITY_DEF;
	NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
	NVIC_Init(&NVIC_InitStructure);

	DAC_Enable(ENABLE);
	DAC_DmaEnable(ENABLE);
	TIM_Enable(TIM4, ENABLE);
}

void DMA_Channel8_IRQHandler(void)
{
	int half_sz = BCM_AWG_SIZE >> 1;
	uint16_t *half_1st =  &bcm_awg[0];
	uint16_t *half_2nd =  &bcm_awg[half_sz];
	uint16_t *half = NULL;

	if(DMA_GetIntStatus(DMA_INT_TXC8, DMA)) {
		DMA_ClrIntPendingBit(DMA_INT_TXC8, DMA);
		half = half_2nd;
	}

	if(DMA_GetIntStatus(DMA_INT_HTX8, DMA)) {
		DMA_ClrIntPendingBit(DMA_INT_HTX8, DMA);
		half = half_1st;
	}

	if(half) {
		dds_play(bcm_dds, half, half_sz);
	}
}
#endif

static void bcm_init(void)
{
	cmd_opt_prefix("aux3_");
	shell_prompt(NULL, "aux3# ");

#if WITH_DDS == 1
	bcm_dds = dds_init(16384, 12, NULL);
	sys_assert(!dds_generate(bcm_dds, DDS_SIN));
	sys_assert(!dds_play_option(bcm_dds, DDS_VREF, 2.500));
	sys_assert(!dds_play_option(bcm_dds, DDS_GAIN, 2.000));
	sys_assert(!dds_play_option(bcm_dds, DDS_VAMP, 2.500));
	sys_assert(!dds_play_option(bcm_dds, DDS_VOFS, 1.25));
	sys_assert(!dds_play_option(bcm_dds, DDS_FS, 1.0E6f));
	sys_assert(!dds_play_option(bcm_dds, DDS_FO, 1.0E3f));
	dds_play(bcm_dds, bcm_awg, BCM_AWG_SIZE);
	bcm_init_awg();
#endif

	adc_cmd = bcm_adc;
	bcm_adc->init(&bcm_adc_cfg);
}

static void bcm_update(void)
{
}

/*do not response in case cmd is not send to us
to avoid conflict with other slave mcus
*/
int cmd_na_func(int argc, char *argv[])
{
	if(cmd_has_prefix(argv[0])) {
		cmd_error(CMD_ERR_NCMD);
	}
	return 0;
}

int main(void)
{
	sys_init();
	shell_mute(NULL);
	//shell_prompt(NULL, "irc_hv# ");
	bcm_init();
	__enable_interrupt();
	while(1) {
		sys_update();
		bcm_update();
	}
}

#include "shell/cmd.h"
static int cmd_bcm_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"bcm poweroff           power-down all outputs\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_POFF,
	};

	const char *cmd_list[] = {"poweroff"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_POFF:
		gpio_set_fast(EN_VBAT0, 0);
		gpio_set_fast(EN_VBAT1, 0);
		gpio_set_fast(EN_VBAT2, 0);
		if(argc > 2) //do not echo back
			return 0;

		break;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_bcm = {"bcm", cmd_bcm_func, "bcm debug cmds"};
DECLARE_SHELL_CMD(cmd_bcm)
