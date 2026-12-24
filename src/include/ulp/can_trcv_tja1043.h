/**
 * @file    can_trcv_tja1043.h
 * @brief   TJA1043 transceiver subclass: EN, STB_N and ERR_N pins.
 * @details The base class in can_trcv.h owns the mode state machine. This
 *          subclass maps NORMAL, STANDBY and SLEEP onto the TJA1043 control
 *          inputs, keeping Go-to-Sleep and Listen-only internal. ERR_N is a
 *          mode-dependent flag output; it is read raw by this subclass and is
 *          intentionally not part of the base interface.
 * @par File type
 * Platform driver interface.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-23
 */
#ifndef ULP_CAN_TRCV_TJA1043_H
#define ULP_CAN_TRCV_TJA1043_H

#include "ulp/can_trcv.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief TJA1043 instance: base state followed by its control pin handles. */
typedef struct {
	cantrcv_t base; /* must stay first so the base pointer finds this object */
	int en_pin;
	int standby_pin; /* STB_N */
	int err_pin;     /* ERR_N, optional; GPIO_NONE when not wired */
} cantrcv_tja1043_t;

/**
 * @brief Bind a TJA1043 instance to its pins.
 *
 * The mode is CAN_TRCV_STATE_UNINIT until cantrcv_cfg(&self->base) succeeds.
 * GPIO_NONE for EN or STB_N is accepted at bind time; cfg then reports
 * CAN_TRCV_UNSUPPORTED. ERR_N may be GPIO_NONE when only mode control is used.
 *
 * @return CAN_TRCV_OK, or CAN_TRCV_INVALID for a null object.
 */
int cantrcv_tja1043_init(cantrcv_tja1043_t *self, int en_pin,
	int standby_pin, int err_pin);

/**
 * @brief Read the raw ERR_N output of the part.
 *
 * ERR_N is active LOW, so @p asserted is 1 for a LOW level and 0 for HIGH.
 * The flag shown on ERR_N depends on the current operating mode (wake flag,
 * wake-up source, bus failure, power-on or local failure); the caller must
 * know which one it is reading. Allow at least 8 microseconds after a mode
 * change before reading the pin.
 *
 * @retval CAN_TRCV_OK          @p asserted updated.
 * @retval CAN_TRCV_INVALID     Null argument.
 * @retval CAN_TRCV_UNSUPPORTED ERR_N is not wired.
 * @retval CAN_TRCV_IO          Pin read failed.
 */
int cantrcv_tja1043_read_errn(const cantrcv_tja1043_t *self, int *asserted);

#ifdef __cplusplus
}
#endif
#endif /* ULP_CAN_TRCV_TJA1043_H */
