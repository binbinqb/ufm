
/**
 * @file adc_evb_probe.inc
 * @brief 仅在隔离 EVB 工程中追加到 adc_cmd.c，不能编入产品。
 */
static int adc_probe(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    const adc_cfg_t *cfg = adc0.cfg;
    if (cfg == NULL || adc0.dma == NULL) {
        return -1;
    }

    /* 停止 ADC0 新触发，保留最后一次采样，检查过期数据能否被识别。 */
    uint32_t before = 0;
    uint32_t after = 0;
    uint32_t unchanged = 12345U;
    int first = adc_get_scans(&adc1, &before);
    PdbDrv_PdbDisable(adc0.pdb);
    mdelay(15);
    int stale = adc_read_fast(&adc0, 0);
    int scans = adc_get_scans(&adc0, &unchanged);
    int second = adc_get_scans(&adc1, &after);
    printf("stale=%d scans=%d out=%u adc1=%d/%d delta=%u\n",
           stale, scans, unchanged, first, second, after - before);

    int bad = adc_init(&adc0, NULL);
    int old = adc_read_fast(&adc0, 0);
    int retry = adc_init(&adc0, cfg);
    int raw = adc_read_fast(&adc0, 0);
    printf("bad=%d old=%d retry=%d raw=%d\n", bad, old, retry, raw);
    return 0;
}

DECLARE_CMD(cmd_adc_probe) = {"ADCTEST", adc_probe, "isolated ADC validation"};
