/** @file adc0_cvm0146.c
 * @brief ADC0 的硬件绑定和 DMA 中断入口。
 */
#include "adc_cvm0146.h"

#if CONFIG_ADC0_DMA == 1
static cvm_adc_dma_t dma = {
    .channel = 0,
    .request = EDMA_REQ_ADC0,
    .irq = DMA0_IRQn,
};

void DMA0_Handler(void)
{
    cvm_adc_dma_irq(&dma);
}
#endif

adc_t adc0 = {
#if CONFIG_ADC0_DMA == 1
    .dma = &dma,
#endif
    .adc = &cvm_mcu.adc0Drv,
    .pdb = &cvm_mcu.pdb0Drv,
    .adc_clock = CLOCKDRV_ADC0,
    .pdb_clock = CLOCKDRV_PDB0,
};
