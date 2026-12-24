#include "adc_cvm0146.h"

#if CONFIG_ADC0_DMA == 1
static cvm_adc_dma_t dma = {
    .channel = 0,
    .request = EDMA_REQ_ADC0,
    .irq = DMA0_IRQn,
};

void DMA0_Handler(void) { cvm_adc_dma_irq(&dma); }
#endif

static cvm_adc_t device = {
#if CONFIG_ADC0_DMA == 1
    .dma = &dma,
#endif
    .adc = &cvm_mcu.adc0Drv,
    .pdb = &cvm_mcu.pdb0Drv,
    .adc_clock = CLOCKDRV_ADC0,
    .pdb_clock = CLOCKDRV_PDB0,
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

const adc_t adc0 = {
    .init = adc_init,
    .rank = adc_rank,
    .read_fast = adc_read_fast,
    .read = adc_read,
    .ioctl = adc_ioctl,
};
