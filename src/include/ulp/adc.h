/**
 * @file adc.h
 * @brief CVM0146 ADC 前台采样接口。
 */
#ifndef UFM_ADC_H
#define UFM_ADC_H

#include <stdint.h>
#include "ulp/config.h"

enum {
	AIN00, AIN01, AIN02, AIN03, AIN04, AIN05, AIN06, AIN07,
	AIN08, AIN09, AIN10, AIN11, AIN12, AIN13, AIN14, AIN15,
	AIN16, AIN17, AIN18, AIN19, AIN20, AIN21, AIN22, AIN23
};

typedef struct {
	uint8_t ainx;
	float gain; /**< 通道电压与 ADC 引脚电压之比。 */
	const char *name;
} adc_ch_t;

typedef struct {
	float vref; /**< 参考电压，单位 V。 */
	uint8_t gain; /**< 非零时使用各通道的 gain。 */
	uint8_t nr_of_ch;
	const adc_ch_t *ch_list;
} adc_cfg_t;

typedef struct adc_device adc_t;
extern adc_t adc0;
extern adc_t adc1;

enum {
	ADC_ERROR = -1,
	ADC_TIMEOUT = -2,
	ADC_HW_ERROR = -3
};

/** @brief 配置表必须长期有效。失败后停止读取，直到重新初始化成功。 */
int adc_init(adc_t *dev, const adc_cfg_t *cfg);
/** @brief 返回通道表下标。未初始化或找不到名称时返回负值。 */
int adc_rank(const adc_t *dev, const char *name);
/** @brief 返回 0 到 4095 的原始码，负值表示本次采样无效。 */
int adc_read_fast(const adc_t *dev, int rank);
/** @brief 返回电压，单位 V。负值表示读取失败，不能作为物理量使用。 */
float adc_read(const adc_t *dev, const char *name);
/** @brief 仅在 DMA 数据有效时写入扫描计数。计数允许自然回绕。 */
int adc_get_scans(const adc_t *dev, uint32_t *scans);

#if CONFIG_LIB_SHELL == 1 && CONFIG_ADC_CMD == 1
extern const adc_t *adc_cmd;
#endif

#endif
