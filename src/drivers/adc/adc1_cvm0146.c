#include "adc_cvm0146.h"

#if CONFIG_ADC1_DMA == 1
static cvm_adc_dma_t dma = {
    .channel = 1,
    .request = EDMA_REQ_ADC1,
    .irq = DMA1_IRQn,
};

void DMA1_Handler(void) { cvm_adc_dma_irq(&dma); }
#endif

static cvm_adc_t device = {
#if CONFIG_ADC1_DMA == 1
    .dma = &dma,
#endif
    .adc = &cvm_mcu.adc1Drv,
    .pdb = &cvm_mcu.pdb1Drv,
    .adc_clock = CLOCKDRV_ADC1,
    .pdb_clock = CLOCKDRV_PDB1,
};

static int adc_init(const adc_cfg_t *cfg) { return cvm_adc_init(&device, cfg); }

static int adc_rank(const char *name) { return cvm_adc_rank(&device, name); }

static int adc_read_fast(int rank) { return cvm_adc_read_fast(&device, rank); }

static float adc_read(const char *name) { return cvm_adc_read(&device, name); }

static int adc_ioctl(adc_ioctl_type_t cmd, ...) {
  va_list args;
  va_start(args, cmd);
  int result = cvm_adc_ioctl(&device, cmd, args);
  va_end(args);
  return result;
}

const adc_t adc1 = {
    .init = adc_init,
    .rank = adc_rank,
    .read_fast = adc_read_fast,
    .read = adc_read,
    .ioctl = adc_ioctl,
};
