/**
 * @file    can_sm.c
 * @brief   Advance a managed CAN lifecycle using fixed board roles and actual CanIf facts.
 * @par File type
 * UFM communication middleware implementation.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-25
 */
/*
 * Foreground: prepare -> consume sticky fault / start / reopen or close business
 *             finalize -> recheck current demand, PREPARE -> COMMIT -> POLL
 * Board role: validates identity, independently proves startup and protected stop.
 * CanIf owns the effective gate; CanSM alone owns the meaning of an epoch.
 * STOP_PENDING is reversible. STOPPING is committed and cannot resume old data.
 */
#include "ulp/can_sm.h"
#include "canif.h"

static const can_sm_cfg_t *config;
static can_sm_port_t *ports;
static unsigned port_count;

static int find_index(unsigned channel)
{
	for (unsigned i = 0; i < port_count; ++i) {
		if (config[i].channel == channel)
			return (int)i;
	}
	return -1;
}

int can_sm_init(const can_sm_cfg_t *cfg, can_sm_port_t *storage, unsigned count)
{
	if (config != NULL)
		return -1;
	if (cfg == NULL || storage == NULL)
		return -1;
	if (count == 0U)
		return -1;
	if (count != canif_managed_count())
		return -1;
	for (unsigned i = 0; i < count; ++i) {
		const canif_channel_t *port = canif_find(cfg[i].bus);
		if (port == NULL)
			return -1;
		if (port->owner != CANIF_MANAGED || port->channel != cfg[i].channel)
			return -1;
		if (cfg[i].stop_budget_ms == 0U || cfg[i].stop_budget_ms > INT32_MAX)
			return -1;
		for (unsigned j = 0; j < i; ++j) {
			if (cfg[j].channel == cfg[i].channel)
				return -1;
		}
		if (can_sm_port_prepare(&cfg[i], CAN_SM_PREPARE_CHECK) != CAN_SM_PREPARE_CHECK_OK)
			return -1;
	}
	for (unsigned i = 0; i < count; ++i)
		storage[i] = (can_sm_port_t){0};
	config = cfg;
	ports = storage;
	port_count = count;
	return 0;
}

static void clear_stop(can_sm_port_t *port)
{
	port->quiesce_started = false;
	port->aborting = false;
	port->unsupported = false;
	port->stop_timer = false;
	port->action_seen = false;
}

static void fail_port(unsigned i, can_sm_reason_t reason)
{
	can_sm_port_t *port = &ports[i];
	const bool contain = port->board_owned;
	port->board_owned = false;
	int closed = canif_managed_set_gate(config[i].channel, CANIF_GATE_CLOSED);
	port->epoch_valid = false;
	port->phase = CAN_SM_FAULT_UNKNOWN;
	port->reason = reason;
	/* The role owns physical evidence; consume this opportunity even on failure.
	 * A checked STB HIGH is not a confirmed hardware stop. */
	if (contain && closed == 0) {
		port->contain_attempted = true;
		can_sm_quiesce_result_t result = can_sm_port_quiesce(&config[i], CAN_SM_QUIESCE_CONTAIN, NULL);
		port->standby_pad_high = result == CAN_SM_QUIESCE_STANDBY_PAD_HIGH;
	}
}

/* 有效标志只描述各自的本地状态，两个模块还须指向同一次启动。 */
static bool same_epoch(const can_sm_port_t *port, const canif_managed_obs_t *obs)
{
	if (!port->epoch_valid || !obs->epoch_valid)
		return false;
	return port->epoch == obs->epoch;
}

static int observe(unsigned i, canif_managed_obs_t *obs)
{
	unsigned channel = config[i].channel;
	uint32_t faults;
	if (canif_managed_take_fault(channel, &faults) != 0)
		return -1;
	if (canif_managed_observe(channel, obs) != 0)
		return -1;
	/* After COMMIT, a controller can legitimately become unreadable while
	 * stopping. Its old sticky observation must not replace the board's
	 * sole POLL transaction; only its confirmation or failure decides. */
	if (ports[i].phase == CAN_SM_STOPPING)
		return 0;
	if (faults != 0U) {
		fail_port(i, CAN_SM_REASON_STATUS);
		return -1;
	}
	if (ports[i].epoch_valid && !same_epoch(&ports[i], obs)) {
		fail_port(i, CAN_SM_REASON_STATUS);
		return -1;
	}
	return 0;
}

static void start_port(unsigned i)
{
	const can_sm_cfg_t *cfg = &config[i];
	can_sm_port_t *port = &ports[i];
	const bool restarting = port->phase == CAN_SM_STOPPED;
	port->phase = CAN_SM_STARTING;
	can_sm_prepare_result_t prepared = can_sm_port_prepare(cfg, CAN_SM_PREPARE_START);
	if (prepared == CAN_SM_PREPARE_UNPROVEN) {
		fail_port(i, CAN_SM_REASON_UNPROVEN);
		return;
	}
	can_sm_prepare_result_t expected = CAN_SM_PREPARE_COLD_PROVEN;
#if CONFIG_EVB_BODY_DEMO_NM_PROBE == 1
	expected = CAN_SM_PREPARE_BENCH_ISOLATED;
#endif
	if (restarting)
		expected = CAN_SM_PREPARE_OLD_ISOLATED;
	if (prepared != expected) {
		fail_port(i, CAN_SM_REASON_START);
		return;
	}
	/* START handed over ownership. Subsequent attach/enable/open failures
	 * use one CanSM CONTAIN; failed START was cleaned by the board itself. */
	port->board_owned = true;
	if (canif_managed_set_observable(cfg->channel, true) != 0)
		goto failed;
	if (canif_managed_attach(cfg->channel) != 0)
		goto failed;
	canif_managed_obs_t obs;
	if (canif_managed_observe(cfg->channel, &obs) != 0)
		goto failed;
	if (can_sm_port_enable(cfg) != CAN_SM_ENABLE_OK)
		goto failed;
	uint32_t token = port->epoch + 1U;
	if (canif_managed_open_epoch(cfg->channel, token, obs.bus_off_generation) != 0)
		goto failed;
	port->epoch = token;
	port->epoch_valid = true;
	port->phase = CAN_SM_AVAILABLE;
	port->reason = CAN_SM_REASON_NONE;
	clear_stop(port);
	return;

failed:
	fail_port(i, CAN_SM_REASON_START);
	/* Release only a confirmed software callback; UNKNOWN requires explicit recovery. */
	if (canif_managed_observe(cfg->channel, &obs) == 0 && obs.attached == CANIF_ATTACHED)
		(void)canif_managed_detach(cfg->channel);
}

static can_sm_stop_guard_t stop_guard(bool requested, bool allowed, bool wake,
	const canif_managed_obs_t *obs)
{
	can_sm_stop_guard_t guard = {
		.requested = requested, .allowed = allowed, .wake_pending = wake,
		.rx_pending = obs->rx_pending, .rx_loss = obs->rx_loss,
		.status_known = obs->status_known, .tx_pending = obs->tx_pending
	};
	return guard;
}

static bool stop_blocked(const can_sm_stop_guard_t *guard)
{
	if (guard->requested && guard->allowed)
		return true;
	if (guard->wake_pending || guard->rx_pending || guard->rx_loss)
		return true;
	return !guard->status_known || guard->tx_pending != 0U;
}

static can_sm_quiesce_result_t quiesce(unsigned i, uint32_t now,
	can_sm_quiesce_action_t action, const can_sm_stop_guard_t *guard)
{
	can_sm_port_t *port = &ports[i];
	port->last_action_ms = now;
	port->action_seen = true;
	return can_sm_port_quiesce(&config[i], action, guard);
}

static bool already_advanced(const can_sm_port_t *port, uint32_t now)
{
	return port->action_seen && port->last_action_ms == now;
}

static bool stop_expired(const can_sm_port_t *port, const can_sm_cfg_t *cfg, uint32_t now)
{
	return port->stop_timer && now - port->stop_start_ms >= cfg->stop_budget_ms;
}

static void reopen(unsigned i)
{
	can_sm_port_t *port = &ports[i];
	if (canif_managed_set_gate(config[i].channel, CANIF_GATE_FULL) != 0) {
		fail_port(i, CAN_SM_REASON_STATUS);
		return;
	}
	clear_stop(port);
	port->phase = CAN_SM_AVAILABLE;
	port->reason = CAN_SM_REASON_NONE;
}

static void revoke_stop(unsigned i, uint32_t now, const can_sm_stop_guard_t *guard)
{
	can_sm_port_t *port = &ports[i];
	const bool demand = guard->requested && guard->allowed;
	if (port->quiesce_started) {
		if (port->aborting && already_advanced(port, now))
			return;
		if (stop_expired(port, &config[i], now)) {
			fail_port(i, CAN_SM_REASON_TIMEOUT);
			return;
		}
		port->aborting = true;
		can_sm_quiesce_result_t result = quiesce(i, now, CAN_SM_QUIESCE_ABORT, guard);
		if (result == CAN_SM_QUIESCE_ABORT_PENDING)
			return;
		if (result != CAN_SM_QUIESCE_RESTORED) {
			fail_port(i, CAN_SM_REASON_STOP);
			return;
		}
		/* The board has restored the original producer, not merely its request state. */
		port->quiesce_started = false;
		port->aborting = false;
		port->stop_timer = false;
	}
	if (demand)
		reopen(i);
}

static void handle_demand(unsigned i, uint32_t now, const can_sm_stop_guard_t *guard)
{
	can_sm_port_t *port = &ports[i];
	const bool demand = guard->requested && guard->allowed;
	if (port->phase == CAN_SM_NOT_READY || port->phase == CAN_SM_STOPPED) {
		if (demand)
			start_port(i);
		return;
	}
	if (port->phase == CAN_SM_AVAILABLE && !demand) {
		if (canif_managed_set_gate(config[i].channel, CANIF_GATE_RX_ONLY) != 0) {
			fail_port(i, CAN_SM_REASON_STATUS);
			return;
		}
		clear_stop(port);
		port->phase = CAN_SM_STOP_PENDING;
		port->reason = CAN_SM_REASON_NONE;
	}
	if (port->phase == CAN_SM_STOP_PENDING && (demand || port->aborting))
		revoke_stop(i, now, guard);
}

static void finish_stop(unsigned i)
{
	can_sm_port_t *port = &ports[i];
	unsigned channel = config[i].channel;
	if (canif_managed_detach(channel) != 0) {
		fail_port(i, CAN_SM_REASON_STOP);
		return;
	}
	if (canif_managed_set_observable(channel, false) != 0) {
		fail_port(i, CAN_SM_REASON_STOP);
		return;
	}
	/* No further controller polling after observable=false. Consume any
	 * old sample before admitting a future, independently proven epoch. */
	uint32_t faults;
	if (canif_managed_take_fault(channel, &faults) != 0) {
		fail_port(i, CAN_SM_REASON_STOP);
		return;
	}
	clear_stop(port);
	port->phase = CAN_SM_STOPPED;
	port->reason = CAN_SM_REASON_NONE;
}

static void committed(unsigned i, can_sm_quiesce_result_t result)
{
	can_sm_port_t *port = &ports[i];
	/* The board's COMMIT result is already committed or ambiguous.
	 * Never issue a separate CONTAIN, even if software gate closure fails. */
	port->board_owned = false;
	if (result != CAN_SM_QUIESCE_COMMITTED_PENDING && result != CAN_SM_QUIESCE_STOP_CONFIRMED) {
		fail_port(i, CAN_SM_REASON_STOP);
		return;
	}
	port->epoch_valid = false;
	port->phase = CAN_SM_STOPPING;
	if (canif_managed_set_gate(config[i].channel, CANIF_GATE_CLOSED) != 0) {
		fail_port(i, CAN_SM_REASON_STOP);
		return;
	}
	if (result == CAN_SM_QUIESCE_STOP_CONFIRMED)
		finish_stop(i);
}

static void advance_stop(unsigned i, uint32_t now, const can_sm_stop_guard_t *guard)
{
	can_sm_port_t *port = &ports[i];
	if (port->unsupported)
		return;
	if (stop_expired(port, &config[i], now)) {
		fail_port(i, CAN_SM_REASON_TIMEOUT);
		return;
	}
	if (stop_blocked(guard)) {
		if (port->quiesce_started)
			revoke_stop(i, now, guard);
		return;
	}
	if (already_advanced(port, now))
		return;
	if (!port->stop_timer) {
		port->stop_timer = true;
		port->stop_start_ms = now;
	}
	can_sm_quiesce_result_t result = quiesce(i, now, CAN_SM_QUIESCE_PREPARE, guard);
	switch (result) {
	case CAN_SM_QUIESCE_UNSUPPORTED:
		if (port->quiesce_started) {
			fail_port(i, CAN_SM_REASON_STOP);
			break;
		}
		port->unsupported = true;
		port->stop_timer = false;
		port->reason = CAN_SM_REASON_UNSUPPORTED;
		break;
	case CAN_SM_QUIESCE_PREP_PENDING:
		port->quiesce_started = true;
		break;
	case CAN_SM_QUIESCE_ACTIVITY:
		if (port->quiesce_started)
			revoke_stop(i, now, guard);
		break;
	case CAN_SM_QUIESCE_READY:
		port->quiesce_started = true;
		result = quiesce(i, now, CAN_SM_QUIESCE_COMMIT, guard);
		if (result == CAN_SM_QUIESCE_ACTIVITY) {
			revoke_stop(i, now, guard);
		} else if (result != CAN_SM_QUIESCE_PREP_PENDING) {
			committed(i, result);
		}
		break;
	default:
		fail_port(i, CAN_SM_REASON_STOP);
		break;
	}
}

int can_sm_prepare(unsigned channel, uint32_t now_ms, bool requested, bool allowed)
{
	int index = find_index(channel);
	if (index < 0)
		return -1;
	unsigned i = (unsigned)index;
	canif_managed_obs_t obs;
	if (observe(i, &obs) != 0)
		return -1;
	can_sm_stop_guard_t guard = stop_guard(requested, allowed, false, &obs);
	handle_demand(i, now_ms, &guard);
	return 0;
}

int can_sm_finalize(unsigned channel, uint32_t now_ms, bool requested, bool allowed, bool wake_pending)
{
	int index = find_index(channel);
	if (index < 0)
		return -1;
	unsigned i = (unsigned)index;
	can_sm_port_t *port = &ports[i];
	canif_managed_obs_t obs;
	if (observe(i, &obs) != 0)
		return -1;
	can_sm_stop_guard_t guard = stop_guard(requested, allowed, wake_pending, &obs);
	handle_demand(i, now_ms, &guard);
	if (port->phase == CAN_SM_STOP_PENDING) {
		if (port->aborting)
			return 0;
		/* handle_demand may just have discarded TX; sample the current SW facts. */
		if (canif_managed_observe(channel, &obs) != 0) {
			fail_port(i, CAN_SM_REASON_STATUS);
			return -1;
		}
		guard = stop_guard(requested, allowed, wake_pending, &obs);
		advance_stop(i, now_ms, &guard);
	} else if (port->phase == CAN_SM_STOPPING) {
		if (stop_expired(port, &config[i], now_ms)) {
			fail_port(i, CAN_SM_REASON_TIMEOUT);
		} else if (!already_advanced(port, now_ms)) {
			can_sm_quiesce_result_t result = quiesce(i, now_ms, CAN_SM_QUIESCE_POLL, &guard);
			committed(i, result);
		}
	}
	return 0;
}

int can_sm_get(unsigned channel, can_sm_view_t *out)
{
	int index = find_index(channel);
	if (index < 0 || out == NULL)
		return -1;
	canif_managed_obs_t obs;
	if (canif_managed_observe(channel, &obs) != 0)
		return -1;
	const can_sm_port_t *port = &ports[(unsigned)index];
	out->phase = port->phase;
	out->reason = port->reason;
	out->epoch = port->epoch;
	out->epoch_valid = same_epoch(port, &obs);
	out->protocol_only = obs.protocol_only;
	out->gate = obs.gate;
	out->contain_attempted = port->contain_attempted;
	out->standby_pad_high = port->standby_pad_high;
	return 0;
}
