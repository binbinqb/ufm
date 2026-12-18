/*
*	miaofng@2021-02-16 initial version
*/

#include "ulp/sys.h"
#include "ulp/adc.h"
#include "shell/cmd.h"

const adc_t *adc_cmd = NULL;

static void cmd_adc_dumps(void)
{
	const adc_cfg_t *cfg;
	adc_cmd->ioctl(ADC_IOCTL_GET_CONFIG, &cfg);
	if(!cfg) printf("<-1, adc not init!\n");
	else {
		const adc_ch_t *ch_list = cfg->ch_list;
		printf("------------ADC[%d]------------\n", cfg->nr_of_ch);
		for(int i = 0; i < cfg->nr_of_ch; i ++) {
			int ainx = ch_list[i].ainx & 0xFF;
			printf("%02d: {'ainx': %2d, 'gain':%6.3f, 'name':'%s'}\n",
				i, ainx,
				cfg->gain ? ch_list[i].gain :  1.0,
				ch_list[i].name
			);
		}
	}
}

static int cmd_adc_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"ADC LIST       dump all adc channels\n"
		"ADC INFO       show adc internal para info\n"
		"ADC VFB+       read adc ch-VFB+ voltage\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		if(adc_cmd) cmd_adc_dumps();
		return 0;
	}

	enum {
		CMD_LIST,
		CMD_INFO,
	};

	const char *cmd_list[] = {"LIST", "INFO"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_CNDS;
	sys_verify(adc_cmd != NULL);
	emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_LIST:
		cmd_adc_dumps();
		break;
	case CMD_INFO: {
			float vref;
			adc_cmd->ioctl(ADC_IOCTL_GET_VREF, &vref);
			cmd_return("{'vref':%.3f}", vref);
		}
	default:
		{
			const char *name = argv[1];
			int rank = adc_cmd->rank(name);
			sys_verify(rank >= 0);
			{
				const adc_cfg_t* ad_cfg;
				adc_cmd->ioctl(ADC_IOCTL_GET_CONFIG, &ad_cfg);
				float gain = 1.0;
				if(ad_cfg->gain) gain = ad_cfg->ch_list[rank].gain;

				int d = adc_cmd->read_fast(rank);
				float v = adc_cmd->read(name);
				#if CONFIG_CPU_STM8L == 1
				printf("<+0, {'ad':'0x%04X', 'mv':%04d, 'name':'%s'}\n", d, (int)(v*1000), name);
				#else
				printf("<+0, {'d':'0x%04X', 'v':%.6f, 'name':'%s', 'value':%.6f}\n",
					d, v/gain, name, v
				);
				#endif
				return 0;
			}
		}
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

const cmd_t cmd_adc = {"ADC", cmd_adc_func, "adc debug commands"};
DECLARE_SHELL_CMD(cmd_adc)

#if 0
#include "ulp/gpio.h"
GPIO_DECLARE(GPIO_AIN, PA02, RT1)
GPIO_DECLARE(GPIO_AIN, PA04, IFB#A)
GPIO_DECLARE(GPIO_AIN, PA05, IFB#B)
GPIO_DECLARE(GPIO_AIN, PA06, VFB)
GPIO_DECLARE(GPIO_AIN, PA07, VFB-)
GPIO_DECLARE(GPIO_AIN, PB00, VFB+)
GPIO_DECLARE(GPIO_AIN, PB11, RT2)

const adc_ch_t ch_list[] = {
	{.ainx = AIN02, .name = "RT1"},
	{.ainx = AIN04, .name = "IFB#A"},
	{.ainx = AIN05, .name = "IFB#B"},
	{.ainx = AIN06, .name = "VFB"},
	{.ainx = AIN07, .name = "VFB-"},
	{.ainx = AIN08, .name = "VFB+"},
	{.ainx = AIN18, .name = "RT2"},
};

const adc_cfg_t cfg = {
	.vref = 2.500,
	.ibuf = 1,
	.nr_of_ch = sizeof(ch_list) / sizeof(ch_list[0]),
	.ch_list = ch_list,
};

void __sys_ready(void)
{
	adc_cmd = &adc0;
	adc0.init(&cfg);
}
#endif
