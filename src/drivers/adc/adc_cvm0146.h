#ifndef ADC_CVM0146_H
#define ADC_CVM0146_H

#include "ulp/adc.h"
#include "ulp/sys.h"
#include <stdarg.h>


typedef struct {
  EDmaDrv_ChnStateType state;
  EDma_RequestSourceType request;
  IRQn_Type irq;
  uint8_t channel;
  volatile uint32_t samples[PDBDRV_PRE_CH_NUMBER];
  volatile uint32_t scans;
  volatile time_t deadline;
} cvm_adc_dma_t;

void cvm_adc_dma_irq(cvm_adc_dma_t *dma);

typedef struct {
  cvm_adc_dma_t *dma;
  AdcDrvType *adc;
  PdbDrvType *pdb;
  ClockDrv_NamesType adc_clock;
  ClockDrv_NamesType pdb_clock;
  const adc_cfg_t *cfg;
} cvm_adc_t;

int cvm_adc_init(cvm_adc_t *dev, const adc_cfg_t *cfg);
int cvm_adc_rank(const cvm_adc_t *dev, const char *name);
int cvm_adc_read_fast(const cvm_adc_t *dev, int rank);
float cvm_adc_read(const cvm_adc_t *dev, const char *name);
int cvm_adc_ioctl(const cvm_adc_t *dev, adc_ioctl_type_t cmd, va_list args);

#endif
