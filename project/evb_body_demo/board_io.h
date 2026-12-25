/**
 * @file    board_io.h
 * @brief   Read EVB inputs and apply requested lamp and RGB output levels.
 * @details Reports driver acceptance separately from pad observations.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-25
 */
#ifndef BODY_DEMO_BOARD_IO_H
#define BODY_DEMO_BOARD_IO_H

#include "rte_types.h"

typedef struct {
  int button[3];                     /**< S2, S3, S4; negative on read error. */
  uint16_t mv[3];                    /**< POT1, POT2, VBAT; 65535 if invalid. */
  rte_analog_quality_t analog[3];
  rte_lamp_applied_t applied[3];    /**< Red, green, blue GPIO acceptance. */
  rte_pad_state_t pad[3];            /**< Logical pad state, not lamp feedback. */
  uint8_t duty[3];                   /**< RGB accepted duty; 255 if unknown. */
  rte_pwm_quality_t pwm[3];
} body_io_t;

/** @brief Initialize board I/O once, requesting all outputs off. */
void board_io_init(uint32_t now_ms);

/** @brief Sample buttons and analog inputs using the foreground clock. */
void board_io_sample(uint32_t now_ms);

/**
 * @brief Apply lamp levels and RGB duties, including bounded retry.
 * @param[in] lamp Logical R/G/B on/off.
 * @param[in] duty RGB percentages (0..100).
 * @param[in] now_ms Monotonic modular millisecond clock.
 */
void board_io_apply(const bool lamp[3], const uint8_t duty[3], uint32_t now_ms);

/** @brief Return the last foreground I/O observation (read-only). */
const body_io_t *board_io_state(void);

#endif
