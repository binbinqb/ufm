/**
 * @file    can_trcv_states.c
 * @brief   Exercise the transceiver base state machine and part pin sequences.
 * @details Only GPIO and udelay are faked; the production base header and both
 *          real transceiver subclasses are compiled into this host test.
 */
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "ulp/gpio.h"
#include "ulp/sys_time.h"
#include "ulp/can_trcv.h"
#include "ulp/can_trcv_tja1042.h"
#include "ulp/can_trcv_tja1043.h"

#define PIN_1042_STB 1
#define PIN_1043_EN 2
#define PIN_1043_STB 3
#define PIN_1043_ERR 4

struct set_event {
	int pin;
	int level;
};

static int levels[8];
static unsigned cfg_calls[8];
static struct set_event set_log[16];
static unsigned set_events;
static unsigned delay_calls;
static unsigned delay_total_us;
static int fail_cfg_pin;
static int fail_set_pin;
static int fail_read;

static void reset_fakes(void)
{
	memset(levels, 0, sizeof levels);
	memset(cfg_calls, 0, sizeof cfg_calls);
	memset(set_log, 0, sizeof set_log);
	set_events = 0;
	delay_calls = 0;
	delay_total_us = 0;
	fail_cfg_pin = 0;
	fail_set_pin = 0;
	fail_read = 0;
}

static void clear_set_log(void)
{
	set_events = 0;
}

static void expect_set(unsigned index, int pin, int level)
{
	assert(index < set_events);
	assert(set_log[index].pin == pin);
	assert(set_log[index].level == level);
}

int gpio_cfg_h(int gpio)
{
	assert(gpio > 0 && gpio < (int)(sizeof cfg_calls / sizeof cfg_calls[0]));
	++cfg_calls[gpio];
	if (gpio == fail_cfg_pin)
		return -1;
	return 0;
}

int gpio_set_h(int gpio, int high)
{
	assert(gpio > 0 && gpio < (int)(sizeof levels / sizeof levels[0]));
	if (gpio == fail_set_pin)
		return -1;
	levels[gpio] = high ? 1 : 0;
	assert(set_events < sizeof set_log / sizeof set_log[0]);
	set_log[set_events].pin = gpio;
	set_log[set_events].level = high ? 1 : 0;
	++set_events;
	return 0;
}

int gpio_read_checked(gpio_t *gpio)
{
	int pin = (int)(intptr_t)gpio;

	assert(pin > 0 && pin < (int)(sizeof levels / sizeof levels[0]));
	if (fail_read)
		return -7;
	return levels[pin];
}

void udelay(int16_t us)
{
	++delay_calls;
	delay_total_us += (unsigned)us;
}

static void test_base_entry_checks(void)
{
	cantrcv_tja1042_t dev;
	cantrcv_state_t mode = CAN_TRCV_STATE_NORMAL;

	reset_fakes();
	assert(cantrcv_tja1042_init(NULL, PIN_1042_STB) == CAN_TRCV_INVALID);
	assert(cantrcv_tja1042_init(&dev, PIN_1042_STB) == CAN_TRCV_OK);
	assert(dev.base.state == CAN_TRCV_STATE_UNINIT);

	assert(cantrcv_cfg(NULL) == CAN_TRCV_INVALID);
	assert(cantrcv_set(NULL, CAN_TRCV_STATE_NORMAL) == CAN_TRCV_INVALID);
	assert(cantrcv_get(NULL, &mode) == CAN_TRCV_INVALID);
	assert(cantrcv_get(&dev.base, NULL) == CAN_TRCV_INVALID);

	/* Mode requests before cfg are rejected and do not touch the pin. */
	assert(cantrcv_set(&dev.base, CAN_TRCV_STATE_NORMAL) == CAN_TRCV_INVALID);
	assert(cantrcv_get(&dev.base, &mode) == CAN_TRCV_INVALID);
	assert(mode == CAN_TRCV_STATE_NORMAL);
	assert(set_events == 0 && cfg_calls[PIN_1042_STB] == 0);
}

static void test_tja1042(void)
{
	cantrcv_tja1042_t dev;
	cantrcv_state_t mode = CAN_TRCV_STATE_NORMAL;

	reset_fakes();
	assert(cantrcv_tja1042_init(&dev, PIN_1042_STB) == CAN_TRCV_OK);
	assert(cantrcv_cfg(&dev.base) == CAN_TRCV_OK);
	assert(dev.base.state == CAN_TRCV_STATE_STANDBY);
	assert(cfg_calls[PIN_1042_STB] == 1);
	assert(set_events == 1);
	expect_set(0, PIN_1042_STB, 1);

	assert(cantrcv_get(&dev.base, &mode) == CAN_TRCV_OK);
	assert(mode == CAN_TRCV_STATE_STANDBY);

	/* Same-mode request is a successful no-op. */
	clear_set_log();
	assert(cantrcv_set(&dev.base, CAN_TRCV_STATE_STANDBY) == CAN_TRCV_OK);
	assert(set_events == 0 && dev.base.state == CAN_TRCV_STATE_STANDBY);

	/* cfg is not a mode switch and is rejected on an active instance. */
	assert(cantrcv_cfg(&dev.base) == CAN_TRCV_INVALID);
	assert(dev.base.state == CAN_TRCV_STATE_STANDBY);

	assert(cantrcv_set(&dev.base, CAN_TRCV_STATE_NORMAL) == CAN_TRCV_OK);
	assert(dev.base.state == CAN_TRCV_STATE_NORMAL);
	assert(set_events == 1);
	expect_set(0, PIN_1042_STB, 0);

	/* NORMAL -> SLEEP must go through STANDBY first. */
	clear_set_log();
	assert(cantrcv_set(&dev.base, CAN_TRCV_STATE_SLEEP) == CAN_TRCV_INVALID);
	assert(set_events == 0 && dev.base.state == CAN_TRCV_STATE_NORMAL);

	assert(cantrcv_set(&dev.base, CAN_TRCV_STATE_STANDBY) == CAN_TRCV_OK);
	assert(dev.base.state == CAN_TRCV_STATE_STANDBY);
	assert(set_events == 1);
	expect_set(0, PIN_1042_STB, 1);

	/* TJA1042 has no SLEEP mode; the state must stay STANDBY. */
	clear_set_log();
	assert(cantrcv_set(&dev.base, CAN_TRCV_STATE_SLEEP) == CAN_TRCV_UNSUPPORTED);
	assert(dev.base.state == CAN_TRCV_STATE_STANDBY);
	assert(set_events == 0);

	/* A failed pin write makes the mode untrustworthy. */
	clear_set_log();
	fail_set_pin = PIN_1042_STB;
	assert(cantrcv_set(&dev.base, CAN_TRCV_STATE_NORMAL) == CAN_TRCV_IO);
	assert(dev.base.state == CAN_TRCV_STATE_UNKNOWN);
	assert(cantrcv_get(&dev.base, &mode) == CAN_TRCV_INVALID);
	assert(cantrcv_set(&dev.base, CAN_TRCV_STATE_STANDBY) == CAN_TRCV_INVALID);
	assert(set_events == 0);

	/* Only cfg recovers; failure during cfg keeps the instance UNKNOWN. */
	fail_set_pin = 0;
	fail_cfg_pin = PIN_1042_STB;
	assert(cantrcv_cfg(&dev.base) == CAN_TRCV_IO);
	assert(dev.base.state == CAN_TRCV_STATE_UNKNOWN);
	fail_cfg_pin = 0;
	assert(cantrcv_cfg(&dev.base) == CAN_TRCV_OK);
	assert(dev.base.state == CAN_TRCV_STATE_STANDBY);

	/* No usable pin is reported as unsupported without touching hardware. */
	reset_fakes();
	assert(cantrcv_tja1042_init(&dev, GPIO_NONE) == CAN_TRCV_OK);
	assert(cantrcv_cfg(&dev.base) == CAN_TRCV_UNSUPPORTED);
	assert(dev.base.state == CAN_TRCV_STATE_UNINIT);
	assert(set_events == 0);
}

static void test_stb_readback(void)
{
	cantrcv_tja1042_t dev;

	reset_fakes();
	assert(cantrcv_tja1042_check_stb(NULL, 1) == CAN_TRCV_INVALID);
	assert(cantrcv_tja1042_init(&dev, PIN_1042_STB) == CAN_TRCV_OK);
	assert(cantrcv_tja1042_check_stb(&dev, 1) == CAN_TRCV_INVALID);
	assert(cantrcv_cfg(&dev.base) == CAN_TRCV_OK);
	assert(cantrcv_tja1042_check_stb(&dev, 1) == CAN_TRCV_OK);
	assert(cantrcv_tja1042_check_stb(&dev, 0) == CAN_TRCV_IO);
	assert(dev.base.state == CAN_TRCV_STATE_UNKNOWN);
	assert(cantrcv_set(&dev.base, CAN_TRCV_STATE_NORMAL) == CAN_TRCV_INVALID);
	assert(cantrcv_cfg(&dev.base) == CAN_TRCV_OK);
	assert(cantrcv_set(&dev.base, CAN_TRCV_STATE_NORMAL) == CAN_TRCV_OK);
	assert(cantrcv_tja1042_check_stb(&dev, 0) == CAN_TRCV_OK);
	assert(cantrcv_tja1042_check_stb(&dev, -1) == CAN_TRCV_IO);
	assert(dev.base.state == CAN_TRCV_STATE_UNKNOWN);
}

static void test_tja1043(void)
{
	cantrcv_tja1043_t dev;
	cantrcv_state_t mode = CAN_TRCV_STATE_UNINIT;

	reset_fakes();
	levels[PIN_1043_ERR] = 1;
	assert(cantrcv_tja1043_init(&dev, PIN_1043_EN, PIN_1043_STB, PIN_1043_ERR) ==
	       CAN_TRCV_OK);
	assert(cantrcv_cfg(&dev.base) == CAN_TRCV_OK);
	assert(dev.base.state == CAN_TRCV_STATE_STANDBY);
	assert(cfg_calls[PIN_1043_EN] == 1 && cfg_calls[PIN_1043_STB] == 1 &&
	       cfg_calls[PIN_1043_ERR] == 1);
	assert(set_events == 3);
	expect_set(0, PIN_1043_EN, 0);
	expect_set(1, PIN_1043_STB, 1);
	expect_set(2, PIN_1043_STB, 0);

	/* NORMAL: STB_N HIGH (rising edge while EN LOW -> Listen-only), then EN HIGH. */
	clear_set_log();
	assert(cantrcv_set(&dev.base, CAN_TRCV_STATE_NORMAL) == CAN_TRCV_OK);
	assert(dev.base.state == CAN_TRCV_STATE_NORMAL);
	assert(set_events == 2);
	expect_set(0, PIN_1043_STB, 1);
	expect_set(1, PIN_1043_EN, 1);

	/* NORMAL -> SLEEP is rejected before any pin write. */
	clear_set_log();
	assert(cantrcv_set(&dev.base, CAN_TRCV_STATE_SLEEP) == CAN_TRCV_INVALID);
	assert(set_events == 0 && dev.base.state == CAN_TRCV_STATE_NORMAL);

	/* STANDBY: EN LOW first (Normal -> Listen-only), then STB_N LOW. */
	assert(cantrcv_set(&dev.base, CAN_TRCV_STATE_STANDBY) == CAN_TRCV_OK);
	assert(dev.base.state == CAN_TRCV_STATE_STANDBY);
	assert(set_events == 2);
	expect_set(0, PIN_1043_EN, 0);
	expect_set(1, PIN_1043_STB, 0);

	/* SLEEP from STANDBY: Go-to-Sleep (STB_N LOW, EN HIGH) then hold time. */
	clear_set_log();
	delay_calls = 0;
	delay_total_us = 0;
	assert(cantrcv_set(&dev.base, CAN_TRCV_STATE_SLEEP) == CAN_TRCV_OK);
	assert(dev.base.state == CAN_TRCV_STATE_SLEEP);
	assert(set_events == 2);
	expect_set(0, PIN_1043_STB, 0);
	expect_set(1, PIN_1043_EN, 1);
	assert(delay_calls == 1 && delay_total_us >= 60);

	/* SLEEP -> STANDBY is not an allowed transition; SLEEP -> NORMAL is. */
	clear_set_log();
	assert(cantrcv_set(&dev.base, CAN_TRCV_STATE_STANDBY) == CAN_TRCV_INVALID);
	assert(set_events == 0 && dev.base.state == CAN_TRCV_STATE_SLEEP);
	assert(cantrcv_get(&dev.base, &mode) == CAN_TRCV_OK);
	assert(mode == CAN_TRCV_STATE_SLEEP);

	assert(cantrcv_set(&dev.base, CAN_TRCV_STATE_NORMAL) == CAN_TRCV_OK);
	assert(dev.base.state == CAN_TRCV_STATE_NORMAL);
	assert(set_events == 2);
	expect_set(0, PIN_1043_STB, 1);
	expect_set(1, PIN_1043_EN, 1);

	/* A failed second pin write leaves the state UNKNOWN; cfg separates the
	 * pins again and reaches STANDBY from any hardware mode. */
	assert(cantrcv_set(&dev.base, CAN_TRCV_STATE_STANDBY) == CAN_TRCV_OK);
	clear_set_log();
	fail_set_pin = PIN_1043_EN;
	assert(cantrcv_set(&dev.base, CAN_TRCV_STATE_NORMAL) == CAN_TRCV_IO);
	assert(dev.base.state == CAN_TRCV_STATE_UNKNOWN);
	assert(set_events == 1);
	expect_set(0, PIN_1043_STB, 1);
	fail_set_pin = 0;
	clear_set_log();
	assert(cantrcv_cfg(&dev.base) == CAN_TRCV_OK);
	assert(dev.base.state == CAN_TRCV_STATE_STANDBY);
	assert(set_events == 3);
	expect_set(0, PIN_1043_EN, 0);
	expect_set(1, PIN_1043_STB, 1);
	expect_set(2, PIN_1043_STB, 0);

	/* ERR_N is active LOW; driver errors are not folded into a boolean. */
	levels[PIN_1043_ERR] = 0;
	mode = CAN_TRCV_STATE_UNINIT;
	{
		int asserted = -1;
		assert(cantrcv_tja1043_read_errn(&dev, &asserted) == CAN_TRCV_OK);
		assert(asserted == 1);
		levels[PIN_1043_ERR] = 1;
		assert(cantrcv_tja1043_read_errn(&dev, &asserted) == CAN_TRCV_OK);
		assert(asserted == 0);
		fail_read = 1;
		assert(cantrcv_tja1043_read_errn(&dev, &asserted) == CAN_TRCV_IO);
		fail_read = 0;
	}
	{
		cantrcv_tja1043_t no_err;

		assert(cantrcv_tja1043_init(&no_err, PIN_1043_EN, PIN_1043_STB, GPIO_NONE) ==
		       CAN_TRCV_OK);
		assert(cantrcv_cfg(&no_err.base) == CAN_TRCV_OK);
		{
			int asserted = -1;
			assert(cantrcv_tja1043_read_errn(&no_err, &asserted) ==
			       CAN_TRCV_UNSUPPORTED);
		}
	}

	/* Missing EN or STB_N makes the part unusable without pin writes. */
	reset_fakes();
	assert(cantrcv_tja1043_init(&dev, GPIO_NONE, PIN_1043_STB, GPIO_NONE) ==
	       CAN_TRCV_OK);
	assert(cantrcv_cfg(&dev.base) == CAN_TRCV_UNSUPPORTED);
	assert(dev.base.state == CAN_TRCV_STATE_UNINIT);
	assert(set_events == 0);
}

int main(void)
{
	test_base_entry_checks();
	test_tja1042();
	test_stb_readback();
	test_tja1043();
	return 0;
}
