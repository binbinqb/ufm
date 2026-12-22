/**
 * @file canif.c
 * @brief Queue received frames with their arrival times and submit pending transmissions.
 */
#include "canif.h"

static canif_channel_t *ports;
static unsigned port_count;
static const canif_route_t *route_table;
static unsigned route_total;

/*
 * 中断和 Shell 已知驱动对象，发送和接收开关只知道物理通道号。
 * 两种入口共用这一张表。只启用 CAN0 和 CAN3 时：
 *
 *   数组下标       0       1
 *   物理通道       0       3
 *   驱动对象     &can0   &can3
 *
 * 有驱动对象时只匹配指针，不能把陌生驱动当成 CAN0。
 */
static canif_channel_t *find_port(const can_bus_t *bus, unsigned channel)
{
	for (unsigned i = 0; i < port_count; ++i) {
		canif_channel_t *port = &ports[i];
		if (bus != NULL) {
			if (port->bus == bus)
				return port;
		} else if (port->channel == channel) {
			return port;
		}
	}
	return NULL;
}

canif_channel_t *canif_find(const can_bus_t *bus)
{
	if (!bus)
		return NULL;
	return find_port(bus, 0);
}

static bool valid_frame(const can_msg_t *msg)
{
	if (!msg || msg->dlc > 8)
		return false;
	if (msg->ide > 1 || msg->rtr > 1)
		return false;
	if (msg->ide)
		return msg->id <= CAN_MSK_EID;
	return msg->id <= CAN_MSK_SID;
}

/*
 * 接收队列多留一个空位。下例容量为 4，目前有 A、B、C 三帧。
 *
 *   下标     0    1    2    3    4
 *          [  ] [ A] [ B] [ C] [  ] -> 绕回 0
 *                tail           head
 *
 * 中断写 head，前台读 tail。两者相等时队列为空。
 * head 再走一步就碰到 tail 时队列已满，丢新帧，保留旧帧。
 * 先写时间和报文，最后发布 head，前台才不会读到半帧。
 */
static void receive(const can_bus_t *bus, can_msg_t *msg)
{
	canif_channel_t *port = canif_find(bus);
	if (!port)
		return;
	unsigned head = __atomic_load_n(&port->head, __ATOMIC_RELAXED);
	unsigned next = (head + 1) % (CONFIG_CANIF_RX_QUEUE_SIZE + 1);
	unsigned tail = __atomic_load_n(&port->tail, __ATOMIC_ACQUIRE);
	if (!valid_frame(msg) || next == tail) {
		++port->rx_drop;
		return;
	}
	port->rx_ms[head] = time_now_ms();
	port->rx[head] = *msg;
	++port->received;
	unsigned depth = (next + CONFIG_CANIF_RX_QUEUE_SIZE + 1u - tail) % (CONFIG_CANIF_RX_QUEUE_SIZE + 1u);
	if (depth > port->rx_peak)
		port->rx_peak = depth;
	__atomic_store_n(&port->head, next, __ATOMIC_RELEASE);
}

int canif_init(canif_channel_t *channels, unsigned count,
		const canif_route_t *routes, unsigned route_count)
{
	if (ports || !channels || count == 0)
		return -1;
	if (route_count && !routes)
		return -1;
	for (unsigned i = 0; i < count; ++i) {
		if (!channels[i].bus || !channels[i].bus->ioctl || !channels[i].bus->send)
			return -1;
		for (unsigned j = 0; j < i; ++j) {
			if (channels[i].bus == channels[j].bus || channels[i].channel == channels[j].channel)
				return -1;
		}
	}
	for (unsigned i = 0; i < route_count; ++i) {
		const canif_route_t *route = &routes[i];
		if (!route->receive)
			return -1;
		unsigned j = 0;
		while (j < count && channels[j].channel != route->channel)
			++j;
		if (j == count)
			return -1;
	}

	/* 上次注册可能中途失败。先清掉旧队列，再开放接收中断。 */
	for (unsigned i = 0; i < count; ++i) {
		canif_channel_t *port = &channels[i];
		port->head = 0;
		port->tail = 0;
		port->first = 0;
		port->pending = 0;
		port->rx_peak = 0;
		port->tx_peak = 0;
		port->tx_busy = false;
		port->busy_start_ms = 0;
		port->busy_max_ms = 0;
		port->submitted = 0;
		port->tx_drop = 0;
		port->tx_errors = 0;
		port->received = 0;
		port->rx_drop = 0;
		port->bus_off = false;
		port->status_error = false;
	}
	for (unsigned i = 0; i < route_count; ++i) {
		if (routes[i].rx_fence)
			routes[i].rx_fence->armed = false;
	}
	ports = channels;
	port_count = count;
	route_table = routes;
	route_total = route_count;
	for (unsigned i = 0; i < count; ++i) {
		if (ports[i].bus->ioctl(CAN_IOCTL_ISR_RX0, receive)) {
			/* 只撤销已经成功注册的通道，下一次初始化从空表开始。 */
			while (i > 0) {
				--i;
				ports[i].bus->ioctl(CAN_IOCTL_ISR_RX0, (can_rx_handler_t)0);
			}
			route_table = NULL;
			route_total = 0;
			port_count = 0;
			ports = NULL;
			return -1;
		}
	}
	return 0;
}

/*
 * 从队尾往前找相同 ID 和帧格式的报文。
 *   旧周期帧 -> 主动帧 -> 周期帧  只能更新最后一帧
 *   旧周期帧 -> 主动帧           新状态必须排在主动帧后面
 */
static bool replace_periodic(canif_channel_t *port, const can_msg_t *msg)
{
	for (unsigned i = port->pending; i > 0; --i) {
		unsigned slot = (port->first + i - 1u) % CONFIG_CANIF_TX_QUEUE_SIZE;
		can_msg_t *queued = &port->tx[slot];
		if (queued->id != msg->id)
			continue;
		if (queued->ide != msg->ide || queued->rtr != msg->rtr)
			continue;
		if (!port->tx_latest[slot])
			return false;

		*queued = *msg;
		return true;
	}
	return false;
}

static canif_tx_result_t queue_tx(unsigned channel, const can_msg_t *msg, bool latest)
{
	canif_channel_t *port = find_port(NULL, channel);
	if (!port || !valid_frame(msg))
		return CANIF_TX_INVALID;

	if (port->bus_off || port->status_error) {
		++port->tx_drop;
		return CANIF_TX_OFFLINE;
	}

	/* 队列满时仍允许原地更新周期帧，不占新位置。 */
	if (latest && replace_periodic(port, msg))
		return CANIF_TX_ACCEPTED;

	if (port->pending == CONFIG_CANIF_TX_QUEUE_SIZE) {
		++port->tx_drop;
		return CANIF_TX_BUSY;
	}

	unsigned slot = (port->first + port->pending) % CONFIG_CANIF_TX_QUEUE_SIZE;
	port->tx[slot] = *msg;
	port->tx_latest[slot] = latest;
	++port->pending;
	if (port->pending > port->tx_peak)
		port->tx_peak = port->pending;
	return CANIF_TX_ACCEPTED;
}

canif_tx_result_t canif_send(unsigned channel, const can_msg_t *msg)
{
	return queue_tx(channel, msg, false);
}

canif_tx_result_t canif_send_latest(unsigned channel, const can_msg_t *msg)
{
	return queue_tx(channel, msg, true);
}

bool canif_rx_fence_arm(unsigned channel, canif_rx_fence_t *fence)
{
	canif_channel_t *port = find_port(NULL, channel);
	if (!port || !fence)
		return false;

	/* 已经发布的帧留给其他协议，当前路由从下一条新帧开始接收。 */
	fence->first_new = __atomic_load_n(&port->head, __ATOMIC_ACQUIRE);
	fence->armed = true;
	return true;
}

static const canif_route_t *select_route(unsigned channel, unsigned tail, const can_msg_t *msg)
{
	uint32_t key = msg->id;
	if (msg->ide)
		key |= CAN_CID_IDE;
	if (msg->rtr)
		key |= CAN_CID_RTR;

	const canif_route_t *match = NULL;
	for (unsigned i = 0; i < route_total; ++i) {
		const canif_route_t *route = &route_table[i];
		if (channel != route->channel)
			continue;

		/*
		 * 队列：旧帧 -> 第一条新帧（诊断） -> 新 DBC 帧
		 * 诊断先匹配时也要解除 DBC 的等待，否则会错过这圈的新帧。
		 */
		canif_rx_fence_t *fence = route->rx_fence;
		if (fence && fence->armed) {
			if (tail != fence->first_new)
				continue;
			fence->armed = false;
		}

		/* 掩码为 1 的位必须相同。只交给第一条匹配的路由。 */
		if (!match && ((key ^ route->cid) & route->mask) == 0)
			match = route;
	}
	return match;
}

/* 每轮每路最多处理一队，避免连续中断让其他通道一直等。 */
static void dispatch(canif_channel_t *port)
{
	const unsigned channel = port->channel;
	for (unsigned budget = CONFIG_CANIF_RX_QUEUE_SIZE; budget; --budget) {
		unsigned tail = __atomic_load_n(&port->tail, __ATOMIC_RELAXED);
		if (tail == __atomic_load_n(&port->head, __ATOMIC_ACQUIRE))
			break;
		/* 先取走报文和时间再归还位置。回调执行时，中断可以再次写入。 */
		can_msg_t msg = port->rx[tail];
		uint32_t received_ms = port->rx_ms[tail];
		unsigned next = (tail + 1) % (CONFIG_CANIF_RX_QUEUE_SIZE + 1);
		__atomic_store_n(&port->tail, next, __ATOMIC_RELEASE);

		const canif_route_t *match = select_route(channel, tail, &msg);
		if (match)
			match->receive(channel, &msg, received_ms);
#if CONFIG_LIB_SHELL == 1 && CONFIG_CAN_CMD == 1
		if (port->observer)
			port->observer(port->bus, &msg);
#endif
	}
}

/* 从首次忙计至最近一次观察，含恢复或离线。跨零按无符号差值计算。 */
static void observe_busy(canif_channel_t *port, bool busy)
{
	if (!port->tx_busy && !busy)
		return;
	const uint32_t now_ms = time_now_ms();
	if (!port->tx_busy)
		port->busy_start_ms = now_ms;
	uint32_t elapsed = now_ms - port->busy_start_ms;
	if (elapsed > port->busy_max_ms)
		port->busy_max_ms = elapsed;
	port->tx_busy = busy;
}

void canif_status_run(void)
{
#if CONFIG_CPU_CVM0146 == 1
	for (unsigned i = 0; i < port_count; ++i) {
		canif_channel_t *port = &ports[i];
		can_status_t status;
		port->status_error = !port->bus->status || port->bus->status(&status) != 0;
		if (!port->status_error)
			port->bus_off = status.state >= CAN_NODE_BUS_OFF;

		/* 状态未知或已离线，恢复后不能补发之前的控制请求。 */
		if (port->bus_off || port->status_error) {
			observe_busy(port, false);
			port->tx_drop += port->pending;
			port->pending = 0;
		}
	}
#endif
}

void canif_rx_run(void)
{
	for (unsigned i = 0; i < port_count; ++i)
		dispatch(&ports[i]);
}

/*
 * 每路从队首开始发送：
 *   成功 -> 释放队首，继续发送
 *   忙   -> 保留队首，先处理下一路 CAN
 *   失败 -> 释放队首，记录错误并通知上层
 * 驱动接手只代表提交成功，不代表对端已经收到。
 */
void canif_tx_run(void)
{
	for (unsigned i = 0; i < port_count; ++i) {
		canif_channel_t *port = &ports[i];
		while (port->pending) {
			if (port->bus_off || port->status_error)
				break;
			const can_msg_t *msg = &port->tx[port->first];
			int result = port->bus->send(msg);
			observe_busy(port, result == CAN_SEND_BUSY);
			if (result == CAN_SEND_BUSY)
				break;

			/* 已提交或明确失败才能释放队首，避免坏帧阻塞后续报文。 */
			port->first = (port->first + 1) % CONFIG_CANIF_TX_QUEUE_SIZE;
			--port->pending;
			if (result == CAN_SEND_OK) {
				++port->submitted;
			} else {
				++port->tx_errors;
				++port->tx_drop;
				if (port->tx_failed)
					port->tx_failed(msg);
			}
		}
	}
}
