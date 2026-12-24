/**
 * @file    can_trcv_tja1043.c
 * @brief   TJA1043 transceiver subclass: mode sequencing and raw ERR_N read.
 * @details The base class owns the public state machine. This file drives the
 *          EN and STB_N pins in the order required by the datasheet:
 *          NORMAL  = STB_N HIGH, EN HIGH
 *          STANDBY = STB_N LOW,  EN LOW
 *          Go-to-Sleep (only inside STANDBY -> SLEEP) = STB_N LOW, EN HIGH
 *          Listen-only is passed through while changing NORMAL <-> STANDBY.
 * @par File type
 * Platform driver implementation.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-23
 */
#include <stdint.h>
#include "ulp/gpio.h"
#include "ulp/sys_time.h"
#include "ulp/can_trcv.h"
#include "ulp/can_trcv_tja1043.h"

/* Datasheet t_h is 20..50 us. Hold Go-to-Sleep beyond the maximum
 * with a running time base; a wake event may still prevent physical Sleep. */
#define TJA1043_SLEEP_HOLD_US 60 /**< @brief Go-to-Sleep command hold time in us. */

static cantrcv_tja1043_t *tja1043_of(cantrcv_t *base)
{
	return (cantrcv_tja1043_t *)base;
}

static int tja1043_has_control_pins(const cantrcv_tja1043_t *self)
{
	if (self->en_pin == GPIO_NONE || self->standby_pin == GPIO_NONE)
		return 0;
	return 1;
}

static int tja1043_cfg(cantrcv_t *base)
{
	cantrcv_tja1043_t *self = tja1043_of(base);

	if (!tja1043_has_control_pins(self))
		return CAN_TRCV_UNSUPPORTED;
	if (gpio_cfg_h(self->en_pin) != 0)
		return CAN_TRCV_IO;
	if (gpio_cfg_h(self->standby_pin) != 0)
		return CAN_TRCV_IO;
	if (self->err_pin != GPIO_NONE) {
		if (gpio_cfg_h(self->err_pin) != 0)
			return CAN_TRCV_IO;
	}
	/* Leave any previous mode through Listen-only. STB_N low with EN high
	 * is Go-to-Sleep, so EN must go LOW before STB_N is moved. A STB_N
	 * rising edge while EN is LOW also wakes the part from Sleep. */
	if (gpio_set_h(self->en_pin, 0) != 0)
		return CAN_TRCV_IO;
	if (gpio_set_h(self->standby_pin, 1) != 0)
		return CAN_TRCV_IO;
	if (gpio_set_h(self->standby_pin, 0) != 0)
		return CAN_TRCV_IO;
	return CAN_TRCV_OK;
}

static int tja1043_set(cantrcv_t *base, cantrcv_state_t mode)
{
	cantrcv_tja1043_t *self = tja1043_of(base);

	if (!tja1043_has_control_pins(self))
		return CAN_TRCV_UNSUPPORTED;
	if (mode == CAN_TRCV_STATE_NORMAL) {
		/* STB_N HIGH with EN LOW is Listen-only; EN HIGH then selects
		 * Normal. Do not raise EN while STB_N is LOW (Go-to-Sleep). */
		if (gpio_set_h(self->standby_pin, 1) != 0)
			return CAN_TRCV_IO;
		if (gpio_set_h(self->en_pin, 1) != 0)
			return CAN_TRCV_IO;
		return CAN_TRCV_OK;
	}
	if (mode == CAN_TRCV_STATE_STANDBY) {
		/* From Normal: EN LOW enters Listen-only, then STB_N LOW
		 * selects Standby without passing through Go-to-Sleep. */
		if (gpio_set_h(self->en_pin, 0) != 0)
			return CAN_TRCV_IO;
		if (gpio_set_h(self->standby_pin, 0) != 0)
			return CAN_TRCV_IO;
		return CAN_TRCV_OK;
	}
	if (mode == CAN_TRCV_STATE_SLEEP) {
		/* The base only allows this from STANDBY. STB_N LOW and EN HIGH
		 * is the Go-to-Sleep command. A wake event may prevent entry to Sleep. */
		if (gpio_set_h(self->standby_pin, 0) != 0)
			return CAN_TRCV_IO;
		if (gpio_set_h(self->en_pin, 1) != 0)
			return CAN_TRCV_IO;
		udelay(TJA1043_SLEEP_HOLD_US);
		return CAN_TRCV_OK;
	}
	return CAN_TRCV_UNSUPPORTED;
}

int cantrcv_tja1043_read_errn(const cantrcv_tja1043_t *self, int *asserted)
{
	int level;

	if (!self || !asserted)
		return CAN_TRCV_INVALID;
	if (self->err_pin == GPIO_NONE)
		return CAN_TRCV_UNSUPPORTED;
	level = gpio_read_checked((gpio_t *)(intptr_t)self->err_pin);
	if (level < 0)
		return CAN_TRCV_IO;
	if (level == 0)
		*asserted = 1;
	else
		*asserted = 0;
	return CAN_TRCV_OK;
}

static const cantrcv_ops_t tja1043_ops = {
	.cfg = tja1043_cfg,
	.set = tja1043_set,
};

int cantrcv_tja1043_init(cantrcv_tja1043_t *self, int en_pin,
	int standby_pin, int err_pin)
{
	if (!self)
		return CAN_TRCV_INVALID;
	self->base.ops = &tja1043_ops;
	self->base.state = CAN_TRCV_STATE_UNINIT;
	self->en_pin = en_pin;
	self->standby_pin = standby_pin;
	self->err_pin = err_pin;
	return CAN_TRCV_OK;
}
