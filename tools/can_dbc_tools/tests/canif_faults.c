#include <assert.h>
#include <stdarg.h>
#include "canif.h"

static can_rx_handler_t irq;
static can_rx_handler_t irq3;
static unsigned received3;
static bool fail_registration = true;
static bool status_failed;
static can_node_state_t state;
static int send_result;
static unsigned now, sent, failures, diagnostics, ordinary, observed;
static can_msg_t submitted[8];

uint32_t time_now_ms(void)
{
    return now;
}

static int install0(int cmd, ...)
{
    assert(cmd == CAN_IOCTL_ISR_RX0);
    va_list args;
    va_start(args, cmd);
    irq = va_arg(args, can_rx_handler_t);
    va_end(args);
    if (irq && fail_registration) {
        can_msg_t stale = {.id = 7};
        irq(&can0, &stale);
    }
    return 0;
}

static int install3(int cmd, ...)
{
    assert(cmd == CAN_IOCTL_ISR_RX0);
    if (fail_registration)
        return -1;
    va_list args;
    va_start(args, cmd);
    irq3 = va_arg(args, can_rx_handler_t);
    va_end(args);
    return 0;
}

static int send0(const can_msg_t *msg)
{
    if (send_result != CAN_SEND_OK)
        return send_result;
    assert(sent < 8);
    submitted[sent++] = *msg;
    return CAN_SEND_OK;
}

static uint8_t sent3[8];
static unsigned sent3_count;

static int send3(const can_msg_t *msg)
{
    assert(msg->id == 0x123);
    assert(sent3_count < sizeof(sent3));
    sent3[sent3_count++] = msg->data[0];
    return CAN_SEND_OK;
}

static int read0(can_status_t *s)
{
    if (status_failed)
        return -1;
    s->bus_off_generation = 0;
    s->state = state;
    return 0;
}

static int read3(can_status_t *s)
{
    s->bus_off_generation = 0;
    s->state = CAN_NODE_ERROR_ACTIVE;
    return 0;
}

const can_bus_t can0 = {.ioctl=install0, .send=send0, .status=read0};
const can_bus_t can3 = {.ioctl=install3, .send=send3, .status=read3};

static void failed(const can_msg_t *msg)
{
    assert(msg->id == 0x123);
    ++failures;
}

static void observer(const can_bus_t *bus, can_msg_t *msg)
{
    assert(bus == &can0 && msg->dlc <= 8);
    ++observed;
}

static void diag(unsigned ch, const can_msg_t *msg, uint32_t stamp)
{
    assert(ch == 0 && msg->id == 0x7e0 && stamp == 2);
    ++diagnostics;
    /* 分发期间再到一帧，当前报文和时间戳仍须有效。 */
    can_msg_t next = {.id=0x7e0, .ide=1};
    now = 4;
    irq(&can0, &next);
    assert(!msg->ide && stamp == 2);
}

static void data(unsigned ch, const can_msg_t *msg, uint32_t stamp)
{
    assert(ch == 0 && stamp == 3 + ordinary);
    if (ordinary == 0)
        assert(msg->id == 0x100);
    else
        assert(msg->id == 0x7e0 && msg->ide);
    ++ordinary;
}

static void data3(unsigned ch, const can_msg_t *msg, uint32_t stamp)
{
    assert(ch == 3 && msg->id == 0x100);
    assert(stamp == 11 + received3 * 2);
    assert(msg->dlc == 1 && msg->data[0] == received3);
    ++received3;
}

static void test_rx(void)
{
    static canif_rx_fence_t fence = {0};
    static canif_rx_fence_t fence3 = {0};
    static const canif_route_t routes[] = {
        {.cid=0x7e0, .mask=CAN_MSK_SID | CAN_MSK_IDE | CAN_MSK_RTR, .receive=diag},
        {.mask=CAN_MSK_RTR, .receive=data, .rx_fence=&fence},
        {.channel=3, .mask=CAN_MSK_RTR, .receive=data3, .rx_fence=&fence3}
    };
    static canif_channel_t ports[] = {
        {.bus=&can0, .channel=0, .observer=observer, .tx_failed=failed},
        {.bus=&can3, .channel=3}
    };
    assert(canif_init(ports, 2, routes, 3) != 0 && !irq);
    assert(canif_find(&can0) == NULL);
    assert(canif_find(&can3) == NULL);
    assert(!canif_rx_fence_arm(0, &fence));
    fail_registration = false;
    const canif_route_t missing = {.channel=1, .receive=data};
    assert(canif_init(ports, 2, &missing, 1) != 0);
    ports[1].channel = 0;
    assert(canif_init(ports, 2, routes, 2) != 0);
    ports[1].channel = 3;
    assert(!irq && !irq3);
    assert(canif_init(ports, 2, routes, 3) == 0);
    const can_bus_t unknown = {0};
    assert(canif_find(NULL) == NULL);
    assert(canif_find(&unknown) == NULL);
    assert(canif_find(&can0) == &ports[0]);
    assert(canif_find(&can3) == &ports[1]);
    assert(canif_init(ports, 2, routes, 3) != 0);
    assert(!canif_rx_fence_arm(0, NULL));
    assert(canif_send(0, NULL) == CANIF_TX_INVALID);
    irq(&unknown, NULL);
    irq(NULL, NULL);
    assert(ports[0].rx_drop == 0);
    canif_rx_run();
    assert(!observed && !ports[0].received);
    can_msg_t m = {.id=0x100};
    irq(&can0, &m);
    assert(canif_rx_fence_arm(0, &fence));
    canif_rx_run();
    assert(!ordinary && observed == 1);
    now = 2;
    m.id = 0x7e0;
    irq(&can0, &m);
    now = 3;
    m.id = 0x100;
    irq(&can0, &m);
    irq(&can0, &m);
    canif_rx_run();
    assert(diagnostics == 1 && ordinary == 1 && !fence.armed);
    canif_rx_run();
    assert(ordinary == 2 && observed == 4 && ports[0].rx_drop == 1);
    m.dlc = 9;
    irq(&can0, &m);
    assert(ports[0].rx_drop == 2);
    assert(ports[0].rx_peak == CONFIG_CANIF_RX_QUEUE_SIZE);

    /* CAN3 与 CAN0 使用同一 ID。反复跨过队尾，每次只交付重新使能后的新帧。 */
    assert(!canif_rx_fence_arm(1, &fence3));
    m.id = 0x100;
    m.dlc = 1;
    for (unsigned i = 0; i < 6; ++i) {
        now = 10 + i * 2;
        m.data[0] = 0xff;
        irq3(&can3, &m);
        assert(canif_rx_fence_arm(3, &fence3));
        ++now;
        m.data[0] = (uint8_t)i;
        irq3(&can3, &m);
        canif_rx_run();
        assert(received3 == i + 1 && !fence3.armed);
    }
    assert(!ports[1].rx_drop && ordinary == 2 && observed == 4);
}

static void test_tx(void)
{
    canif_channel_t *p = canif_find(&can0);
    canif_channel_t *q = canif_find(&can3);
    can_msg_t m = {.id=0x123, .dlc=1, .data={1}};
    assert(canif_send(1, &m) == CANIF_TX_INVALID);
    assert(canif_send_latest(0, &m) == CANIF_TX_ACCEPTED);
    m.data[0] = 2;
    assert(canif_send(0, &m) == CANIF_TX_ACCEPTED);
    m.data[0] = 3;
    assert(canif_send_latest(0, &m) == CANIF_TX_ACCEPTED);
    m.ide = 1;
    assert(canif_send_latest(0, &m) == CANIF_TX_ACCEPTED);
    m.ide = 0;
    m.rtr = 1;
    assert(canif_send_latest(0, &m) == CANIF_TX_ACCEPTED);
    m.rtr = 0;
    m.data[0] = 4;
    assert(canif_send(0, &m) == CANIF_TX_BUSY);
    assert(canif_send_latest(0, &m) == CANIF_TX_ACCEPTED);
    assert(canif_send(3, &m) == CANIF_TX_ACCEPTED);
    now = UINT32_MAX - 3u;
    send_result = CAN_SEND_BUSY;
    canif_tx_run();
    assert(!sent && can_tx_count(&p->tx_buf) == 5 && q->submitted == 1);
    assert(p->tx_peak == 5 && p->tx_busy && !q->tx_busy);
    now = 0;
    canif_tx_run();
    assert(p->busy_start_ms == UINT32_MAX - 3u && p->busy_max_ms == 4u);
    now = 5;
    canif_tx_run();
    assert(p->busy_max_ms == 9 && can_tx_count(&p->tx_buf) == 5);
    now = 7;
    send_result = CAN_SEND_OK;
    canif_tx_run();
    assert(!p->tx_busy && p->busy_max_ms == 11);
    assert(sent == 5 && submitted[0].data[0] == 1 && submitted[1].data[0] == 2);
    assert(submitted[2].data[0] == 4 && submitted[3].ide && submitted[4].rtr);

    send_result = CAN_SEND_ERROR;
    for (unsigned i = 0; i < 2; ++i) {
        assert(canif_send(0, &m) == CANIF_TX_ACCEPTED);
        canif_tx_run();
    }
    assert(p->tx_errors == 2 && failures == 2 && can_tx_count(&p->tx_buf) == 0);
    assert(canif_send(0, &m) == CANIF_TX_ACCEPTED);
    send_result = CAN_SEND_BUSY;
    canif_tx_run();
    now += 20;
    state = CAN_NODE_BUS_OFF;
    canif_status_run();
    assert(!p->tx_busy && p->busy_max_ms == 20);
    assert(can_tx_count(&p->tx_buf) == 0 && p->bus_off && p->tx_drop == 4);
    assert(canif_send(0, &m) == CANIF_TX_OFFLINE);
    state = CAN_NODE_ERROR_ACTIVE;
    status_failed = true;
    canif_status_run();
    assert(p->status_error && p->bus_off && !q->status_error);
    status_failed = false;
    canif_status_run();
    send_result = CAN_SEND_OK;
    canif_tx_run();
    assert(sent == 5 && !p->bus_off && !p->status_error);
    m.id = 0x800;
    assert(canif_send(0, &m) == CANIF_TX_INVALID);
    m.ide = 1;
    m.id = CAN_MSK_EID;
    assert(canif_send(0, &m) == CANIF_TX_ACCEPTED);
    canif_tx_run();
    assert(sent == 6);
    ++m.id;
    assert(canif_send(0, &m) == CANIF_TX_INVALID);
}

static void test_tx_wrap(void)
{
    canif_channel_t *port = canif_find(&can3);
    can_msg_t msg = {.id=0x123, .dlc=1};
    const unsigned capacity = CONFIG_CANIF_TX_QUEUE_SIZE;

    /* Drive the queue head to the last physical slot through observable sends. */
    sent3_count = 0;
    for (unsigned i = 0; i + 1U < capacity; ++i) {
        assert(canif_send(3, &msg) == CANIF_TX_ACCEPTED);
        canif_tx_run();
    }
    sent3_count = 0;
    msg.data[0] = 1;
    assert(canif_send_latest(3, &msg) == CANIF_TX_ACCEPTED);
    msg.data[0] = 2;
    assert(canif_send(3, &msg) == CANIF_TX_ACCEPTED);
    msg.data[0] = 3;
    assert(canif_send_latest(3, &msg) == CANIF_TX_ACCEPTED);
    msg.data[0] = 4;
    assert(canif_send_latest(3, &msg) == CANIF_TX_ACCEPTED);
    assert(can_tx_count(&port->tx_buf) == 3);
    canif_tx_run();
    assert(can_tx_count(&port->tx_buf) == 0);
    assert(sent3_count == 3 && sent3[0] == 1 && sent3[1] == 2 && sent3[2] == 4);
}

int main(void)
{
    test_rx();
    test_tx();
    test_tx_wrap();
    return 0;
}
