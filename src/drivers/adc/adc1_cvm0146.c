/** @file adc1_cvm0146.c
 * @brief ADC1 的硬件绑定和 DMA 中断入口。
 */
#include "adc_cvm0146.h"

#if CONFIG_ADC1_DMA == 1
static cvm_adc_dma_t dma = {
    .channel = 1,
    .request = EDMA_REQ_ADC1,
    .irq = DMA1_IRQn,
};

void DMA1_Handler(void)
{
    cvm_adc_dma_irq(&dma);
}
#endif

adc_t adc1 = {
#if CONFIG_ADC1_DMA == 1
    .dma = &dma,
#endif
    .adc = &cvm_mcu.adc1Drv,
    .pdb = &cvm_mcu.pdb1Drv,
    .adc_clock = CLOCKDRV_ADC1,
    .pdb_clock = CLOCKDRV_PDB1,
};
