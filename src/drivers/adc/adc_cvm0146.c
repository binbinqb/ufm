/**
 * @file adc_cvm0146.c
 * @brief 直接操作 ADC 实例。前台负责配置和读取，中断只记录扫描进度。
 */
#include <float.h>
#include "adc_cvm0146.h"
#include <string.h>

/* 毫秒时基异常时也能退出等待。循环上限只用于兜底，不作计时依据。 */
#define ADC_WAIT_LIMIT 1000000U
#define ADC_POLL_MS 5U

#if CONFIG_ADC0_DMA == 1 || CONFIG_ADC1_DMA == 1
#define CVM_ADC_DMA 1
#define SCAN_HZ 1000U
#define STALE_MS 10U

void cvm_adc_dma_irq(cvm_adc_dma_t *dma)
{
    EDmaRegType *edma = cvm_mcu.edmaDrv.edmaReg;
    if ((edma->INT & (1U << dma->channel)) == 0U) {
        return;
    }
    EDmaReg_ClearIntStatusFlag(edma, dma->channel);
    dma->sampled_ms = time_now_ms();
    ++dma->scans;
    dma->valid = true;
}

static void dma_stop(adc_t *dev)
{
    cvm_adc_dma_t *dma = dev->dma;
    NVIC_DisableIRQ(dma->irq);
    PdbDrv_PdbDisable(dev->pdb);
    EDmaDrv_StopChannel(&cvm_mcu.edmaDrv, dma->channel);
    EDmaReg_ClearIntStatusFlag(cvm_mcu.edmaDrv.edmaReg, dma->channel);
    NVIC_ClearPendingIRQ(dma->irq);
    dma->valid = false;
}

/* 先确认通道归属。失败清理只停本实例，不能停另一组 ADC。 */
static int dma_setup(adc_t *dev, unsigned count)
{
    static EDmaDrv_StateType controller;
    EDmaDrvType *edma = &cvm_mcu.edmaDrv;
    cvm_adc_dma_t *dma = dev->dma;
    if (!edma->dmaState) {
        ClockDrv_ModuleClkConfigType clk = {.gating = true};
        EDmaDrv_ModuleConfigType module;
        if (!ClockDrv_ConfigureClock(&cvm_mcu.clockDrv, CLOCKDRV_DMA_MUX, &clk)) {
            return ADC_HW_ERROR;
        }
        EDmaDrv_GetDefaultConfigure(&module);
        if (EDmaDrv_Configure(edma, &controller, &module) != STATUS_SUCCESS) {
            return ADC_HW_ERROR;
        }
    }
    EDmaDrv_ChnStateType *owner = edma->dmaState->chnState[dma->channel];
    if (owner && owner != &dma->state) {
        return ADC_HW_ERROR;
    }
    dma_stop(dev);
    EDmaReg_ClearErrorIntStatusFlag(edma->edmaReg, dma->channel);
    dma->scans = 0;
    EDmaDrv_ChannelConfigType channel;
    EDmaDrv_GetDefaultChannelConfigure(&channel);
    channel.chnConfig = dma->channel;
    channel.source = dma->request;
    if (EDmaDrv_ChannelInit(edma, &dma->state, &channel) != STATUS_SUCCESS) {
        dma_stop(dev);
        return ADC_HW_ERROR;
    }

    /* 每次转换搬一个结果。扫完整组后，源地址和目标地址都回到第 0 项。 */
    EDmaDrv_LoopTransferConfigType loop = {.majorLoopIterationCount = count};
    int32_t rewind = -(int32_t)(count * sizeof(uint32_t));
    EDmaDrv_TransferConfigType transfer = {
        .srcAddr = (uint32_t)&dev->adc->adcReg->R[0],
        .destAddr = (uint32_t)dma->samples,
        .srcDestTransferSize = EDMADRV_TRANSFER_SIZE_4B,
        .srcOffset = 4,
        .destOffset = 4,
        .srcLastAddrAdjust = rewind,
        .destLastAddrAdjust = rewind,
        .minorByteTransferCount = 4,
        .hardClrDone = true,
        .interruptEnable = true,
        .loopTransferConfig = &loop,
    };
    if (EDmaDrv_ConfigLoopTransfer(edma, dma->channel, &transfer) != STATUS_SUCCESS) {
        dma_stop(dev);
        return ADC_HW_ERROR;
    }
    EDmaDrv_DisableRequestsOnTransferComplete(edma, dma->channel, false);
    NVIC_SetPriority(dma->irq, SYS_PRIORITY_DEF);
    NVIC_EnableIRQ(dma->irq);
    if (EDmaDrv_StartChannel(edma, dma->channel) != STATUS_SUCCESS) {
        dma_stop(dev);
        return ADC_HW_ERROR;
    }
    return 0;
}

static int dma_status(const adc_t *dev)
{
    const cvm_adc_dma_t *dma = dev->dma;
    if (EDmaReg_GetChannelErrorStatusFlag(cvm_mcu.edmaDrv.edmaReg, dma->channel)) {
        return ADC_HW_ERROR;
    }
    if (PdbDrv_GetChnErr(dev->pdb, PDBDRV_CHANNEL0) != 0U) {
        return ADC_HW_ERROR;
    }
    if (!dma->valid) {
        return ADC_TIMEOUT;
    }
    uint32_t sampled_ms = dma->sampled_ms;
    if (time_now_ms() - sampled_ms >= STALE_MS) {
        return ADC_TIMEOUT;
    }
    return 0;
}
#endif

static bool config_valid(const adc_cfg_t *cfg)
{
    if (cfg == NULL || cfg->ch_list == NULL) {
        return false;
    }
    if (cfg->nr_of_ch == 0U || cfg->nr_of_ch > ADCDRV_CHANNEL_NUM) {
        return false;
    }
    if (!(cfg->vref > 0.0f && cfg->vref <= FLT_MAX)) {
        return false;
    }
    for (unsigned i = 0; i < cfg->nr_of_ch; ++i) {
        const adc_ch_t *ch = &cfg->ch_list[i];
        if (ch->name == NULL || *ch->name == '\0') {
            return false;
        }
        if (ch->ainx > AIN23) {
            return false;
        }
        if (cfg->gain && !(ch->gain > 0.0f && ch->gain <= FLT_MAX)) {
            return false;
        }
        for (unsigned j = 0; j < i; ++j) {
            if (strcmp(ch->name, cfg->ch_list[j].name) == 0) {
                return false;
            }
        }
    }
    return true;
}

int adc_init(adc_t *dev, const adc_cfg_t *cfg)
{
    if (dev == NULL) {
        return ADC_ERROR;
    }
    /* 重新初始化失败时，旧配置和旧采样不能继续对外有效。 */
#if CVM_ADC_DMA == 1
    if (dev->dma != NULL && dev->cfg != NULL) {
        dma_stop(dev);
    }
#endif
    dev->cfg = NULL;
    if (!config_valid(cfg)) {
        return ADC_ERROR;
    }
    if (dev->dma != NULL && cfg->nr_of_ch > PDBDRV_PRE_CH_NUMBER) {
        return ADC_ERROR;
    }

    ClockDrv_ModuleClkConfigType clock = {.gating = true, .source = CLOCKDRV_PLL, .div = 4};
    if (!ClockDrv_ConfigureClock(&cvm_mcu.clockDrv, dev->adc_clock, &clock)) {
        return ADC_HW_ERROR;
    }
    if (!ClockDrv_ConfigureClock(&cvm_mcu.clockDrv, dev->pdb_clock, &clock)) {
        return ADC_HW_ERROR;
    }
    PdbDrv_PdbDisable(dev->pdb);
    PdbDrv_ClrChnErr(dev->pdb, PDBDRV_CHANNEL0);

    AdcDrv_ConfigType adc = {0};
    AdcDrv_GetDefaultConfig(&adc);
    adc.conversionMode = ADCDRV_CONVERSION_12BIT;
    adc.avgEnable = true;
    adc.avgSamplesSel = ADCDRV_AVERAGE_32;
    adc.continuousMode = ADCDRV_ONESHOT;
    adc.sampleLen = 24;
#if CVM_ADC_DMA == 1
    if (dev->dma != NULL) {
        adc.dmaEnable = true;
        for (unsigned i = 0; i < cfg->nr_of_ch; ++i) {
            adc.chnCfg[i].chnSel = (AdcDrv_InChnType)cfg->ch_list[i].ainx;
        }
    }
#endif
    AdcDrv_Configure(dev->adc, &adc);

    /* 轮询只用槽 0。DMA 按通道表顺序逐个触发，每毫秒扫一组。 */
    PdbDrv_ConfigType pdb = {0};
    PdbDrv_GetDefaultConfig(&pdb);
    pdb.cMode = PDBDRV_CONT_ONE_SHOT;
    pdb.trgInSel = PDBDRV_TRGSEL_TRGGER_SOFTWARE;
    pdb.dlyCfg.modCnt = 64;
    pdb.preTrgCfg.mode[0][0] = PDBDRV_PRETRG_DELAY_MODE;
#if CVM_ADC_DMA == 1
    if (dev->dma != NULL) {
        uint32_t hz;
        if (!ClockDrv_GetFreq(&cvm_mcu.clockDrv, dev->pdb_clock, &hz)) {
            return ADC_HW_ERROR;
        }
        unsigned ticks = hz / 8 / SCAN_HZ;
        if (ticks < cfg->nr_of_ch || ticks > 65535U) {
            return ADC_HW_ERROR;
        }
        if (dma_setup(dev, cfg->nr_of_ch) != 0) {
            return ADC_HW_ERROR;
        }
        pdb.cMode = PDBDRV_CONT_CONTINUOUS;
        pdb.prescalerFactor = PDBDRV_PRESCALER_8MULT;
        pdb.dlyCfg.modCnt = ticks - 1;
        for (unsigned i = 0; i < cfg->nr_of_ch; ++i) {
            pdb.preTrgCfg.mode[0][i] = PDBDRV_PRETRG_DELAY_MODE;
            pdb.dlyCfg.dlyCnt[0][i] = ticks * i / cfg->nr_of_ch;
        }
    }
#endif
    PdbDrv_Configure(dev->pdb, &pdb);
    PdbDrv_EnablePdb(dev->pdb);
#if CVM_ADC_DMA == 1
    if (dev->dma != NULL) {
        PdbDrv_SwtrigCmd(dev->pdb);
        /* 启动请求成功不代表已有样本。必须看到第一组完成中断。 */
        uint32_t start_ms = time_now_ms();
        unsigned remaining = ADC_WAIT_LIMIT;
        while (!dev->dma->valid) {
            if (time_now_ms() - start_ms >= STALE_MS || remaining == 0U) {
                dma_stop(dev);
                return ADC_TIMEOUT;
            }
            --remaining;
        }
        int status = dma_status(dev);
        if (status != 0) {
            dma_stop(dev);
            return status;
        }
    }
#endif
    dev->cfg = cfg;
    return 0;
}

int adc_rank(const adc_t *dev, const char *name)
{
    if (dev == NULL || dev->cfg == NULL || name == NULL) {
        return ADC_ERROR;
    }
    for (unsigned i = 0; i < dev->cfg->nr_of_ch; ++i) {
        if (strcmp(dev->cfg->ch_list[i].name, name) == 0) {
            return (int)i;
        }
    }
    return ADC_ERROR;
}

int adc_get_scans(const adc_t *dev, uint32_t *scans)
{
    if (dev == NULL || scans == NULL) {
        return ADC_ERROR;
    }
    if (dev->cfg == NULL || dev->dma == NULL) {
        return ADC_ERROR;
    }
#if CVM_ADC_DMA == 1
    int status = dma_status(dev);
    if (status != 0) {
        return status;
    }
    *scans = dev->dma->scans;
    return 0;
#else
    return ADC_ERROR;
#endif
}

int adc_read_fast(const adc_t *dev, int rank)
{
    if (dev == NULL || dev->cfg == NULL) {
        return ADC_ERROR;
    }
    if (rank < 0 || rank >= dev->cfg->nr_of_ch) {
        return ADC_ERROR;
    }
#if CVM_ADC_DMA == 1
    if (dev->dma != NULL) {
        int status = dma_status(dev);
        if (status != 0) {
            return status;
        }
        return (int)(dev->dma->samples[rank] & 0xfffU);
    }
#endif
    AdcDrv_ConfigureChn(dev->adc, 0, (AdcDrv_InChnType)dev->cfg->ch_list[rank].ainx);
    PdbDrv_SwtrigCmd(dev->pdb);
    uint32_t start_ms = time_now_ms();
    unsigned remaining = ADC_WAIT_LIMIT;
    while (!AdcDrv_GetCocon(dev->adc, 0)) {
        if (time_now_ms() - start_ms >= ADC_POLL_MS || remaining == 0U) {
            AdcDrv_AbortChn(dev->adc, 0);
            return ADC_TIMEOUT;
        }
        --remaining;
    }
    if (PdbDrv_GetChnErr(dev->pdb, PDBDRV_CHANNEL0) != 0U) {
        AdcDrv_AbortChn(dev->adc, 0);
        return ADC_HW_ERROR;
    }
    return AdcDrv_GetRn(dev->adc, 0);
}

float adc_read(const adc_t *dev, const char *name)
{
    int rank = adc_rank(dev, name);
    int raw = adc_read_fast(dev, rank);
    if (raw < 0) {
        return (float)raw;
    }
    float volts = dev->cfg->vref * ((float)raw / 4096.0f);
    if (dev->cfg->gain) {
        volts *= dev->cfg->ch_list[rank].gain;
    }
    return volts;
}
