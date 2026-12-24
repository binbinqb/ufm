#include <assert.h>
#include "ulp/can.h"

typedef struct {
    uint8_t tx_count, tx_base;
} cvm_can_t;

static cvm_can_t dev = {.tx_base=16};
static unsigned attempts;
static int second_result;

static int can_send_mb(uint8_t mb, uint32_t id, uint32_t ide,
                           uint32_t rtr, uint16_t len, const uint8_t *data)
{
    assert(mb == dev.tx_base + attempts);
    assert(id == 0x123 && ide && rtr == 0 && len == 8 && data[0] == 7);
    ++attempts;
    if (attempts == 1)
        return CAN_SEND_BUSY;
    return second_result;
}

#include "send.inc"

int main(void)
{
    can_msg_t m = {.id=0x123, .ide=1, .dlc=8, .data={7}};
    assert(can_send(&m) == CAN_SEND_ERROR);
    dev.tx_count = 2;
    assert(can_send(NULL) == CAN_SEND_INVALID);
    assert(can_send_slot(2, &m) == CAN_SEND_INVALID);
    assert(can_send_slot(-1, &m) == CAN_SEND_INVALID);
    m.ide = 2;
    assert(can_send(&m) == CAN_SEND_INVALID);
    m.ide = 1;
    m.rtr = 1;
    assert(can_send(&m) == CAN_SEND_INVALID && attempts == 0);
    m.rtr = 0;
    m.id = CAN_CID_RTR | 0x123;
    assert(can_send(&m) == CAN_SEND_INVALID && attempts == 0);
    m.id = 0x123;
    m.rtr = 2;
    assert(can_send(&m) == CAN_SEND_INVALID);
    m.rtr = 0;
    m.dlc = 9;
    assert(can_send(&m) == CAN_SEND_INVALID);
    m.dlc = 8;
    m.id |= 1u << 29;
    assert(can_send(&m) == CAN_SEND_INVALID && attempts == 0);
    m.id &= ~(1u << 29);
    second_result = CAN_SEND_BUSY;
    assert(can_send(&m) == CAN_SEND_BUSY && attempts == 2);
    attempts = 0;
    second_result = CAN_SEND_OK;
    assert(can_send(&m) == CAN_SEND_OK && attempts == 2);
    attempts = 0;
    dev.tx_count = 3;
    second_result = CAN_SEND_ERROR;
    assert(can_send(&m) == CAN_SEND_ERROR && attempts == 2);
    return 0;
}
