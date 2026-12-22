#include "turn_lamp.h"
#include "hsd_sim.h"

enum { NORMAL_MS = 800, FAST_MS = 400, SETTLE_MS = 20, CONFIRM_MS = 100 };
typedef enum { UNKNOWN, HEALTHY, FAULT } result_t;
typedef struct {
	result_t result;
	result_t candidate;
	uint32_t since;
	bool settled;
} diagnosis_t;

static diagnosis_t lamps[LAMP_COUNT];
static turn_mode_t mode;
static uint32_t cycle_start;
static uint32_t period = NORMAL_MS;

unsigned lamp_channel(unsigned side)
{
	if (side == LEFT_LAMP)
		return HSD_CH1;
	if (side == RIGHT_LAMP)
		return HSD_CH2;
	return HSD_COUNT;
}

turn_mode_t turn_mode(void)
{
	return mode;
}

static bool selected(unsigned side)
{
	if (mode == TURN_HAZARD)
		return true;
	if (side == LEFT_LAMP)
		return mode == TURN_LEFT;
	return mode == TURN_RIGHT;
}

static void diagnose(unsigned side, uint32_t now)
{
	const hsd_channel_t *ch = hsd_channel(lamp_channel(side));
	diagnosis_t *d = &lamps[side];
	if (!ch || !selected(side)) {
		*d = (diagnosis_t){0};
		return;
	}
	if (ch->write_fault || !ch->valid || ch->interrupted) {
		d->candidate = UNKNOWN;
		if (d->result == HEALTHY)
			d->result = UNKNOWN;
	}
	/* 灭灯保留结论，但不能把两段亮灯的时间拼起来。 */
	if (ch->write_fault || !ch->on || now - ch->on_since < SETTLE_MS) {
		d->settled = false;
		d->candidate = UNKNOWN;
		return;
	}
	if (!ch->fresh)
		return;
	/* 刚到稳定期读到的 DMA 值可能来自之前，等下一批。 */
	if (!d->settled) {
		d->settled = true;
		return;
	}
	result_t target = HEALTHY;
	if (ch->mv < 1000)
		target = FAULT;
	if (d->result == FAULT && ch->mv <= 1200)
		target = FAULT;
	if (target == d->result) {
		d->candidate = UNKNOWN;
		return;
	}
	if (target != d->candidate) {
		d->candidate = target;
		d->since = now;
		return;
	}
	if (now - d->since >= CONFIRM_MS) {
		d->result = target;
		d->candidate = UNKNOWN;
	}
}

static turn_mode_t next_mode(request_t request)
{
	if (mode == TURN_HAZARD) {
		if (request == TOGGLE_HAZARD)
			return TURN_OFF;
		return mode;
	}
	if (request == TOGGLE_HAZARD)
		return TURN_HAZARD;
	if (request == NO_REQUEST)
		return mode;
	turn_mode_t next = TURN_LEFT;
	if (request == REQUEST_RIGHT)
		next = TURN_RIGHT;
	if (next == mode)
		return TURN_OFF;
	return next;
}

static uint32_t blink_period(void)
{
	for (unsigned i = 0; i < LAMP_COUNT; ++i) {
		if (selected(i) && lamps[i].result == FAULT)
			return FAST_MS;
	}
	return NORMAL_MS;
}

void turn_step(uint32_t now, request_t request)
{
	for (unsigned i = 0; i < LAMP_COUNT; ++i)
		diagnose(i, now);

	turn_mode_t next = next_mode(request);
	if (next != mode) {
		mode = next;
		for (unsigned i = 0; i < LAMP_COUNT; ++i) {
			lamps[i].candidate = UNKNOWN;
			if (!selected(i))
				lamps[i] = (diagnosis_t){0};
		}
		cycle_start = now;
		period = blink_period();
	}

	/* 一整个周期只用一种速度。正常 亮400 → 灭400，故障 亮200 → 灭200。 */
	uint32_t elapsed = now - cycle_start;
	if (elapsed >= period) {
		elapsed -= period;
		period = blink_period();
		elapsed %= period;
		cycle_start = now - elapsed;
	}
	bool bright = elapsed < period / 2;
	bool off_failed = false;
	/* 换向时先关旧路，避免两灯短暂同时点亮。 */
	for (unsigned i = 0; i < LAMP_COUNT; ++i) {
		unsigned channel = lamp_channel(i);
		if (bright && selected(i)) {
			const hsd_channel_t *ch = hsd_channel(channel);
			if (ch && !ch->write_fault)
				continue;
		}
		if (!hsd_set(channel, false, now))
			off_failed = true;
		lamps[i].settled = false;
		lamps[i].candidate = UNKNOWN;
	}
	/* Finish all OFF attempts; never energize a new side after a failed OFF. */
	if (off_failed)
		return;
	if (bright) {
		for (unsigned i = 0; i < LAMP_COUNT; ++i) {
			if (selected(i))
				hsd_set(lamp_channel(i), true, now);
		}
	}
}

lamp_status_t lamp_status(unsigned side)
{
	const hsd_channel_t *ch = hsd_channel(lamp_channel(side));
	if (!ch || ch->write_fault)
		return LAMP_INVALID;
	if (!selected(side))
		return LAMP_OFF;
	if (lamps[side].result == FAULT)
		return LAMP_FAULT;
	if (!ch->valid)
		return LAMP_INVALID;
	return LAMP_ON;
}

bool lamp_diagnosed(unsigned side)
{
	const hsd_channel_t *ch = hsd_channel(lamp_channel(side));
	if (!ch || ch->write_fault || !ch->valid)
		return false;
	return lamps[side].result != UNKNOWN;
}
