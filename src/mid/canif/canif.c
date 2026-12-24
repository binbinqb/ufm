/**
 * @file    canif.c
 * @brief   Queue received frames with their arrival times and submit pending transmissions.
 * @details CanIf validates frames and owns routing, fences, queue statistics and controller status.
 *          RX storage and its single-producer/single-consumer transfers belong to can_buf_rx.
 *          TX request storage belongs to can_buf_tx; CanIf keeps replacement policy and results.
 * @par File type
 * Classic CAN middleware implementation.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-23
 */

/*
把硬件邮箱变成软件队列 + 路由，不含报文语义
RX：isr 写 head，前台读 tail，满丢新；TX：仅前台，追加/设置 latest 替换/查看/释放/清空
—— 对外 API（产品 / comm.c 调用）——

canif_init(ch,n,routes,r) → 校验端口/路由 → can_rx_init、can_tx_init、清队列统计 → 装 ISR_RX0 回调（失败则撤销）→ 成功后读取各口断链代际基线
canif_find(bus)           → find_port(bus, 0)          按驱动对象查通道（诊断判离线用）
canif_send(ch,msg)        → queue_tx(ch,msg,false) → can_tx_push
canif_send_latest(ch,msg) → queue_tx(ch,msg,true)  → can_tx_push_latest，可原地更新周期帧
canif_rx_fence_arm(ch,f)  → find_port → can_rx_position 记 first_new → armed=true
canif_status_run()        → 逐端口 bus->status → 置 bus_off/status_error → 离线、状态读失败或断链代际变化时清软件 TX
canif_rx_run()            → 逐端口 dispatch
canif_tx_run()            → 非空端口先同步一次状态 → can_tx_peek → bus->send → observe_busy → 释放/通知

—— 内部支撑 ——

find_port(bus,ch)      ← canif_find / queue_tx / canif_rx_fence_arm   双重身份查找（对象优先）
valid_frame(msg)       ← receive / queue_tx      DLC≤8、ide/rtr≤1、ID 按帧格式上限
receive(bus,msg)       ← Driver 的 CAN_IOCTL_ISR_RX0 回调   canif_find → find_port 查通道；校验后 can_rx_push 入队并计数
queue_tx(ch,msg,latest)← canif_send / canif_send_latest   离线拒绝→can_tx_push(_latest)→统计峰值
select_route(ch,tail,msg)← dispatch   掩码匹配 ((key ^ cid) & mask) == 0，逐路由推进 fence
dispatch(port)         ← canif_rx_run   每轮每路最多 N 帧；can_rx_pop 归还槽位 → select_route → 回调
observe_busy(port,busy)← canif_tx_run / canif_status_run   连续忙时长，跨零无符号差


比如
产品 comm_init   → canif_init(comm_ports, comm_port_count, comm_routes, comm_route_count)
EVB comm_rx_run  → canif_status_run（仅 elapsed_ms > 0）；随后直接调用 canif_rx_run
产品 comm_tx_run → canif_tx_run
EVB diag_offline → canif_find(&can0) 判断 bus_off/status_error
EVB comm.c 的 dbc_send → canif_send / canif_send_latest；将入队结果译为 DBC_TX_*
Driver 中断      → receive() 回调（由 canif_init 安装）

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
 /* 中断回调：只入队，不做路由。 */
static void receive(const can_bus_t *bus, can_msg_t *msg)
{
	canif_channel_t *port = canif_find(bus);
	if (!port)
		return;
	if (!valid_frame(msg)) {
		++port->rx_drop;
		return;
	}
	unsigned depth = can_rx_push(&port->rx_buf, msg, time_now_ms());
	if (depth == 0) {
		++port->rx_drop;
		return;
	}
	++port->received;
	if (depth > port->rx_peak)
		port->rx_peak = depth;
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
		can_rx_init(&port->rx_buf);
		can_tx_init(&port->tx_buf);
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
#if CONFIG_CPU_CVM0146 == 1
		port->bus_off_generation = 0;
#endif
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
	/* All queues are empty: establish the generation before admitting the first frame. */
	canif_status_run();
	return 0;
}

/*
 * 从队尾往前找相同 ID、IDE、RTR 的周期帧：
 *   旧周期帧 -> 主动帧 -> 周期帧  只能更新最后一帧
 *   旧周期帧 -> 主动帧           新状态必须排在主动帧后面
 * 该规则由 can_tx_push_latest 执行；CanIf 只负责结果翻译与统计。
 */
static canif_tx_result_t queue_tx(unsigned channel, const can_msg_t *msg, bool latest)
{
	canif_channel_t *port = find_port(NULL, channel);
	if (!port || !valid_frame(msg))
		return CANIF_TX_INVALID;

	if (port->bus_off || port->status_error) {
		++port->tx_drop;
		return CANIF_TX_OFFLINE;
	}

	can_tx_push_result_t result;
	if (latest)
		result = can_tx_push_latest(&port->tx_buf, msg);
	else
		result = can_tx_push(&port->tx_buf, msg);

	if (result == CAN_TX_PUSH_REPLACED)
		return CANIF_TX_ACCEPTED;
	if (result == CAN_TX_PUSH_APPENDED) {
		const unsigned depth = can_tx_count(&port->tx_buf);
		if (depth > port->tx_peak)
			port->tx_peak = depth;
		return CANIF_TX_ACCEPTED;
	}
	if (result == CAN_TX_PUSH_FULL) {
		++port->tx_drop;
		return CANIF_TX_BUSY;
	}
	return CANIF_TX_INVALID;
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
	fence->first_new = can_rx_position(&port->rx_buf);
	fence->armed = true;
	return true;
}

unsigned canif_tx_pending(const canif_channel_t *port)
{
	if (port == NULL)
		return 0;
	return can_tx_count(&port->tx_buf);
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
		can_msg_t msg;
		uint32_t received_ms;
		unsigned frame_slot;
		/* 先取走报文和时间再归还位置。回调执行时，中断可以再次写入。 */
		if (!can_rx_pop(&port->rx_buf, &msg, &received_ms, &frame_slot))
			break;

		const canif_route_t *match = select_route(channel, frame_slot, &msg);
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

#if CONFIG_CPU_CVM0146 == 1
/**
 * @brief Invalidate pending software TX on an unreadable, offline or newly recovered port.
 * @param port Foreground channel; hardware-owned mailboxes are outside this queue.
 */
static void sync_tx_status(canif_channel_t *port)
{
	can_status_t status;
	bool discard = true;

	port->status_error = true;
	if (port->bus->status != NULL) {
		if (port->bus->status(&status) == 0) {
			port->status_error = false;
			port->bus_off = status.state >= CAN_NODE_BUS_OFF;
			discard = port->bus_off || status.bus_off_generation != port->bus_off_generation;
			port->bus_off_generation = status.bus_off_generation;
		}
	}
	if (discard) {
		observe_busy(port, false);
		port->tx_drop += can_tx_clear(&port->tx_buf);
	}
}
#endif

void canif_status_run(void)
{
#if CONFIG_CPU_CVM0146 == 1
	for (unsigned i = 0; i < port_count; ++i)
		sync_tx_status(&ports[i]);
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
#if CONFIG_CPU_CVM0146 == 1
		if (can_tx_count(&port->tx_buf) == 0U)
			continue;
		sync_tx_status(port);
#endif
		for (;;) {
			if (port->bus_off || port->status_error)
				break;
			const can_msg_t *msg = can_tx_peek(&port->tx_buf);
			if (msg == NULL)
				break;
			int result = port->bus->send(msg);
			observe_busy(port, result == CAN_SEND_BUSY);
			if (result == CAN_SEND_BUSY)
				break;

			if (result == CAN_SEND_OK) {
				(void)can_tx_pop(&port->tx_buf);
				++port->submitted;
				continue;
			}

			/* 失败回调只借用本次帧，先复制再释放槽位，避免槽被覆盖后读错。 */
			can_msg_t failed;
			const bool notify = port->tx_failed != NULL;
			if (notify)
				failed = *msg;
			(void)can_tx_pop(&port->tx_buf);
			++port->tx_errors;
			++port->tx_drop;
			if (notify)
				port->tx_failed(&failed);
		}
	}
}
