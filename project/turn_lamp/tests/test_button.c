/* 主机测试：用两路逻辑输出替代实际 HSD。 */
#include <assert.h>
#include <stddef.h>
#include "turn_lamp.h"
#include "hsd_sim.h"

static hsd_channel_t outputs[HSD_COUNT];

const hsd_channel_t *hsd_channel(unsigned channel)
{
	assert(channel < HSD_COUNT);
	return &outputs[channel];
}

bool hsd_set(unsigned channel, bool on, uint32_t now)
{
	assert(channel < HSD_COUNT);
	if (on && !outputs[channel].on)
		outputs[channel].on_since = now;
	outputs[channel].on = on;
	return true;
}

static uint32_t now = UINT32_MAX - 10;
enum { S2 = 1, S3 = 2, S4 = 4 };

static void hold(unsigned keys, unsigned ms, request_t expected)
{
	for (unsigned i = 0; i <= ms; ++i) {
		request_t request = button_step(now, keys & S2, keys & S3, keys & S4);
		if (i == 20)
			assert(request == expected);
		else
			assert(request == NO_REQUEST);
		turn_step(now, request);
		++now;
	}
}

static void press(unsigned keys, request_t expected)
{
	hold(0, 20, NO_REQUEST);
	hold(keys, 20, expected);
}

int main(void)
{
	hold(S4, 100, NO_REQUEST);
	hold(0, 20, NO_REQUEST);
	hold(S4, 19, NO_REQUEST);
	press(S2, REQUEST_LEFT);
	assert(outputs[0].on && !outputs[1].on);
	press(S3, REQUEST_RIGHT);
	assert(!outputs[0].on && outputs[1].on);
	press(S3, REQUEST_RIGHT);
	assert(turn_mode() == TURN_OFF);
	press(S2 | S3, NO_REQUEST);
	assert(turn_mode() == TURN_OFF);
	press(S4, TOGGLE_HAZARD);
	assert(outputs[0].on && outputs[1].on);
	hold(S4, 3500, NO_REQUEST);
	press(S2, REQUEST_LEFT);
	assert(turn_mode() == TURN_HAZARD);
	press(S4, TOGGLE_HAZARD);
	assert(!outputs[0].on && !outputs[1].on);
	press(S2 | S3 | S4, TOGGLE_HAZARD);
	assert(turn_mode() == TURN_HAZARD);
	return 0;
}
