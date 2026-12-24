/**
 * @file    can_trcv_tja1042.c
 * @brief   TJA1042 transceiver subclass: write STB and report hardware errors.
 * @details STB LOW selects NORMAL and STB HIGH selects STANDBY. The base class
 *          owns the mode state machine and validates every transition; this
 *          file only drives the pin and returns the hardware result.
 * @par File type
 * Platform driver implementation.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-23
 */
#include "ulp/gpio.h"
#include "ulp/can_trcv.h"
#include "ulp/can_trcv_tja1042.h"

#define TJA1042_STB_NORMAL 0  /**< @brief STB LOW requests normal operation. */
#define TJA1042_STB_STANDBY 1 /**< @brief STB HIGH requests standby. */

static cantrcv_tja1042_t *tja1042_of(cantrcv_t *base)
{
	return (cantrcv_tja1042_t *)base;
}

static int tja1042_cfg(cantrcv_t *base)
{
	cantrcv_tja1042_t *self = tja1042_of(base);

	if (self->standby_pin == GPIO_NONE)
		return CAN_TRCV_UNSUPPORTED;
	if (gpio_cfg_h(self->standby_pin) != 0)
		return CAN_TRCV_IO;
	/* Leave the bus undriven while the CAN controller is still coming up. */
	if (gpio_set_h(self->standby_pin, TJA1042_STB_STANDBY) != 0)
		return CAN_TRCV_IO;
	return CAN_TRCV_OK;
}

static int tja1042_set(cantrcv_t *base, cantrcv_state_t mode)
{
	cantrcv_tja1042_t *self = tja1042_of(base);
	int level;

	if (self->standby_pin == GPIO_NONE)
		return CAN_TRCV_UNSUPPORTED;
	if (mode == CAN_TRCV_STATE_NORMAL) {
		level = TJA1042_STB_NORMAL;
	} else if (mode == CAN_TRCV_STATE_STANDBY) {
		level = TJA1042_STB_STANDBY;
	} else {
		return CAN_TRCV_UNSUPPORTED;
	}
	if (gpio_set_h(self->standby_pin, level) != 0)
		return CAN_TRCV_IO;
	return CAN_TRCV_OK;
}

static const cantrcv_ops_t tja1042_ops = {
	.cfg = tja1042_cfg,
	.set = tja1042_set,
};

int cantrcv_tja1042_init(cantrcv_tja1042_t *self, int standby_pin)
{
	if (!self)
		return CAN_TRCV_INVALID;
	self->base.ops = &tja1042_ops;
	self->base.state = CAN_TRCV_STATE_UNINIT;
	self->standby_pin = standby_pin;
	return CAN_TRCV_OK;
}
