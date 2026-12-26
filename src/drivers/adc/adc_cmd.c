/** @file adc_cmd.c
 * @brief Shell 查询 ADC 配置、扫描状态和通道电压。
 */
#include "adc_cvm0146.h"
#if CONFIG_LIB_SHELL == 1 && CONFIG_ADC_CMD == 1
#include "shell/cmd.h"

const adc_t *adc_cmd = NULL;

static void dump_channels(const adc_t *adc)
{
    const adc_cfg_t *cfg = adc->cfg;
    if (cfg == NULL) {
        printf("<-1, adc not init!\n");
    } else {
        const adc_ch_t *ch_list = cfg->ch_list;
        printf("------------ADC[%d]------------\n", cfg->nr_of_ch);
        for (int i = 0; i < cfg->nr_of_ch; i++) {
            float gain = 1.0f;
            if (cfg->gain) {
                gain = ch_list[i].gain;
            }
            int ainx = ch_list[i].ainx & 0xFF;
            printf("%02d: {'ainx': %2d, 'gain':%6.3f, 'name':'%s'}\n", i, ainx, gain,
                   ch_list[i].name);
        }
    }
}

static void cmd_adc_dumps(void)
{
#if CONFIG_DRIVER_ADC0 == 1 && CONFIG_DRIVER_ADC1 == 1
    printf("ADC0 ");
    dump_channels(&adc0);
    printf("ADC1 ");
    dump_channels(&adc1);
#else
    dump_channels(adc_cmd);
#endif
}

static void adc_mode(const adc_t *adc, unsigned index)
{
    if (adc->cfg == NULL) {
        printf("ADC%u not initialized\n", index);
        return;
    }
    if (adc->dma == NULL) {
        printf("ADC%u polling\n", index);
        return;
    }
    uint32_t scans;
    int status = adc_get_scans(adc, &scans);
    if (status != 0) {
        printf("ADC%u invalid status=%d\n", index, status);
        return;
    }
    printf("ADC%u DMA%u scans=%u\n", index, index, scans);
}

static int cmd_adc_func(int argc, char *argv[])
{
    const char *usage = {"usage:\n"
                         "ADC LIST       dump all adc channels\n"
                         "ADC INFO       show adc internal para info\n"
                         "ADC <name>     read channel voltage\n"};

    if (argc == 1) {
        printf("%s", usage);
        if (adc_cmd != NULL) {
            cmd_adc_dumps();
        }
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

    switch (cmd) {
    case CMD_LIST:
        cmd_adc_dumps();
        break;
    case CMD_INFO: {
#if CONFIG_DRIVER_ADC0 == 1
        adc_mode(&adc0, 0);
#endif
#if CONFIG_DRIVER_ADC1 == 1
        adc_mode(&adc1, 1);
#endif
        emsg = CMD_ERR_EXEC;
        sys_verify(adc_cmd->cfg != NULL);
        float vref = adc_cmd->cfg->vref;
        cmd_return("{'vref':%.3f}", vref);
    }
    default: {
        const char *name = argv[1];
        const adc_t *adc = adc_cmd;
        int rank = adc_rank(adc, name);
#if CONFIG_DRIVER_ADC0 == 1 && CONFIG_DRIVER_ADC1 == 1
        if (rank < 0) {
            if (adc == &adc0) {
                adc = &adc1;
            } else {
                adc = &adc0;
            }
            rank = adc_rank(adc, name);
        }
#endif
        sys_verify(rank >= 0);
        {
            const adc_cfg_t *ad_cfg = adc->cfg;
            float gain = 1.0f;
            if (ad_cfg->gain) {
                gain = ad_cfg->ch_list[rank].gain;
            }
            int d = adc_read_fast(adc, rank);
            emsg = CMD_ERR_EXEC;
            sys_verify(d >= 0);
            float pin_volts = ad_cfg->vref * ((float)d / 4096.0f);
            float v = pin_volts * gain;
            printf("<+0, {'d':'0x%04X', 'v':%.6f, 'name':'%s', 'value':%.6f}\n", d, pin_volts, name,
                   v);
            return 0;
        }
    }
    }

    emsg = CMD_ERR_NONE;

error:
    cmd_error(emsg);
}

DECLARE_CMD(cmd_adc) = {"ADC", cmd_adc_func, "adc debug commands"};
#endif
