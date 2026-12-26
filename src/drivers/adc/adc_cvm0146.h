/** @file adc_cvm0146.h
 * @brief ADC 实例私有硬件资源和采样状态。
 */
#ifndef ADC_CVM0146_H
#define ADC_CVM0146_H

#include "ulp/adc.h"
#include "ulp/sys.h"

typedef struct {
    EDmaDrv_ChnStateType state;
    EDma_RequestSourceType request;
    IRQn_Type irq;
    uint8_t channel;
    volatile uint32_t samples[PDBDRV_PRE_CH_NUMBER];
    volatile uint32_t scans;
    volatile uint32_t sampled_ms;
    volatile bool valid;
} cvm_adc_dma_t;

void cvm_adc_dma_irq(cvm_adc_dma_t *dma);

struct adc_device {
    cvm_adc_dma_t *dma;
    AdcDrvType *adc;
    PdbDrvType *pdb;
    ClockDrv_NamesType adc_clock;
    ClockDrv_NamesType pdb_clock;
    const adc_cfg_t *cfg;
};

#endif
