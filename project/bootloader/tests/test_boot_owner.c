/**
 * @file test_boot_owner.c
 * @brief Host-only real UDS/ISO-TP and existing transaction lifecycle regression.
 * @author binbina <qingbinjia@qq.com>
 */
#include "host_boot_owner.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static host_boot_owner_t owner;
static uint8_t medium[BOOT_META_BASE + BOOT_SECTOR_SIZE - BOOT_APP_BASE];
static uint8_t tx[8], rx[258], received[8];
static int8_t tx_result;
static unsigned attempts, replies, writes, erases, reads, fail_erase;
static const uint8_t session[] = {0x10U, 0x02U};
static const uint8_t download[] = {0x34U,0x00U,0x44U,0U,1U,0U,0U,0U,0U,0U,16U};
static const uint8_t transfer[] = {
    0x36U,1U, 0U,0xF0U,0U,0x20U,9U,0U,1U,0U,1U,2U,3U,4U,5U,6U,7U,8U
};
static const uint8_t finish[] = {0x37U,0x3FU,0x9DU,0x2CU,0xB4U}; /* independent zlib */

static bool range(uint32_t address, uint32_t size)
{
    return address >= BOOT_APP_BASE && address <= BOOT_META_BASE + BOOT_SECTOR_SIZE &&
           size <= BOOT_META_BASE + BOOT_SECTOR_SIZE - address;
}

static bool mock_read(void *ctx, uint32_t address, uint8_t *out, uint32_t len)
{
    (void)ctx;
    assert(range(address, len));
    ++reads;
    memcpy(out, medium + address - BOOT_APP_BASE, len);
    return true;
}

static bool mock_erase(void *ctx, uint32_t address)
{
    (void)ctx;
    assert(range(address, BOOT_SECTOR_SIZE) && !(address % BOOT_SECTOR_SIZE));
    ++erases;
    if (erases == fail_erase) {
        return false;
    }
    memset(medium + address - BOOT_APP_BASE, 0xFF, BOOT_SECTOR_SIZE);
    return true;
}

static bool mock_write(void *ctx, uint32_t address, const uint8_t *data)
{
    (void)ctx;
    assert(range(address, BOOT_PROGRAM_SIZE) && !(address % BOOT_PROGRAM_SIZE));
    ++writes;
    for (unsigned i = 0U; i < BOOT_PROGRAM_SIZE; ++i) {
        uint8_t *byte = medium + address - BOOT_APP_BASE + i;
        assert((*byte & data[i]) == data[i]);
        *byte = data[i];
    }
    return true;
}

static bool mock_vectors(void *ctx, uint32_t sp, uint32_t pc, uint32_t length)
{
    (void)ctx;
    (void)pc;
    (void)length;
    return sp == 0x2000F000U;
}

static const boot_flash_t flash = {NULL, mock_read, mock_erase, mock_write, mock_vectors};

static int64_t clock_ms(void)
{
    return owner.uds.timeStamp_ms;
}

static int8_t fake_send(uint32_t id, const uint8_t *frame, uint8_t size)
{
    assert(id == 0x7E8U && size <= 8U);
    if ((frame[0] >> 4) == 3U) {
        return ISOTP_RET_OK; /* The RX model has a separately admitted FC frame. */
    }
    assert((frame[0] >> 4) == 0U);
    ++attempts;
    if (tx_result == ISOTP_RET_OK) {
        ++replies;
        memcpy(received, frame, size);
    }
    return tx_result;
}

static void setup(bool maintenance, bool approved, uint32_t now)
{
    const IsoTp_Params link = {
        .recvPhysId = 0x7E0U, .recvFuncId = 0x7DFU, .sendid = 0x7E8U,
        .sendBuf = tx, .sendBufSize = sizeof(tx), .recvBuf = rx, .recvBufSize = sizeof(rx),
        .framePadding = true, .blockSize = 1U, .sendCanMsg = fake_send, .getTimeMs = clock_ms
    };
    memset(medium, 0xFF, sizeof(medium));
    tx_result = ISOTP_RET_OK;
    attempts = replies = writes = erases = reads = fail_erase = 0U;
    assert(host_boot_owner_init(&owner, &flash, &link, maintenance, approved, now, 1U));
}

static void step(uint32_t elapsed, bool progress)
{
    host_boot_owner_step(&owner, owner.now_ms + elapsed, true, owner.epoch, progress);
}

static void deliver(uint32_t id, const uint8_t *pdu, uint16_t size)
{
    uint8_t frame[8] = {0};
    if (size <= 7U) {
        frame[0] = (uint8_t)size;
        memcpy(frame + 1U, pdu, size);
        host_boot_owner_receive(&owner, id, frame, sizeof(frame));
        return;
    }
    frame[0] = 0x10U | (uint8_t)(size >> 8);
    frame[1] = (uint8_t)size;
    memcpy(frame + 2U, pdu, 6U);
    host_boot_owner_receive(&owner, id, frame, sizeof(frame));
    uint16_t offset = 6U;
    uint8_t sequence = 1U;
    while (offset < size) {
        uint16_t count = size - offset;
        if (count > 7U) {
            count = 7U;
        }
        memset(frame, 0, sizeof(frame));
        frame[0] = 0x20U | sequence;
        memcpy(frame + 1U, pdu + offset, count);
        host_boot_owner_receive(&owner, id, frame, sizeof(frame));
        offset += count;
        sequence = (sequence + 1U) & 15U;
    }
}

static void request(const uint8_t *pdu, uint16_t length)
{
    deliver(0x7E0U, pdu, length);
    step(1U, true);
}

static void expect(uint8_t sid, uint8_t value)
{
    assert(received[1] == sid && received[2] == value);
}

static void nrc(uint8_t sid, uint8_t code)
{
    assert(received[0] == 3U && received[1] == 0x7FU &&
           received[2] == sid && received[3] == code);
}

static void start_session(void)
{
    request(session, sizeof(session));
    assert(owner.active);
    step(1U, true);
    expect(0x50U, 2U);
    assert(!owner.active && owner.uds.session == UDS_SESSION_PROGRAMMING);
}

static void start_download(void)
{
    request(download, sizeof(download));
    assert(owner.active && owner.transaction.state == BOOT_ERASE);
    step(1U, true);
    nrc(0x34U, 0x78U);
    assert(erases == 0U && writes == 0U);
}

static void erase_done(void)
{
    step(1U, true);
    step(1U, true);
    step(1U, true);
    expect(0x74U, 0x20U);
    assert(!owner.active && erases == 2U && writes == 0U);
}

static void transfer_done(void)
{
    request(transfer, sizeof(transfer));
    step(1U, true);
    nrc(0x36U, 0x78U);
    step(1U, true);
    step(1U, true);
    expect(0x76U, 1U);
    assert(writes == 1U && !owner.active);
}

/* RED characterization: the synchronous common dispatcher is not itself an
 * exclusive job owner. Without foreground exclusion, it admits another PDU.
 * No operation is executed in this baseline probe. */
static void baseline_gap(void)
{
    setup(true, true, 0U);
    request(session, sizeof(session));
    assert(owner.active && owner.service_calls == 1U);
    deliver(0x7E0U, session, sizeof(session));
    Uds_Run(&owner.uds); /* Deliberately omit job-owner gate. */
    assert(owner.service_calls == 2U && writes == 0U && erases == 0U);
    puts("RED characterization: direct Uds_Run admits a second handler during model-owned request");
}

static void permission_and_lengths(void)
{
    for (unsigned i = 0U; i < 2U; ++i) {
        setup(i == 0U, i != 0U, 0U);
        request(session, sizeof(session));
        nrc(0x10U, 0x22U);
        assert(!owner.active && writes == 0U && erases == 0U);
    }
    setup(true, true, 0U);
    deliver(0x7DFU, session, sizeof(session));
    step(1U, true);
    assert(!owner.active && replies == 0U);
    deliver(0x7E0U, session, 0U);
    step(1U, true);
    assert(replies == 0U && owner.service_calls == 1U);
    request((const uint8_t[]){0x10U}, 1U);
    nrc(0x10U, 0x13U);
    request((const uint8_t[]){0x27U}, 1U);
    nrc(0x27U, 0x22U);
    start_session();
    uint8_t bad[sizeof(download)];
    memcpy(bad, download, sizeof(bad));
    bad[4] = 0U;
    request(bad, sizeof(bad));
    step(1U, true);
    nrc(0x34U, 0x31U);
    assert(!owner.active && erases == 0U && writes == 0U);
}

static void busy_and_known_retry(void)
{
    setup(true, true, 0U);
    start_session();
    request(download, sizeof(download));
    const unsigned calls = owner.service_calls;
    tx_result = ISOTP_RET_INPROGRESS;
    deliver(0x7E0U, session, sizeof(session));
    step(1U, true);
    unsigned previous = attempts;
    step(0U, true);
    assert(attempts == previous && owner.service_calls == calls && erases == 0U);
    assert(owner.busy_dropped == 1U);
    tx_result = ISOTP_RET_OK;
    step(1U, true);
    assert(attempts == previous + 1U);
    nrc(0x34U, 0x78U);
    assert(erases == 0U);
    erase_done();
    assert(owner.service_calls == calls);
    request(transfer, sizeof(transfer));
    step(1U, true);
    step(1U, true);
    assert(writes == 1U);
    tx_result = ISOTP_RET_INPROGRESS;
    step(1U, true);
    step(1U, true);
    assert(owner.active && writes == 1U);
    tx_result = ISOTP_RET_OK;
    step(1U, true);
    expect(0x76U, 1U);
    assert(!owner.active && writes == 1U);
}

static void transport_error_and_revoke(void)
{
    setup(true, true, 0U);
    start_session();
    start_download();
    erase_done();
    request(transfer, sizeof(transfer));
    step(1U, true);
    step(1U, true);
    assert(writes == 1U);
    tx_result = ISOTP_RET_ERROR; /* Final outcome cannot be inferred. */
    step(1U, true);
    assert(owner.result == HOST_OWNER_NOT_CONFIRMED && writes == 1U);
    tx_result = ISOTP_RET_OK;
    step(1U, true);
    request(transfer, sizeof(transfer));
    nrc(0x36U, 0x24U);
    assert(writes == 1U);

    setup(true, true, 0U);
    start_session();
    start_download();
    owner.approved = false;
    step(1U, true);
    assert(owner.result == HOST_OWNER_NOT_CONFIRMED && erases == 0U && writes == 0U);
}

static void revoked_gate_cannot_return(void)
{
    setup(true, true, 0U);
    start_session();
    start_download();
    owner.approved = false;
    step(1U, true);
    owner.approved = true; /* Recovered external fact, no explicit re-initialization. */
    step(1U, true);
    request((const uint8_t[]){0x22U, 0xF1U, 0xA0U}, 3U);
    assert(received[0] == 6U && received[1] == 0x62U && received[2] == 0xF1U &&
           received[3] == 0xA0U && received[4] == 0U);
    request(session, sizeof(session));
    nrc(0x10U, 0x22U);
    assert(writes == 0U && erases == 0U && !owner.transaction.maintenance);

    /* A new independent simulation initialization can inject a fresh qualification. */
    setup(true, true, 0U);
    request((const uint8_t[]){0x22U, 0xF1U, 0xA0U}, 3U);
    assert(received[4] == 1U);
    start_session();
}

static void pending_reply_deadline(void)
{
    const uint32_t clocks[] = {0U, UINT32_MAX - 100U};
    for (unsigned i = 0U; i < sizeof(clocks)/sizeof(clocks[0]); ++i) {
        for (unsigned final = 0U; final < 2U; ++final) {
            for (unsigned late = 0U; late < 2U; ++late) {
                setup(true, true, clocks[i]);
                start_session();
                start_download();
                const uint32_t old_pending = owner.pending_ms;
                uint32_t offset = 0U;
                if (final != 0U) {
                    step(1U, true); /* Metadata erase; next work returns final. */
                    offset = 1U;
                }
                /* Queue a result/renewal in the last 1 or 2 ms of the OLD P2*. */
                uint32_t remaining = 2U - late;
                step(HOST_PENDING_LIMIT_MS - remaining - offset, true);
                if (final != 0U) {
                    assert(owner.reply.len == 4U && owner.reply.bytes[0] == 0x74U);
                } else {
                    assert(owner.reply.len == 3U && owner.reply.bytes[0] == 0x7FU);
                }
                tx_result = ISOTP_RET_INPROGRESS;
                step(0U, true);
                const unsigned tries = attempts;
                const unsigned delivered = replies;
                const unsigned media_ops = erases + writes;
                tx_result = ISOTP_RET_OK;
                step(1U, true);
                assert(erases + writes == media_ops);
                if (late != 0U) {
                    assert(owner.result == HOST_OWNER_NOT_CONFIRMED && !owner.active);
                    assert(attempts == tries && replies == delivered);
                    assert(owner.reply.len == 0U);
                } else {
                    assert(attempts == tries + 1U && replies == delivered + 1U);
                    if (final != 0U) {
                        assert(owner.result == HOST_OWNER_SUBMITTED && !owner.active);
                    } else {
                        assert(owner.active && owner.pending_ms != old_pending);
                        step(1U, false);
                        assert(owner.active); /* Valid renewal extends the old interval. */
                    }
                }
            }
        }
    }
}

static void deadlines(void)
{
    setup(true, true, 0U);
    request(session, sizeof(session));
    tx_result = ISOTP_RET_INPROGRESS;
    step(1U, true);
    unsigned previous = attempts;
    step(HOST_REPLY_LIMIT_MS, true);
    assert(owner.result == HOST_OWNER_NOT_CONFIRMED && attempts == previous);

    setup(true, true, 0U);
    start_session();
    start_download();
    unsigned count = replies;
    step(HOST_PENDING_LIMIT_MS, false);
    assert(owner.result == HOST_OWNER_NOT_CONFIRMED && erases == 0U && replies == count);

    setup(true, true, 0U);
    start_session();
    uint8_t larger[sizeof(download)];
    memcpy(larger, download, sizeof(larger));
    larger[9] = 0x80U; /* Long model erase, several sectors. */
    request(larger, sizeof(larger));
    step(1U, true);
    for (unsigned i = 0U; i < 20U && owner.active; ++i) {
        step(1000U, true);
    }
    assert(owner.result == HOST_OWNER_NOT_CONFIRMED);
    assert(erases > 0U && erases < 16U && writes == 0U);
}

static void expiry_and_epoch(void)
{
    setup(true, true, UINT32_MAX - 5U);
    start_session();
    start_download();
    erase_done();
    assert(owner.now_ms < 16U);

    deliver(0x7E0U, transfer, sizeof(transfer));
    unsigned calls = owner.service_calls;
    step(HOST_PENDING_LIMIT_MS, true); /* Exact S3 boundary. */
    assert(owner.service_calls == calls && writes == 0U && owner.result == HOST_OWNER_NOT_CONFIRMED);

    setup(true, true, 0U);
    start_session();
    start_download();
    deliver(0x7E0U, session, sizeof(session));
    host_boot_owner_step(&owner, owner.now_ms + 1U, false, 2U, true);
    assert(!owner.active && erases == 0U);
    host_boot_owner_step(&owner, owner.now_ms + 1U, true, 2U, true);
    request(transfer, sizeof(transfer));
    nrc(0x36U, 0x22U);
    assert(erases == 0U && writes == 0U);

    /* Even a short observed generation change with link currently online
     * invalidates an old command and its final reply. */
    setup(true, true, 0U);
    start_session();
    start_download();
    erase_done();
    request(transfer, sizeof(transfer));
    step(1U, true);
    step(1U, true);
    assert(writes == 1U && owner.active);
    host_boot_owner_step(&owner, owner.now_ms + 1U, true, 2U, true);
    assert(owner.result == HOST_OWNER_NOT_CONFIRMED && writes == 1U);
    request(transfer, sizeof(transfer));
    nrc(0x36U, 0x22U);
    assert(writes == 1U);

    /* A partial competing request must not become actionable after release. */
    setup(true, true, 0U);
    start_session();
    start_download();
    const uint8_t partial[8] = {0x10U,0x0BU,0x34U,0U,0x44U,0U,1U,0U};
    host_boot_owner_receive(&owner, 0x7E0U, partial, sizeof(partial));
    erase_done();
    calls = owner.service_calls;
    const uint8_t stale_cf[8] = {0x21U,0U,0U,0U,0U,16U,0U,0U};
    host_boot_owner_receive(&owner, 0x7E0U, stale_cf, sizeof(stale_cf));
    step(1U, true);
    assert(owner.service_calls == calls && erases == 2U);
}

static void completion_facts(void)
{
    setup(true, true, 0U);
    start_session();
    start_download();
    fail_erase = 1U;
    step(1U, true);
    step(1U, true);
    nrc(0x34U, 0x72U);
    assert(!owner.active && erases == 1U && writes == 0U);

    setup(true, true, 0U);
    start_session();
    start_download();
    erase_done();
    transfer_done();
    request(finish, sizeof(finish));
    step(1U, true);
    step(1U, true);
    step(1U, true);
    assert(owner.transaction.image_valid && writes == 2U);
    tx_result = ISOTP_RET_ERROR; /* Complete commit; final send uncertain. */
    step(1U, true);
    assert(owner.result == HOST_OWNER_NOT_CONFIRMED);
    uint32_t size = 0U;
    assert(boot_image_valid(&flash, &size) && size == 16U);
    tx_result = ISOTP_RET_OK;
    step(1U, true);
    assert(writes == 2U);
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "deadline") == 0) {
        pending_reply_deadline();
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "revoke") == 0) {
        revoked_gate_cannot_return();
        return 0;
    }
    baseline_gap();
    permission_and_lengths();
    busy_and_known_retry();
    transport_error_and_revoke();
    deadlines();
    pending_reply_deadline();
    revoked_gate_cannot_return();
    expiry_and_epoch();
    completion_facts();
    puts("GREEN: eight Host-only shared UDS owner scenario groups passed; medium is RAM.");
    return 0;
}