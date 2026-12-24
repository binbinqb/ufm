/*
 *	miaofng@2021-02-16 initial version
 */

#include "shell/cmd.h"
#include "ulp/adc.h"
#include "ulp/sys.h"


const adc_t *adc_cmd = NULL;

static void dump_channels(const adc_t *adc) {
  const adc_cfg_t *cfg;
  adc->ioctl(ADC_IOCTL_GET_CONFIG, &cfg);
  if (!cfg)
    printf("<-1, adc not init!\n");
  else {
    const adc_ch_t *ch_list = cfg->ch_list;
    printf("------------ADC[%d]------------\n", cfg->nr_of_ch);
    for (int i = 0; i < cfg->nr_of_ch; i++) {
      int ainx = ch_list[i].ainx & 0xFF;
      printf("%02d: {'ainx': %2d, 'gain':%6.3f, 'name':'%s'}\n", i, ainx,
             cfg->gain ? ch_list[i].gain : 1.0, ch_list[i].name);
    }
  }
}

static void cmd_adc_dumps(void) {
#if CONFIG_CPU_CVM0146 == 1 && CONFIG_DRIVER_ADC0 == 1 &&                      \
    CONFIG_DRIVER_ADC1 == 1
  printf("ADC0 ");
  dump_channels(&adc0);
  printf("ADC1 ");
  dump_channels(&adc1);
#else
  dump_channels(adc_cmd);
#endif
}

#if CONFIG_CPU_CVM0146 == 1
static void adc_mode(const adc_t *adc, unsigned index) {
  uint32_t scans;
  if (adc->ioctl(ADC_IOCTL_GET_DMA_SCANS, &scans))
    printf("ADC%u polling\n", index);
  else
    printf("ADC%u DMA%u scans=%u\n", index, index, scans);
}
#endif

static int cmd_adc_func(int argc, char *argv[]) {
  const char *usage = {"usage:\n"
                       "ADC LIST       dump all adc channels\n"
                       "ADC INFO       show adc internal para info\n"
                       "ADC <name>     read channel voltage\n"};

  if (argc == 1) {
    printf("%s", usage);
    if (adc_cmd)
      cmd_adc_dumps();
    return 0;
  }

  enum {
    CMD_LIST,
    CMD_INFO,
  };

  const char *cmd_list[] = {"LIST", "INFO"};
  int cmd =
      in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
  const char *emsg = CMD_ERR_CNDS;
  sys_verify(adc_cmd != NULL);
  emsg = CMD_ERR_PARA;

  switch (cmd) {
  case CMD_LIST:
    cmd_adc_dumps();
    break;
  case CMD_INFO: {
    float vref;
#if CONFIG_CPU_CVM0146 == 1
#if CONFIG_DRIVER_ADC0 == 1
    adc_mode(&adc0, 0);
#endif
#if CONFIG_DRIVER_ADC1 == 1
    adc_mode(&adc1, 1);
#endif
#endif
    sys_verify(!adc_cmd->ioctl(ADC_IOCTL_GET_VREF, &vref));
    cmd_return("{'vref':%.3f}", vref);
  }
  default: {
    const char *name = argv[1];
    const adc_t *adc = adc_cmd;
    int rank = adc->rank(name);
#if CONFIG_CPU_CVM0146 == 1 && CONFIG_DRIVER_ADC0 == 1 &&                      \
    CONFIG_DRIVER_ADC1 == 1
    if (rank < 0) {
      adc = adc == &adc0 ? &adc1 : &adc0;
      rank = adc->rank(name);
    }
#endif
    sys_verify(rank >= 0);
    {
      const adc_cfg_t *ad_cfg;
      adc->ioctl(ADC_IOCTL_GET_CONFIG, &ad_cfg);
      float gain = 1.0;
      if (ad_cfg->gain)
        gain = ad_cfg->ch_list[rank].gain;

      int d = adc->read_fast(rank);
#if CONFIG_CPU_CVM0146 == 1
      emsg = CMD_ERR_EXEC;
      sys_verify(d >= 0);
      float v = ad_cfg->vref * d / 4096.0f * gain;
#else
      float v = adc->read(name);
#endif
#if CONFIG_CPU_STM8L == 1
      printf("<+0, {'ad':'0x%04X', 'mv':%04d, 'name':'%s'}\n", d,
             (int)(v * 1000), name);
#else
      printf("<+0, {'d':'0x%04X', 'v':%.6f, 'name':'%s', 'value':%.6f}\n", d,
             v / gain, name, v);
#endif
      return 0;
    }
  }
  }

  emsg = CMD_ERR_NONE;

error:
  cmd_error(emsg);
}

DECLARE_CMD(cmd_adc) = {"ADC", cmd_adc_func, "adc debug commands"};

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
