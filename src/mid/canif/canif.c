#include "canif.h"

static canif_channel_t *ports;
static unsigned nports;
static const canif_route_t *table;
static unsigned nroutes;

canif_channel_t *canif_find(const can_bus_t *bus)
{
	for (unsigned i = 0; i < nports; ++i)
		if (ports[i].bus == bus)
			return &ports[i];
	return NULL;
}

static int valid(const can_msg_t *m)
{
	return m && m->dlc <= 8 && m->id <= (m->ide ? CAN_MSK_EID : CAN_MSK_SID);
}

static void receive(const can_bus_t *bus, can_msg_t *msg)
{
	canif_channel_t *p = canif_find(bus);
	if (!p)
		return;
	unsigned head = __atomic_load_n(&p->head, __ATOMIC_RELAXED);
	unsigned next = (head + 1) % (CONFIG_CANIF_RX_QUEUE_SIZE + 1);
	if (!valid(msg) || next == __atomic_load_n(&p->tail, __ATOMIC_ACQUIRE)) {
		++p->rx_drop;
		return;
	}
	p->rx_ms[head] = time_get(0);
	p->rx[head] = *msg;
	++p->received;
	__atomic_store_n(&p->head, next, __ATOMIC_RELEASE);
}

int canif_init(canif_channel_t *channels, unsigned count,
		const canif_route_t *routes, unsigned route_count)
{
	if (!channels || !count || ports || (!routes && route_count))
		return -1;
	for (unsigned i = 0; i < count; ++i) {
		if (!channels[i].bus || !channels[i].bus->ioctl || !channels[i].bus->send)
			return -1;
		for (unsigned j = 0; j < i; ++j)
			if (channels[i].bus == channels[j].bus)
				return -1;
	}
	for (unsigned i = 0; i < route_count; ++i)
		if (routes[i].channel >= count || (!routes[i].receive && !routes[i].receive_timed))
			return -1;
	ports = channels;
	nports = count;
	table = routes;
	nroutes = route_count;
	for (unsigned i = 0; i < count; ++i) {
		ports[i].index = i;
		if (ports[i].bus->ioctl(CAN_IOCTL_ISR_RX0, receive)) {
			while (i)
				ports[--i].bus->ioctl(CAN_IOCTL_ISR_RX0, (can_rx_handler_t)0);
			nports = 0;
			ports = NULL;
			return -1;
		}
	}
	return 0;
}

static canif_tx_result_t queue_tx(unsigned channel, const can_msg_t *msg, bool latest)
{
    if (channel >= nports || !valid(msg))
    {
        return CANIF_TX_INVALID;
    }
    canif_channel_t *p = &ports[channel];
    if (p->bus_off)
    {
        ++p->tx_drop;
        return CANIF_TX_OFFLINE;
    }

    if (latest)
    {
        for (unsigned i = p->pending; i > 0; --i)
        {
            const unsigned slot = (p->first + i - 1u) % CONFIG_CANIF_TX_QUEUE_SIZE;
            can_msg_t *queued = &p->tx[slot];

            if (queued->id == msg->id && queued->ide == msg->ide && queued->rtr == msg->rtr)
            {
                /* Do not move a new state ahead of an explicit send of the same ID. */
                if (!p->tx_latest[slot])
                {
                    break;
                }
                *queued = *msg;
                return CANIF_TX_ACCEPTED;
            }
        }
    }

    if (p->pending == CONFIG_CANIF_TX_QUEUE_SIZE)
    {
        ++p->tx_drop;
        return CANIF_TX_BUSY;
    }
    const unsigned slot = (p->first + p->pending) % CONFIG_CANIF_TX_QUEUE_SIZE;
    p->tx[slot] = *msg;
    p->tx_latest[slot] = latest;
    ++p->pending;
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
    if (channel >= nports || !fence)
    {
        return false;
    }

    /* The producer's head points to the first slot not yet published. */
    fence->first_new = __atomic_load_n(&ports[channel].head, __ATOMIC_ACQUIRE);
    fence->armed = true;
    return true;
}

static void dispatch(unsigned channel, canif_channel_t *p)
{
	for (unsigned budget = CONFIG_CANIF_RX_QUEUE_SIZE; budget; --budget) {
		unsigned tail = __atomic_load_n(&p->tail, __ATOMIC_RELAXED);
		if (tail == __atomic_load_n(&p->head, __ATOMIC_ACQUIRE))
			break;
		can_msg_t m = p->rx[tail];
		uint32_t stamp = p->rx_ms[tail];
		__atomic_store_n(&p->tail, (tail + 1) % (CONFIG_CANIF_RX_QUEUE_SIZE + 1), __ATOMIC_RELEASE);
		uint32_t key = m.id | (m.ide ? CAN_CID_IDE : 0) | (m.rtr ? CAN_CID_RTR : 0);
		for (unsigned j = 0; j < nroutes; ++j) {
			const canif_route_t *r = &table[j];
			if (channel != r->channel)
				continue;

			/* Advance the boundary even when the first new frame is for another route. */
			canif_rx_fence_t *fence = r->rx_fence;
			if (fence && fence->armed) {
				if (tail != fence->first_new)
					continue;
				fence->armed = false;
			}
			if ((key ^ r->cid) & r->mask)
				continue;
			if (r->receive)
				r->receive(channel, &m);
			else
				r->receive_timed(channel, &m, stamp);
		}
		if (p->observer)
			p->observer(p->bus, &m);
	}
}

void canif_run(void)
{
	canif_rx_run();
	canif_tx_run();
}

void canif_rx_run(void)
{
	for (unsigned i = 0; i < nports; ++i)
		dispatch(i, &ports[i]);
}

void canif_tx_run(void)
{
	for (unsigned i = 0; i < nports; ++i) {
		canif_channel_t *p = &ports[i];
		while (p->pending && !p->bus_off) {
			if (p->bus->send(&p->tx[p->first]))
				break;
			p->first = (p->first + 1) % CONFIG_CANIF_TX_QUEUE_SIZE;
			--p->pending;
			++p->submitted;
		}
	}
}
