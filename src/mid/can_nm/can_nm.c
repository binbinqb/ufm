/**
 * @file    can_nm.c
 * @brief   Foreground CAN NM state machine for a two-node network.
 * @details All intervals and queued frame ages must stay below half a tick wrap.
 * @par File type
 * Middleware implementation.
 */
/*
 * 前台先调用 can_nm_link 对齐轮次，再由 CanIf 分发到 can_nm_receive。
 * can_nm_run 消费本轮事件，先处理请求再判静默超时。只有前台写协议状态。
 * 排查停发时先看 state、epoch，再看 rejected 和产品记录的 enqueue_failed。
 */
#include "ulp/can_nm.h"

#define NM_REPEAT_BIT 1U

static bool valid_time(uint32_t ms)
{
	return ms > 0U && ms <= INT32_MAX;
}

bool can_nm_init(can_nm_t *nm, const can_nm_cfg_t *cfg)
{
	if (!nm || !cfg)
		return false;
	if (cfg->rx_id > 0x7ffU || cfg->tx_id > 0x7ffU)
		return false;
	if (cfg->rx_id == cfg->tx_id || cfg->local_node == cfg->peer_node)
		return false;
	if (!valid_time(cfg->cycle_ms) || !valid_time(cfg->repeat_ms))
		return false;
	if (!valid_time(cfg->quiet_ms) || !valid_time(cfg->prepare_ms))
		return false;
	if (cfg->cycle_ms > cfg->repeat_ms || cfg->cycle_ms >= cfg->quiet_ms)
		return false;

	*nm = (can_nm_t){ .cfg = cfg, .state = CAN_NM_OFFLINE };
	return true;
}

static void enter(can_nm_t *nm, can_nm_state_t state, uint32_t now)
{
	nm->state = state;
	nm->entered_ms = now;
	nm->immediate = state == CAN_NM_REPEAT_MESSAGE;
}

void can_nm_link(can_nm_t *nm, bool available, uint32_t epoch, uint32_t now_ms)
{
	if (!nm || !nm->cfg)
		return;
	if (available && nm->state != CAN_NM_OFFLINE) {
		if (nm->epoch == epoch)
			return;
	}

	/* 旧轮次的请求和接收记录不得唤醒新轮次。 */
	nm->pending = false;
	nm->repeat_requested = false;
	nm->epoch = epoch;
	if (available)
		enter(nm, CAN_NM_BUS_SLEEP, now_ms);
	else
		enter(nm, CAN_NM_OFFLINE, now_ms);
}

static bool valid_peer(const can_nm_t *nm, const can_frame_t *frame)
{
	if (!frame || frame->ide || frame->rtr)
		return false;
	if (frame->id != nm->cfg->rx_id || frame->dlc != 8U)
		return false;
	if (frame->data[0] != nm->cfg->peer_node)
		return false;

	/* 本台架只定义 CBV 的重复请求位，其余位必须为零。 */
	return frame->data[1] <= NM_REPEAT_BIT;
}

void can_nm_receive(can_nm_t *nm, const can_frame_t *frame, uint32_t received_ms)
{
	if (!nm || nm->state == CAN_NM_OFFLINE)
		return;
	if (!valid_peer(nm, frame)) {
		nm->rejected++;
		return;
	}

	/* 同一批中后到的普通帧不能抹掉已收到的重复请求。 */
	if (frame->data[1] == NM_REPEAT_BIT)
		nm->repeat_requested = true;
	nm->pending = true;
	nm->received_ms = received_ms;
}

static void advance(can_nm_t *nm, uint32_t now, bool requested)
{
	uint32_t elapsed = now - nm->entered_ms;

	switch (nm->state) {
	case CAN_NM_BUS_SLEEP:
		if (requested || nm->pending)
			enter(nm, CAN_NM_REPEAT_MESSAGE, now);
		break;
	case CAN_NM_REPEAT_MESSAGE:
		if (elapsed >= nm->cfg->repeat_ms) {
			if (requested)
				enter(nm, CAN_NM_NORMAL_OPERATION, now);
			else
				enter(nm, CAN_NM_READY_SLEEP, now);
		}
		break;
	case CAN_NM_NORMAL_OPERATION:
		if (nm->repeat_requested)
			enter(nm, CAN_NM_REPEAT_MESSAGE, now);
		else if (!requested)
			enter(nm, CAN_NM_READY_SLEEP, now);
		break;
	case CAN_NM_READY_SLEEP:
		if (nm->repeat_requested) {
			enter(nm, CAN_NM_REPEAT_MESSAGE, now);
			break;
		}
		if (requested) {
			enter(nm, CAN_NM_NORMAL_OPERATION, now);
			nm->immediate = true;
			break;
		}
		/* 普通 NM 只按入队时间续期，不恢复发送。 */
		if (nm->pending && nm->received_ms - nm->entered_ms <= INT32_MAX)
			nm->entered_ms = nm->received_ms;
		elapsed = now - nm->entered_ms;
		if (elapsed <= INT32_MAX && elapsed >= nm->cfg->quiet_ms)
			enter(nm, CAN_NM_PREPARE_BUS_SLEEP, now);
		break;
	case CAN_NM_PREPARE_BUS_SLEEP:
		if (requested || nm->pending)
			enter(nm, CAN_NM_REPEAT_MESSAGE, now);
		else if (elapsed >= nm->cfg->prepare_ms)
			enter(nm, CAN_NM_BUS_SLEEP, now);
		break;
	default:
		break;
	}
}

bool can_nm_run(can_nm_t *nm, uint32_t now_ms, bool requested, can_frame_t *out)
{
	if (!nm || !out)
		return false;
	advance(nm, now_ms, requested);
	nm->pending = false;
	nm->repeat_requested = false;
	if (nm->state != CAN_NM_REPEAT_MESSAGE && nm->state != CAN_NM_NORMAL_OPERATION)
		return false;
	if (!nm->immediate && now_ms - nm->last_attempt_ms < nm->cfg->cycle_ms)
		return false;

	/* 忙时等下个周期，不积攒过期帧，也不把入队当成总线确认。 */
	nm->immediate = false;
	nm->last_attempt_ms = now_ms;
	*out = (can_frame_t){ .id = nm->cfg->tx_id, .dlc = 8U };
	out->data[0] = nm->cfg->local_node;
	return true;
}

bool can_nm_hold(const can_nm_t *nm)
{
	if (!nm)
		return false;
	return nm->state != CAN_NM_OFFLINE && nm->state != CAN_NM_BUS_SLEEP;
}
