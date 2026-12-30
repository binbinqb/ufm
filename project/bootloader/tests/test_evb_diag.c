/**
 * @file test_evb_diag.c
 * @brief Real APP/Boot role tables, UDS and ISO-TP with a simulated TX mailbox.
 * @details No Flash, CAN hardware, SDK or board operations are involved.
 * @author binbina <qingbinjia@qq.com>
 */
#include "app_diag.h"
#include "boot_diag.h"
#include "boot_version.h"
#include "uds_elapsed.h"
#include "board_can.h"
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
static bool confirmed;
static bool discard_ok;
static unsigned confirmations;
static unsigned resets;
static unsigned discards;

static bool still_sending;

int8_t board_can_confirm_tx(bool pending, uint32_t remaining_ms)
{
    assert(pending && remaining_ms <= 50U);
    if (still_sending) {
        return ISOTP_RET_INPROGRESS;
    }
    ++confirmations;
    /* Confirmation belongs to the exact accepted 78, not an earlier mailbox. */
    assert(frame[0] == 3U && frame[1] == 0x7FU);
    assert(frame[2] == 0x10U && frame[3] == 0x78U);
    if (!confirmed) {
        return ISOTP_RET_ERROR;
    }
    return ISOTP_RET_OK;
}

bool board_can_discard_rx(void)
{
    ++discards;
    return discard_ok;
}

static void reset_for_programming(void)
{
    assert(confirmations == 1U && confirmed);
    ++resets;
}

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

static void reset_with_records(bool boot, bool qualified, const uint8_t *boot_record,
                               const uint8_t *app_record)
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
    confirmed = true;
    discard_ok = true;
    confirmations = 0U;
    resets = 0U;
    discards = 0U;
    if (boot) {
        assert(boot_diag_init(&server, &params, qualified, boot_record, app_record));
    } else {
        assert(app_diag_init(&server, &params, app_record, boot_record, reset_for_programming));
    }
    assert(server.serviceNum == 1U && server.seviceTable[0].sid == 0x22U);
}

static void reset(bool boot)
{
    reset_with_records(boot, false, NULL, NULL);
}

/* Independent Python zlib.crc32/hashlib SHA-256 golden records. */
static const uint8_t boot_record[] = {
    0x55U,0x46U,0x56U,0x52U,0x01U,0x30U,0xB0U,0x00U,0x02U,0x03U,0x04U,0x00U,
    0xF4U,0xF9U,0x7CU,0x88U,0xC4U,0x09U,0xDCU,0xF3U,0x78U,0x9BU,0x5BU,0x51U,
    0x8DU,0xA3U,0xF7U,0xD2U,0x66U,0xC4U,0x88U,0x06U,0x6EU,0x97U,0xA6U,0x06U,
    0xE3U,0x8AU,0x15U,0x07U,0x79U,0x88U,0x07U,0x35U,0x43U,0xC4U,0x45U,0x7BU
};
static const uint8_t app_record[] = {
    0x55U,0x46U,0x56U,0x52U,0x01U,0x30U,0xA0U,0x00U,0x07U,0x08U,0x09U,0x00U,
    0xC1U,0x9AU,0x79U,0x7FU,0xA1U,0xFDU,0x59U,0x0CU,0xD2U,0xE5U,0xB4U,0x2DU,
    0x1CU,0xF5U,0xF2U,0x46U,0xE2U,0x9BU,0x91U,0x68U,0x4EU,0x2FU,0x87U,0x40U,
    0x4BU,0x81U,0xDCU,0x34U,0x5CU,0x7AU,0x56U,0xA0U,0x9DU,0xA2U,0x0EU,0xFEU
};

static void test_versions(void)
{
    const uint8_t read_boot[] = {0x22U,0xF1U,0xB0U};
    const uint8_t read_app[] = {0x22U,0xF1U,0xB1U};
    const uint8_t build_boot[] = {0x22U,0xF1U,0xB2U};
    const uint8_t build_app[] = {0x22U,0xF1U,0xB3U};
    const uint8_t invalid[] = {0x7FU,0x22U,0x31U};
    const uint8_t boot_ver[] = {0x62U,0xF1U,0xB0U,1U,2U,3U,4U};
    const uint8_t app_ver[] = {0x62U,0xF1U,0xB1U,1U,7U,8U,9U};
    const uint8_t boot_id[] = {0x62U,0xF1U,0xB2U,0xF4U,0xF9U,0x7CU,0x88U};
    const uint8_t app_id[] = {0x62U,0xF1U,0xB3U,0xC1U,0x9AU,0x79U,0x7FU};
    uint8_t damaged[BOOT_VERSION_RECORD_SIZE];

    assert(sizeof(boot_record) == BOOT_VERSION_RECORD_SIZE && sizeof(app_record) == BOOT_VERSION_RECORD_SIZE);
    reset_with_records(false, false, boot_record, app_record);
    expect(read_boot, 3U, boot_ver, 7U);
    expect(read_app, 3U, app_ver, 7U);
    expect(build_boot, 3U, boot_id, 7U);
    expect(build_app, 3U, app_id, 7U);

    /* Reinitialization must remove unavailable values instead of publishing stale ones. */
    reset_with_records(false, false, NULL, app_record);
    expect(read_boot, 3U, invalid, 3U);
    expect(build_boot, 3U, invalid, 3U);
    expect(read_app, 3U, app_ver, 7U);

    memcpy(damaged, boot_record, sizeof(damaged));
    damaged[12] ^= 1U;
    reset_with_records(false, false, damaged, app_record);
    expect(read_boot, 3U, invalid, 3U);
    expect(read_app, 3U, app_ver, 7U);
    reset_with_records(false, false, app_record, boot_record);
    expect(read_boot, 3U, invalid, 3U);
    expect(read_app, 3U, invalid, 3U);

    /* A readable APP record does not imply its image has been qualified. */
    reset_with_records(true, false, boot_record, app_record);
    expect(read_boot, 3U, boot_ver, 7U);
    expect(read_app, 3U, invalid, 3U);
    expect(build_app, 3U, invalid, 3U);
    reset_with_records(true, true, boot_record, app_record);
    expect(read_app, 3U, app_ver, 7U);
    expect(build_app, 3U, app_id, 7U);
    expect((const uint8_t[]){0x34U}, 1U, (const uint8_t[]){0x7FU,0x34U,0x22U}, 3U);
    reset_with_records(true, true, boot_record, NULL);
    expect(read_app, 3U, invalid, 3U);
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
    static const uint8_t session[] = {0x10U, 0x02U};
    static const uint8_t pending[] = {0x7FU, 0x10U, 0x78U};
    reset(false);
    app_diag_enable_programming(&server);
    request(session, sizeof(session));
    assert(sends == 1U && frame[0] == sizeof(pending));
    assert(memcmp(frame + 1U, pending, sizeof(pending)) == 0);
    assert(confirmations == 1U && resets == 1U);
    /* Host reset callback returns deliberately; no duplicate 78 or reset. */
    advance(1U);
    Uds_Run(&server);
    assert(!Uds_JobActive(&server) && sends == 1U && resets == 1U);

    reset(false);
    app_diag_enable_programming(&server);
    tx_result = ISOTP_RET_INPROGRESS;
    request(session, sizeof(session));
    Uds_Run(&server);
    assert(attempts == 1U && confirmations == 0U && resets == 0U);
    Uds_Run(&server);
    assert(attempts == 1U);
    tx_result = ISOTP_RET_OK;
    advance(1U);
    Uds_Run(&server);
    assert(attempts == 2U && confirmations == 1U && resets == 1U);

    reset(false);
    app_diag_enable_programming(&server);
    tx_result = ISOTP_RET_ERROR;
    request(session, sizeof(session));
    Uds_Run(&server);
    tx_result = ISOTP_RET_OK;
    advance(1U);
    Uds_Run(&server);
    assert(attempts == 1U && confirmations == 0U && resets == 0U && discards == 1U);

    reset(false);
    app_diag_enable_programming(&server);
    still_sending = true;
    request(session, sizeof(session));
    assert(resets == 0U && Uds_JobActive(&server));
    advance(49U);
    still_sending = false;
    Uds_Run(&server);
    assert(sends == 1U && resets == 1U);

    reset(false);
    app_diag_enable_programming(&server);
    still_sending = true;
    request(session, sizeof(session));
    advance(50U);
    still_sending = false;
    Uds_Run(&server);
    assert(sends == 1U && resets == 0U && !Uds_JobActive(&server));

    reset(false);
    app_diag_enable_programming(&server);
    confirmed = false;
    request(session, sizeof(session));
    Uds_Run(&server);
    advance(1U);
    Uds_Run(&server);
    assert(sends == 1U && confirmations == 1U && resets == 0U && discards == 1U);

    reset(false);
    app_diag_enable_programming(&server);
    tx_result = ISOTP_RET_INPROGRESS;
    request(session, sizeof(session));
    assert(Uds_JobActive(&server));
    Uds_Abort(&server);
    tx_result = ISOTP_RET_OK;
    Uds_Run(&server);
    assert(attempts == 1U && confirmations == 0U && resets == 0U && discards == 1U);

    reset(false);
    app_diag_enable_programming(&server);
    discard_ok = false;
    tx_result = ISOTP_RET_INPROGRESS;
    request(session, sizeof(session));
    Uds_Abort(&server);
    tx_result = ISOTP_RET_OK;
    expect(session, sizeof(session), (const uint8_t[]){0x7FU,0x10U,0x22U}, 3U);
    assert(confirmations == 0U && resets == 0U);

    reset(false);
    app_diag_enable_programming(&server);
    expect((const uint8_t[]){0x10U,0x82U}, 2U, (const uint8_t[]){0x7FU,0x10U,0x12U}, 3U);
    expect((const uint8_t[]){0x10U,0x02U,0U}, 3U, (const uint8_t[]){0x7FU,0x10U,0x13U}, 3U);
    expect((const uint8_t[]){0x10U,0x03U}, 2U, (const uint8_t[]){0x7FU,0x10U,0x12U}, 3U);
    uint8_t functional[8] = {2U,0x10U,0x02U};
    unsigned before = attempts;
    IsoTp_HandleIncomingCanMsg(&server.isotp, 0x7DFU, functional, sizeof(functional));
    Uds_Run(&server);
    assert(attempts == before && !Uds_JobActive(&server));
    assert(confirmations == 0U && resets == 0U);
    expect((const uint8_t[]){0x22U,0xF1U,0x89U}, 3U,
           (const uint8_t[]){0x62U,0xF1U,0x89U,0xA0U,1U,0U,0U}, 7U);
    test_versions();
    puts("APP/Boot read-only wire contracts, mailbox BUSY, ERROR, P2 expiry and abort passed.");
    return 0;
}
