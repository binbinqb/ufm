/**
 * @file    isotp_tp1.c
 * @brief   Exercise Classic CAN ISO-TP admission, ownership and flow control.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-24
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "isotp.h"
#include "uds_elapsed.h"

#define PHYS (0x7E0U)
#define FUNC (0x7DFU)
#define RESP (0x7E8U)

static IsoTpType tp;
static UdsType uds;
static uint8_t tx[4096], rx[4096], payload[4096], out[4096];
static int64_t now;
static int8_t send_result;
static unsigned sent;
static uint8_t frame[8], frame_len;

static int8_t submit(uint32_t id, const uint8_t *data, uint8_t len)
{
    assert(id == RESP);
    assert(len >= 2U && len <= 8U);
    ++sent;
    frame_len = len;
    memcpy(frame, data, len);
    return send_result;
}

static int64_t clock_ms(void)
{
    return now;
}

static IsoTp_Params params(void)
{
    IsoTp_Params p = {
        .blockSize = 8U, .recvPhysId = PHYS, .recvFuncId = FUNC,
        .sendid = RESP, .sendBuf = tx, .sendBufSize = sizeof(tx),
        .recvBuf = rx, .recvBufSize = sizeof(rx),
        .sendCanMsg = submit, .getTimeMs = clock_ms
    };
    return p;
}

static void setup(uint16_t tx_cap, uint16_t rx_cap, uint8_t bs, bool padding)
{
    IsoTp_Params p = params();
    p.sendBufSize = tx_cap;
    p.recvBufSize = rx_cap;
    p.blockSize = bs;
    p.framePadding = padding;
    now = 0;
    sent = 0;
    send_result = ISOTP_RET_OK;
    memset(tx, 0xCC, sizeof(tx));
    memset(rx, 0xA5, sizeof(rx));
    memset(out, 0xA5, sizeof(out));
    for (unsigned i = 0; i < sizeof(payload); ++i)
        payload[i] = (uint8_t)i;
    assert(IsoTp_Init(&tp, &p) == ISOTP_RET_OK);
    assert(tp.ready);
}

static void sf(uint32_t id, uint8_t value)
{
    uint8_t data[3] = { 2U, value, 0x55U };
    IsoTp_HandleIncomingCanMsg(&tp, id, data, sizeof(data));
}

static void ff(uint32_t id, uint16_t len)
{
    uint8_t data[8] = {0x10U, 0U, 0U, 1U, 2U, 3U, 4U, 5U};
    data[0] |= (uint8_t)(len >> 8);
    data[1] = (uint8_t)len;
    IsoTp_HandleIncomingCanMsg(&tp, id, data, sizeof(data));
}

static void cf(uint32_t id, uint8_t sn, uint8_t first, uint8_t len)
{
    uint8_t data[8] = {0};
    data[0] = (uint8_t)(0x20U | sn);
    for (unsigned i = 1; i < sizeof(data); ++i)
        data[i] = (uint8_t)(first + i - 1U);
    IsoTp_HandleIncomingCanMsg(&tp, id, data, len);
}

static void fc(uint32_t id, uint8_t fs, uint8_t bs, uint8_t stmin)
{
    uint8_t data[3] = {(uint8_t)(0x30U | fs), bs, stmin};
    IsoTp_HandleIncomingCanMsg(&tp, id, data, sizeof(data));
}

static void take(uint16_t size, bool functional)
{
    bool address = !functional;
    uint16_t actual = 0U;
    assert(IsoTp_Receive(&tp, &address, out, size, &actual) == ISOTP_RET_OK);
    assert(actual == size && address == functional);
    assert(IsoTp_Receive(&tp, &address, out, size, &actual) == ISOTP_RET_NO_DATA);
}

static void no_data(void)
{
    bool address = true;
    uint16_t actual = 0xEEEEU;
    assert(IsoTp_Receive(&tp, &address, out, sizeof(out), &actual) == ISOTP_RET_NO_DATA);
    assert(address && actual == 0xEEEEU);
}

static void invalid_init(IsoTp_Params p)
{
    unsigned before = sent;
    assert(IsoTp_Init(&tp, &p) == ISOTP_RET_ERROR);
    assert(!tp.ready);
    assert(IsoTp_Send(&tp, payload, 2U) != ISOTP_RET_OK);
    sf(PHYS, 0x44U);
    IsoTp_Poll(&tp);
    IsoTp_Abort(&tp);
    assert(sent == before);
    IsoTp_Params good = params();
    assert(IsoTp_Init(&tp, &good) == ISOTP_RET_OK);
}

static void test_init(void)
{
    setup(4096U, 4096U, 8U, false);
    IsoTp_Params p = params();
    assert(IsoTp_Init(NULL, &p) == ISOTP_RET_ERROR);
    assert(IsoTp_Init(&tp, NULL) == ISOTP_RET_ERROR);
    assert(!tp.ready);
    assert(IsoTp_Send(NULL, payload, 2U) != ISOTP_RET_OK);
    IsoTp_Poll(NULL);
    IsoTp_Abort(NULL);
    IsoTp_HandleIncomingCanMsg(NULL, PHYS, payload, 8U);

    p = params(); p.sendBuf = NULL; invalid_init(p);
    p = params(); p.recvBuf = NULL; invalid_init(p);
    p = params(); p.sendBufSize = 0U; invalid_init(p);
    p = params(); p.recvBufSize = 0U; invalid_init(p);
    p = params(); p.sendCanMsg = NULL; invalid_init(p);
    p = params(); p.getTimeMs = NULL; invalid_init(p);
    p = params(); p.recvPhysId = 0x800U; invalid_init(p);
    p = params(); p.recvFuncId = 0x800U; invalid_init(p);
    p = params(); p.sendid = 0x800U; invalid_init(p);
    p = params(); p.recvFuncId = PHYS; invalid_init(p);
    p = params(); p.sendid = PHYS; invalid_init(p);
    p = params(); p.sendid = FUNC; invalid_init(p);
    assert(IsoTp_Send(&tp, payload, 2U) == ISOTP_RET_OK);

    Uds_ParamsType cfg = {.isotpParams = params()};
    assert(Uds_Init(NULL, &cfg) == ISOTP_RET_ERROR);
    assert(Uds_Init(&uds, &cfg) == ISOTP_RET_OK && uds.active);
    Uds_Tick(&uds);
    uds_advance_ms(&uds, 3U);
    assert(uds.timeStamp_ms == 4);
    cfg.isotpParams.sendBufSize = 0U;
    assert(Uds_Init(&uds, &cfg) == ISOTP_RET_ERROR && !uds.active);
    assert(!uds.isotp.ready);
    Uds_Tick(&uds);
    uds_advance_ms(&uds, 3U);
    Uds_Run(&uds);
    assert(uds.timeStamp_ms == 4);
    Uds_Tick(NULL);
    uds_advance_ms(NULL, 3U);
    Uds_Run(NULL);
    cfg.isotpParams = params();
    assert(Uds_Init(&uds, &cfg) == ISOTP_RET_OK && uds.active);
    assert(uds.timeStamp_ms == 0);
    assert(Uds_Init(&uds, NULL) == ISOTP_RET_ERROR && !uds.active);
}

static void test_send(void)
{
    setup(4096U, 4096U, 8U, false);
    assert(IsoTp_Send(&tp, payload, 0U) == ISOTP_RET_LENGTH);
    assert(IsoTp_Send(&tp, NULL, 2U) == ISOTP_RET_ERROR);
    assert(IsoTp_SendWithId(&tp, PHYS, payload, 2U) == ISOTP_RET_ERROR);
    assert(IsoTp_Send(&tp, payload, 4096U) == ISOTP_RET_OVERFLOW);
    assert(sent == 0U && tx[0] == 0xCCU);
    assert(IsoTp_Send(&tp, payload, 4095U) == ISOTP_RET_OK);
    assert(frame[0] == 0x1FU && frame[1] == 0xFFU && frame_len == 8U);
    assert(tp.sendOffset == 6U);
    assert(IsoTp_Send(&tp, payload, 2U) == ISOTP_RET_INPROGRESS);
    assert(tp.sendSize == 4095U && tp.sendOffset == 6U);
    IsoTp_Abort(&tp);
    assert(IsoTp_Send(&tp, payload, 8U) == ISOTP_RET_OK);
    assert(tp.sendOffset == 6U);
    fc(PHYS, 0U, 0U, 0U);
    IsoTp_Poll(&tp);
    assert(frame[0] == 0x21U && frame[1] == 6U && frame[2] == 7U);
    assert(frame_len == 3U);

    send_result = ISOTP_RET_ERROR;
    assert(IsoTp_Send(&tp, payload, 2U) == ISOTP_RET_ERROR);
    assert(tp.sendProtocolResult != 0 && tp.sendStatus != 0);
    assert(IsoTp_Send(&tp, payload, 8U) == ISOTP_RET_ERROR);
    assert(tp.sendOffset == 0U && tp.sendProtocolResult != 0);
    send_result = ISOTP_RET_OK;
    assert(IsoTp_Send(&tp, payload, 2U) == ISOTP_RET_OK);
    assert(tp.sendStatus == 0U && tp.sendProtocolResult == 0);

    setup(1U, 1U, 1U, true);
    assert(IsoTp_Send(&tp, payload, 2U) == ISOTP_RET_OVERFLOW);
    assert(IsoTp_SendWithId(&tp, RESP, payload, 1U) == ISOTP_RET_OK);
    assert(frame_len == 8U && frame[0] == 1U && frame[2] == 0U);
}

static void test_receive(void)
{
    setup(16U, 1U, 8U, false);
    sf(PHYS, 0x22U);
    assert(rx[0] == 0xA5U && rx[1] == 0xA5U);
    no_data();

    setup(16U, 8U, 8U, false);
    sf(PHYS, 0x22U);
    sf(FUNC, 0x10U);
    ff(PHYS, 9U);
    cf(PHYS, 1U, 6U, 3U);
    assert(sent == 0U);
    bool func = true;
    uint16_t size = 0xEEEEU;
    assert(IsoTp_Receive(&tp, &func, out, 1U, &size) == ISOTP_RET_OVERFLOW);
    assert(IsoTp_Receive(&tp, NULL, out, 8U, &size) == ISOTP_RET_ERROR);
    assert(IsoTp_Receive(&tp, &func, NULL, 8U, &size) == ISOTP_RET_ERROR);
    assert(IsoTp_Receive(&tp, &func, out, 8U, NULL) == ISOTP_RET_ERROR);
    assert(func && size == 0xEEEEU && out[0] == 0xA5U);
    take(2U, false);
    assert(out[0] == 0x22U && out[1] == 0x55U);
    sf(FUNC, 0x3EU);
    take(2U, true);
    sf(PHYS, 0x22U);
    IsoTp_Abort(&tp);
    no_data();

    setup(32U, 32U, 8U, false);
    ff(PHYS, 9U);
    assert(sent == 1U && frame_len == 3U && frame[0] == 0x30U);
    int64_t deadline = tp.receiveTimerCr;
    uint8_t unknown[8] = {0x40U}, short_ff[3] = {0x10U, 9U};
    uint8_t bad_sf[2] = {7U, 1U};
    now = 5;
    sf(FUNC, 0x10U);
    sf(0x701U, 0x10U);
    ff(FUNC, 9U);
    IsoTp_HandleIncomingCanMsg(&tp, PHYS, unknown, sizeof(unknown));
    IsoTp_HandleIncomingCanMsg(&tp, PHYS, short_ff, sizeof(short_ff));
    IsoTp_HandleIncomingCanMsg(&tp, PHYS, bad_sf, sizeof(bad_sf));
    cf(PHYS, 1U, 6U, 2U);
    assert(tp.receiveOffset == 6U && tp.receiveSN == 1U);
    assert(tp.receiveTimerCr == deadline && sent == 1U && tp.receiveProtocolResult == 0);
    cf(PHYS, 1U, 6U, 4U);
    take(9U, false);
    for (unsigned i = 0; i < 9U; ++i) assert(out[i] == i);

    ff(PHYS, 9U);
    sf(PHYS, 0x22U);
    take(2U, false);
    assert(out[0] == 0x22U);
    ff(PHYS, 9U);
    now = 8;
    ff(PHYS, 15U);
    assert(tp.receiveSize == 15U && tp.receiveOffset == 6U);
    assert(tp.receiveSN == 1U && tp.receiveProtocolResult == 0 && tp.receiveTimerCr == 108);
    cf(PHYS, 1U, 6U, 8U);
    cf(PHYS, 2U, 13U, 3U);
    take(15U, false);
    ff(PHYS, 8U);
    cf(PHYS, 2U, 6U, 3U);
    no_data();
    assert(tp.receiveProtocolResult != 0);
}

static void test_fc_failure(void)
{
    setup(32U, 32U, 1U, false);
    send_result = ISOTP_RET_ERROR;
    ff(PHYS, 8U);
    assert(tp.receiveProtocolResult != 0);
    cf(PHYS, 1U, 6U, 3U);
    no_data();
    send_result = ISOTP_RET_OK;
    ff(PHYS, 15U);
    send_result = ISOTP_RET_ERROR;
    cf(PHYS, 1U, 6U, 8U);
    assert(tp.receiveProtocolResult != 0);
    cf(PHYS, 2U, 13U, 3U);
    no_data();

    setup(32U, 8U, 1U, true);
    ff(PHYS, 9U);
    assert(sent == 1U && frame[0] == 0x32U && tp.receiveProtocolResult != 0);
    no_data();

    /* Invalid replacement FF must not evict an already granted transaction. */
    setup(32U, 8U, 8U, false);
    ff(PHYS, 8U);
    assert(sent == 1U && frame[0] == 0x30U);
    uint8_t before[8];
    memcpy(before, rx, sizeof(before));
    uint8_t status = tp.receiveStatus;
    uint8_t sn = tp.receiveSN;
    uint8_t block = tp.receiveBlockSizeCount;
    int8_t result = tp.receiveProtocolResult;
    int64_t deadline = tp.receiveTimerCr;
    now = 5;
    ff(PHYS, 9U);
    assert(sent == 1U && tp.receiveStatus == status);
    assert(tp.receiveSize == 8U && tp.receiveOffset == 6U);
    assert(tp.receiveSN == sn && tp.receiveBlockSizeCount == block);
    assert(tp.receiveProtocolResult == result && tp.receiveTimerCr == deadline);
    assert(memcmp(before, rx, sizeof(before)) == 0);
    cf(PHYS, 1U, 6U, 3U);
    take(8U, false);
    for (unsigned i = 0; i < 8U; ++i)
        assert(out[i] == i);
}

static void test_fc_phase(void)
{
    setup(32U, 32U, 8U, false);
    assert(IsoTp_Send(&tp, payload, 27U) == ISOTP_RET_OK);
    fc(FUNC, 0U, 0U, 0U);
    fc(0x701U, 0U, 0U, 0U);
    uint8_t short_fc[2] = {0x30U, 0U};
    IsoTp_HandleIncomingCanMsg(&tp, PHYS, short_fc, sizeof(short_fc));
    assert(tp.sendBsRemain == 0U && sent == 1U);
    fc(PHYS, 0U, 3U, 1U);
    now = 1;
    IsoTp_Poll(&tp);
    assert(sent == 2U && tp.sendBsRemain == 2U);
    uint16_t remain = tp.sendBsRemain;
    uint8_t waits = tp.sendWaitFrameCount;
    int64_t deadline = tp.sendTimerBlockSize;
    fc(PHYS, 1U, 0U, 0U);
    fc(PHYS, 1U, 0U, 0U);
    fc(PHYS, 0U, 0U, 0U);
    fc(PHYS, 2U, 0U, 0U);
    fc(PHYS, 3U, 0U, 0U);
    assert(tp.sendBsRemain == remain && tp.sendWaitFrameCount == waits);
    assert(tp.sendSTMin == 1U && tp.sendTimerBlockSize == deadline);
    assert(tp.sendProtocolResult == 0 && sent == 2U);
    now = 2;
    IsoTp_Poll(&tp);
    assert(sent == 3U && tp.sendBsRemain == 1U);
    send_result = ISOTP_RET_ERROR;
    now = 3;
    uint16_t offset = tp.sendOffset;
    uint8_t sn = tp.sendSN;
    IsoTp_Poll(&tp);
    assert(tp.sendProtocolResult != 0 && tp.sendOffset == offset && tp.sendSN == sn);
    assert(tp.sendBsRemain == 1U);

    setup(32U, 32U, 8U, false);
    assert(IsoTp_Send(&tp, payload, 8U) == ISOTP_RET_OK);
    now = 90;
    fc(PHYS, 3U, 0U, 0U);
    assert(tp.sendTimerBlockSize == 100 && tp.sendProtocolResult != 0);
    IsoTp_Poll(&tp);
    assert(sent == 1U);

    setup(32U, 32U, 8U, false);
    assert(IsoTp_Send(&tp, payload, 8U) == ISOTP_RET_OK);
    now = 100;
    fc(PHYS, 1U, 0U, 0U);
    assert(tp.sendTimerBlockSize == 200 && tp.sendWaitFrameCount == 1U);
    fc(PHYS, 1U, 0U, 0U);
    assert(tp.sendProtocolResult != 0 && tp.sendTimerBlockSize == 200);
}

static void check_stmin(uint8_t raw, uint8_t interval)
{
    setup(32U, 32U, 8U, false);
    assert(IsoTp_Send(&tp, payload, 22U) == ISOTP_RET_OK);
    fc(PHYS, 0U, 0U, raw);
    assert(tp.sendSTMin == interval);
    if (interval == 0U) {
        IsoTp_Poll(&tp);
        assert(sent == 2U);
        IsoTp_Poll(&tp);
        assert(sent == 3U);
        return;
    }
    now = interval - 1U;
    IsoTp_Poll(&tp);
    assert(sent == 1U);
    now = interval;
    IsoTp_Poll(&tp);
    assert(sent == 2U);
    IsoTp_Poll(&tp);
    assert(sent == 2U);
    now = 2 * interval - 1U;
    IsoTp_Poll(&tp);
    assert(sent == 2U);
    now = 2 * interval;
    IsoTp_Poll(&tp);
    assert(sent == 3U);
}

static void test_max_payload(void)
{
    setup(4096U, 4096U, 0U, false);
    assert(IsoTp_Send(&tp, payload, 4095U) == ISOTP_RET_OK);
    fc(PHYS, 0U, 0U, 0U);
    unsigned offset = 6U;
    unsigned sn = 1U;
    while (offset < 4095U) {
        unsigned remaining = 4095U - offset;
        unsigned count = remaining;
        if (count > 7U)
            count = 7U;
        IsoTp_Poll(&tp);
        assert(frame[0] == (0x20U | (sn & 0x0FU)));
        assert(frame_len == count + 1U);
        for (unsigned i = 0; i < count; ++i)
            assert(frame[i + 1U] == payload[offset + i]);
        offset += count;
        ++sn;
    }
    assert(tp.sendStatus == 0U && tp.sendOffset == 4095U);
    assert(sent == 586U);

    ff(PHYS, 4095U);
    offset = 6U;
    sn = 1U;
    while (offset < 4095U) {
        unsigned remaining = 4095U - offset;
        unsigned count = remaining;
        if (count > 7U)
            count = 7U;
        cf(PHYS, (uint8_t)(sn & 0x0FU), (uint8_t)offset, (uint8_t)(count + 1U));
        ++sn;
        offset += count;
    }
    assert(rx[4095] == 0xA5U);
    take(4095U, false);
    assert(memcmp(payload, out, 4095U) == 0);
}

static void test_timing(void)
{
    for (unsigned raw = 0; raw <= 255U; ++raw) {
        uint8_t interval = 127U;
        if (raw <= 127U)
            interval = (uint8_t)raw;
        else if (raw >= 0xF1U && raw <= 0xF9U)
            interval = 1U;
        check_stmin((uint8_t)raw, interval);
    }

    setup(32U, 32U, 8U, false);
    assert(IsoTp_Send(&tp, payload, 22U) == ISOTP_RET_OK);
    fc(PHYS, 0U, 1U, 1U);
    now = 1;
    IsoTp_Poll(&tp);
    assert(sent == 2U && tp.sendBsRemain == 0U && tp.sendTimerBlockSize == 101);
    now = 2;
    fc(PHYS, 0U, 0U, 127U);
    now = 127;
    IsoTp_Poll(&tp);
    assert(sent == 2U);
    now = 128;
    IsoTp_Poll(&tp);
    assert(sent == 3U);

    setup(32U, 32U, 8U, false);
    assert(IsoTp_Send(&tp, payload, 8U) == ISOTP_RET_OK);
    now = 101;
    fc(PHYS, 0U, 0U, 0U);
    IsoTp_Poll(&tp);
    assert(sent == 1U && tp.sendProtocolResult != 0);
    setup(32U, 32U, 8U, false);
    assert(IsoTp_Send(&tp, payload, 8U) == ISOTP_RET_OK);
    now = 100;
    fc(PHYS, 0U, 0U, 0U);
    IsoTp_Poll(&tp);
    assert(sent == 2U);

    setup(32U, 32U, 8U, false);
    ff(PHYS, 8U);
    now = 100;
    cf(PHYS, 1U, 6U, 3U);
    take(8U, false);
    setup(32U, 32U, 8U, false);
    ff(PHYS, 8U);
    now = 101;
    cf(PHYS, 1U, 6U, 3U);
    no_data();
    assert(tp.receiveProtocolResult != 0);
}

int main(void)
{
    test_init();
    test_send();
    test_receive();
    test_fc_failure();
    test_fc_phase();
    test_timing();
    test_max_payload();
    printf("TP1 suites=7 STmin_encodings=256 IsoTpType=%zu UdsType=%zu\n",
           sizeof(IsoTpType), sizeof(UdsType));
    return 0;
}
