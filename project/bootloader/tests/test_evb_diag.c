/**
 * @file test_evb_diag.c
 * @brief Real APP/Boot role tables, UDS and ISO-TP with a simulated TX mailbox.
 * @details No Flash, CAN hardware, SDK or board operations are involved.
 * @author binbina <qingbinjia@qq.com>
 */
#include "app_diag.h"
#include "boot_diag.h"
#include "uds_elapsed.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static UdsType server;
static uint8_t tx_buffer[8];
static uint8_t rx_buffer[258];
static uint8_t frame[8];
static int8_t tx_result;
static unsigned attempts;
static unsigned sends;
static int64_t now;

static int64_t link_time(void)
{
    return now;
}

static int8_t capture_tx(uint32_t id, const uint8_t *data, uint8_t size)
{
    assert(id == 0x7E8U && size == 8U);
    ++attempts;
    if (tx_result == ISOTP_RET_OK) {
        memcpy(frame, data, size);
        ++sends;
    }
    return tx_result;
}

static void advance(unsigned elapsed)
{
    now += elapsed;
    uds_advance_ms(&server, elapsed);
}

static void request(const uint8_t *bytes, uint8_t count)
{
    uint8_t sf[8] = {0};
    assert(count >= 1U && count <= 7U);
    sf[0] = count;
    memcpy(sf + 1U, bytes, count);
    IsoTp_HandleIncomingCanMsg(&server.isotp, 0x7E0U, sf, sizeof(sf));
    Uds_Run(&server);
}

static void expect(const uint8_t *pdu, uint8_t len, const uint8_t *reply, uint8_t reply_len)
{
    unsigned before = sends;
    request(pdu, len);
    assert(sends == before + 1U);
    assert(frame[0] == reply_len && memcmp(frame + 1U, reply, reply_len) == 0);
}

static void reset(bool boot)
{
    const IsoTp_Params params = {
        .framePadding = true, .blockSize = 1U,
        .recvPhysId = 0x7E0U, .recvFuncId = 0x7DFU, .sendid = 0x7E8U,
        .sendBuf = tx_buffer, .sendBufSize = sizeof(tx_buffer),
        .recvBuf = rx_buffer, .recvBufSize = sizeof(rx_buffer),
        .sendCanMsg = capture_tx, .getTimeMs = link_time
    };

    memset(&server, 0, sizeof(server));
    tx_result = ISOTP_RET_OK;
    attempts = 0U;
    sends = 0U;
    now = 0;
    if (boot) {
        assert(boot_diag_init(&server, &params, false));
    } else {
        assert(app_diag_init(&server, &params));
    }
    assert(server.serviceNum == 1U && server.seviceTable[0].sid == 0x22U);
}

int main(void)
{
    const uint8_t identity[] = {0x22U, 0xF1U, 0x89U};
    const uint8_t status[] = {0x22U, 0xF1U, 0xA0U};
    const uint8_t malformed[] = {0x22U};
    const uint8_t multidid[] = {0x22U, 0xF1U, 0x89U, 0xF1U, 0xA0U};
    reset(false);
    expect(identity, 3U, (const uint8_t[]){0x62U,0xF1U,0x89U,0xA0U,1U,0U,0U}, 7U);
    expect(status, 3U, (const uint8_t[]){0x7FU,0x22U,0x31U}, 3U);
    expect(malformed, 1U, (const uint8_t[]){0x7FU,0x22U,0x13U}, 3U);
    expect(multidid, 5U, (const uint8_t[]){0x7FU,0x22U,0x13U}, 3U);
    const uint8_t absent[] = {0x10U, 0x11U, 0x27U, 0x2EU, 0x34U, 0x36U, 0x37U, 0x3EU, 0x55U};
    for (unsigned i = 0U; i < sizeof(absent); ++i) {
        expect(&absent[i], 1U, (const uint8_t[]){0x7FU,absent[i],0x11U}, 3U);
    }

    reset(true);
    const uint8_t boot_identity[] = {0x62U,0xF1U,0x89U,0xB0U,1U,0U,0U};
    expect(identity, 3U, boot_identity, 7U);
    expect(status, 3U, (const uint8_t[]){0x62U,0xF1U,0xA0U,0U,0U,0U}, 6U);
    expect(malformed, 1U, (const uint8_t[]){0x7FU,0x22U,0x13U}, 3U);
    expect(multidid, 5U, (const uint8_t[]){0x7FU,0x22U,0x13U}, 3U);
    for (unsigned i = 0U; i < sizeof(absent); ++i) {
        expect(&absent[i], 1U, (const uint8_t[]){0x7FU,absent[i],0x22U}, 3U);
    }

    const uint8_t prog_session[] = {0x10U, 0x02U};
    const uint8_t data_transfer[] = {0x36U, 0x01U, 0U, 0U, 0U};
    expect(prog_session, sizeof(prog_session), (const uint8_t[]){0x7FU,0x10U,0x22U}, 3U);
    expect(data_transfer, sizeof(data_transfer), (const uint8_t[]){0x7FU,0x36U,0x22U}, 3U);
    assert(server.session == UDS_SESSION_DEFAULT);

    /* A busy mailbox retains only its original PDU. No instant spin/retry;
     * once the clock advances and TX accepts it, the expected reply is sent. */
    reset(true);
    tx_result = ISOTP_RET_INPROGRESS;
    request(identity, sizeof(identity));
    assert(attempts == 1U && sends == 0U);
    Uds_Run(&server);
    assert(attempts == 1U);
    tx_result = ISOTP_RET_OK;
    advance(1U);
    Uds_Run(&server);
    assert(attempts == 2U && sends == 1U);
    assert(memcmp(frame + 1U, boot_identity, sizeof(boot_identity)) == 0);

    reset(false);
    tx_result = ISOTP_RET_ERROR;
    request(identity, sizeof(identity));
    tx_result = ISOTP_RET_OK;
    advance(1U);
    Uds_Run(&server);
    assert(attempts == 1U && sends == 0U);

    reset(true);
    tx_result = ISOTP_RET_INPROGRESS;
    request(identity, sizeof(identity));
    tx_result = ISOTP_RET_OK;
    advance(50U);
    Uds_Run(&server);
    assert(attempts == 1U && sends == 0U);

    reset(true);
    tx_result = ISOTP_RET_INPROGRESS;
    request(identity, sizeof(identity));
    Uds_Abort(&server);
    tx_result = ISOTP_RET_OK;
    advance(1U);
    Uds_Run(&server);
    assert(attempts == 1U && sends == 0U);
    expect(identity, sizeof(identity), boot_identity, sizeof(boot_identity));
    puts("APP/Boot read-only wire contracts, mailbox BUSY, ERROR, P2 expiry and abort passed.");
    return 0;
}
