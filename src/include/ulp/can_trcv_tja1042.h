/**
 * @file    can_trcv_tja1042.h
 * @brief   TJA1042 transceiver subclass: one standby control input.
 * @details STB LOW selects NORMAL and STB HIGH selects STANDBY. The part has
 *          no SLEEP mode and no error output. The public mode state machine is
 *          the header-only base in can_trcv.h; this subclass checks STB samples.
 * @par File type
 * Platform driver interface.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-23
 */
#ifndef ULP_CAN_TRCV_TJA1042_H
#define ULP_CAN_TRCV_TJA1042_H

#include "ulp/can_trcv.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief TJA1042 instance: base state followed by the STB pin handle. */
typedef struct {
	cantrcv_t base; /* must stay first so the base pointer finds this object */
	int standby_pin;
} cantrcv_tja1042_t;

/**
 * @brief Bind a TJA1042 instance to its STB pin.
 *
 * The mode is CAN_TRCV_STATE_UNINIT until cantrcv_cfg(&self->base) succeeds.
 * GPIO_NONE is accepted at bind time; cfg then reports CAN_TRCV_UNSUPPORTED.
 * @param[out] self Instance storage; no GPIO access occurs at bind time.
 * @param[in] standby_pin Non-inverted output handle with safe initial HIGH level.
 *            Board configuration owns pin direction, polarity and exclusivity.
 * @return CAN_TRCV_OK, or CAN_TRCV_INVALID for a null object.
 */
int cantrcv_tja1042_init(cantrcv_tja1042_t *self, int standby_pin);

/**
 * @brief Compare a checked STB pad sample with the last accepted request.
 * @param[in,out] self Bound transceiver. A mismatch invalidates its cached request.
 * @param[in] pad Non-inverted pin sample, negative on read failure.
 * @return CAN_TRCV_OK for a match, CAN_TRCV_IO for mismatch, CAN_TRCV_INVALID
 *         without a known request. A match does not prove the internal mode.
 */
int cantrcv_tja1042_check_stb(cantrcv_tja1042_t *self, int pad);

#ifdef __cplusplus
}
#endif
#endif /* ULP_CAN_TRCV_TJA1042_H */
