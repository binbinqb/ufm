#include "adc_cvm0146.h"
#include <string.h>

#if CONFIG_ADC0_DMA == 1 || CONFIG_ADC1_DMA == 1
#define CVM_ADC_DMA 1
#define SCAN_HZ 1000U
#define STALE_MS 10

void cvm_adc_dma_irq(cvm_adc_dma_t *dma) {
  EDmaReg_ClearIntStatusFlag(cvm_mcu.edmaDrv.edmaReg, dma->channel);
  dma->deadline = time_get(STALE_MS);
  ++dma->scans;
}

static void dma_stop(cvm_adc_t *dev) {
  cvm_adc_dma_t *dma = dev->dma;
  NVIC_DisableIRQ(dma->irq);
  PdbDrv_PdbDisable(dev->pdb);
  EDmaDrv_StopChannel(&cvm_mcu.edmaDrv, dma->channel);
  EDmaReg_ClearIntStatusFlag(cvm_mcu.edmaDrv.edmaReg, dma->channel);
  NVIC_ClearPendingIRQ(dma->irq);
}

static int dma_setup(cvm_adc_t *dev, unsigned count) {
  static EDmaDrv_StateType controller;
  EDmaDrvType *edma = &cvm_mcu.edmaDrv;
  cvm_adc_dma_t *dma = dev->dma;
  if (!edma->dmaState) {
    ClockDrv_ModuleClkConfigType clk = {.gating = true};
    EDmaDrv_ModuleConfigType module;
    if (!ClockDrv_ConfigureClock(&cvm_mcu.clockDrv, CLOCKDRV_DMA_MUX, &clk))
      return -1;
    EDmaDrv_GetDefaultConfigure(&module);
    if (EDmaDrv_Configure(edma, &controller, &module) != STATUS_SUCCESS)
      return -1;
  }
  EDmaDrv_ChnStateType *owner = edma->dmaState->chnState[dma->channel];
  if (owner && owner != &dma->state)
    return -1;
  dma_stop(dev);
  dma->scans = 0;
  EDmaDrv_ChannelConfigType channel;
  EDmaDrv_GetDefaultChannelConfigure(&channel);
  channel.chnConfig = dma->channel;
  channel.source = dma->request;
  if (EDmaDrv_ChannelInit(edma, &dma->state, &channel) != STATUS_SUCCESS)
    return -1;

  /* Each COCO request copies one R[n]. Rewind both addresses per scan. */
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
  if (EDmaDrv_ConfigLoopTransfer(edma, dma->channel, &transfer) !=
      STATUS_SUCCESS)
    return -1;
  EDmaDrv_DisableRequestsOnTransferComplete(edma, dma->channel, false);
  NVIC_SetPriority(dma->irq, SYS_PRIORITY_DEF);
  NVIC_EnableIRQ(dma->irq);
  return EDmaDrv_StartChannel(edma, dma->channel) == STATUS_SUCCESS ? 0 : -1;
}
#endif

int cvm_adc_init(cvm_adc_t *dev, const adc_cfg_t *cfg) {
  if (!cfg || !cfg->nr_of_ch || !cfg->ch_list || cfg->vref <= 0 || cfg->ibuf)
    return -1;
  for (unsigned i = 0; i < cfg->nr_of_ch; ++i) {
    const adc_ch_t *ch = &cfg->ch_list[i];
    if (!ch->name || ch->ainx < 0 || ch->ainx > AIN23)
      return -1;
  }

  ClockDrv_ModuleClkConfigType clock = {
      .gating = true, .source = CLOCKDRV_PLL, .div = 4};
#if CVM_ADC_DMA == 1
  if (dev->dma && cfg->nr_of_ch > PDBDRV_PRE_CH_NUMBER)
    return -1;
  if (dev->dma && dev->cfg)
    dma_stop(dev);
#endif
  dev->cfg = NULL;
  if (!ClockDrv_ConfigureClock(&cvm_mcu.clockDrv, dev->adc_clock, &clock) ||
      !ClockDrv_ConfigureClock(&cvm_mcu.clockDrv, dev->pdb_clock, &clock))
    return -1;

  AdcDrv_ConfigType adc = {0};
  AdcDrv_GetDefaultConfig(&adc);
  adc.conversionMode = ADCDRV_CONVERSION_12BIT;
  adc.avgEnable = true;
  adc.avgSamplesSel = ADCDRV_AVERAGE_32;
  adc.continuousMode = ADCDRV_ONESHOT;
  adc.sampleLen = 24;
#if CVM_ADC_DMA == 1
  if (dev->dma) {
    adc.dmaEnable = true;
    for (unsigned i = 0; i < cfg->nr_of_ch; ++i)
      adc.chnCfg[i].chnSel = (AdcDrv_InChnType)cfg->ch_list[i].ainx;
  }
#endif
  AdcDrv_Configure(dev->adc, &adc);

  /* Polling uses slot zero. DMA schedules one slot per input. */
  PdbDrv_ConfigType pdb = {0};
  PdbDrv_GetDefaultConfig(&pdb);
  pdb.cMode = PDBDRV_CONT_ONE_SHOT;
  pdb.trgInSel = PDBDRV_TRGSEL_TRGGER_SOFTWARE;
  pdb.dlyCfg.modCnt = 64;
  pdb.preTrgCfg.mode[0][0] = PDBDRV_PRETRG_DELAY_MODE;
#if CVM_ADC_DMA == 1
  if (dev->dma) {
    uint32_t hz;
    if (!ClockDrv_GetFreq(&cvm_mcu.clockDrv, dev->pdb_clock, &hz))
      return -1;
    unsigned ticks = hz / 8 / SCAN_HZ;
    if (ticks < cfg->nr_of_ch || ticks > 65535 || dma_setup(dev, cfg->nr_of_ch))
      return -1;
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
  if (dev->dma) {
    PdbDrv_SwtrigCmd(dev->pdb);
    time_t deadline = time_get(STALE_MS);
    while (!dev->dma->scans) {
      if (time_left(deadline) <= 0) {
        dma_stop(dev);
        return -1;
      }
    }
  }
#endif
  dev->cfg = cfg;
  return 0;
}

int cvm_adc_rank(const cvm_adc_t *dev, const char *name) {
  if (!dev->cfg || !name)
    return -1;
  for (unsigned i = 0; i < dev->cfg->nr_of_ch; ++i)
    if (!strcmp(dev->cfg->ch_list[i].name, name))
      return i;
  return -1;
}

int cvm_adc_read_fast(const cvm_adc_t *dev, int rank) {
  if (!dev->cfg || rank < 0 || rank >= dev->cfg->nr_of_ch)
    return -1;
#if CVM_ADC_DMA == 1
  if (dev->dma) {
    if (time_left(dev->dma->deadline) <= 0 ||
        EDmaReg_GetChannelErrorStatusFlag(cvm_mcu.edmaDrv.edmaReg,
                                          dev->dma->channel) ||
        PdbDrv_GetChnErr(dev->pdb, PDBDRV_CHANNEL0))
      return -1;
    return dev->dma->samples[rank] & 0xfff;
  }
#endif
  AdcDrv_ConfigureChn(dev->adc, 0,
                      (AdcDrv_InChnType)dev->cfg->ch_list[rank].ainx);
  PdbDrv_SwtrigCmd(dev->pdb);
  time_t deadline = time_get(5);
  while (!AdcDrv_GetCocon(dev->adc, 0)) {
    if (time_left(deadline) <= 0) {
      AdcDrv_AbortChn(dev->adc, 0);
      return -1;
    }
  }
  return AdcDrv_GetRn(dev->adc, 0);
}

float cvm_adc_read(const cvm_adc_t *dev, const char *name) {
  int rank = cvm_adc_rank(dev, name);
  int raw = cvm_adc_read_fast(dev, rank);
  if (raw < 0)
    return -1.0f;
  float volts = dev->cfg->vref * raw / 4096.0f;
  return dev->cfg->gain ? volts * dev->cfg->ch_list[rank].gain : volts;
}

int cvm_adc_ioctl(const cvm_adc_t *dev, adc_ioctl_type_t cmd, va_list args) {
  switch (cmd) {
#if CVM_ADC_DMA == 1
  case ADC_IOCTL_GET_DMA_SCANS:
    if (!dev->dma || !dev->cfg)
      return -1;
    *va_arg(args, uint32_t *) = dev->dma->scans;
    return 0;
#endif
  case ADC_IOCTL_GET_CONFIG:
    *va_arg(args, const adc_cfg_t **) = dev->cfg;
    return 0;
  case ADC_IOCTL_GET_VREF:
    if (!dev->cfg)
      return -1;
    *va_arg(args, float *) = dev->cfg->vref;
    return 0;
  default:
    return -1;
  }
}
