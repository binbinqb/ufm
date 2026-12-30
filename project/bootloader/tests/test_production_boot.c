/**
 * @file test_production_boot.c
 * @brief Compare the production U6 role with the U5 wire/transaction baseline.
 * @details Real UDS and ISO-TP; RAM medium, fake TX mailbox/confirmation only.
 * @author binbina <qingbinjia@qq.com>
 */
#include "boot_diag.h"
#include "board_can.h"
#include "uds_elapsed.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static UdsType server;
static boot_protocol_t owner, reference;
static uint8_t medium[BOOT_META_BASE + BOOT_SECTOR_SIZE - BOOT_APP_BASE];
static uint8_t tx[8], rx[258], received[8];
static int8_t tx_result;
static uint32_t send_delay, confirm_delay;
static unsigned attempts, replies, writes, erases, reads, fail_erase;
static unsigned confirmations, resets, discards;
static int64_t now;
static bool confirm_ok, discard_ok, link_ready, drop_on_erase, drop_on_send;
static const uint8_t session[] = {0x10U,0x02U};
static const uint8_t download[] = {0x34U,0U,0x44U,0U,1U,0U,0U,0U,0U,0U,16U};
static const uint8_t transfer[] = {
    0x36U,1U,0U,0xF0U,0U,0x20U,9U,0U,1U,0U,1U,2U,3U,4U,5U,6U,7U,8U
};
static const uint8_t finish[] = {0x37U,0x3FU,0x9DU,0x2CU,0xB4U};
static const uint8_t reset[] = {0x11U,1U};

typedef struct { uint8_t bytes[8]; uint8_t len; } legacy_reply_t;
void legacy_init(boot_protocol_t *, const boot_flash_t *, bool, bool);
void legacy_request(boot_protocol_t *, const uint8_t *, uint16_t, legacy_reply_t *);
void legacy_poll(boot_protocol_t *, legacy_reply_t *);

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
    if (drop_on_erase) {
        link_ready = false;
    }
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
    return now;
}

static int8_t fake_send(uint32_t id, const uint8_t *frame, uint8_t size)
{
    assert(id == 0x7E8U && size == 8U);
    if ((frame[0] >> 4) == 3U) {
        return ISOTP_RET_OK;
    }
    assert((frame[0] >> 4) == 0U);
    now += send_delay;
    ++attempts;
    if (tx_result == ISOTP_RET_OK) {
        ++replies;
        memcpy(received, frame, size);
        if (drop_on_send) {
            link_ready = false;
        }
    }
    return tx_result;
}

bool board_can_ready(void)
{
    return link_ready;
}

int8_t board_can_confirm_tx(bool pending, uint32_t remaining_ms)
{
    assert(remaining_ms <= 50U);
    now += confirm_delay;
    assert(!pending == (received[1] != 0x7FU || received[3] != 0x78U));
    if (received[1] != 0x50U) {
        ++confirmations;
    }
    assert(replies != 0U && attempts == replies);
    if (!confirm_ok) {
        return ISOTP_RET_ERROR;
    }
    return ISOTP_RET_OK;
}

bool board_can_discard_rx(void)
{
    ++discards;
    return discard_ok;
}

static void fake_reset(void)
{
    assert(received[0] == 2U && received[1] == 0x51U && received[2] == 1U);
    assert(confirm_ok && owner.image_valid && owner.state == BOOT_DONE);
    ++resets;
}

static void setup(bool maintenance)
{
    const IsoTp_Params link = {
        .recvPhysId = 0x7E0U, .recvFuncId = 0x7DFU, .sendid = 0x7E8U,
        .sendBuf = tx, .sendBufSize = sizeof(tx), .recvBuf = rx, .recvBufSize = sizeof(rx),
        .framePadding = true, .blockSize = 1U, .sendCanMsg = fake_send, .getTimeMs = clock_ms
    };
    memset(medium, 0xFF, sizeof(medium));
    memset(received, 0, sizeof(received));
    tx_result = ISOTP_RET_OK;
    confirm_ok = discard_ok = link_ready = true;
    drop_on_erase = drop_on_send = false;
    attempts = replies = writes = erases = reads = fail_erase = 0U;
    confirmations = resets = discards = 0U;
    send_delay = 0U;
    confirm_delay = 0U;
    now = 0;
    boot_protocol_init(&owner, &flash, maintenance, false);
    assert(boot_diag_init(&server, &link, &owner, fake_reset));
    assert(server.serviceNum == 6U && server.session == UDS_SESSION_DEFAULT);
}

static void step(void)
{
    ++now;
    uds_advance_ms(&server, 1U);
    Uds_Run(&server);
}

static void request(const uint8_t *pdu, uint16_t size)
{
    assert(!Uds_JobActive(&server));
    uint8_t frame[8] = {0};
    if (size <= 7U) {
        frame[0] = (uint8_t)size;
        memcpy(frame + 1U, pdu, size);
        IsoTp_HandleIncomingCanMsg(&server.isotp, 0x7E0U, frame, sizeof(frame));
    } else {
        frame[0] = 0x10U | (uint8_t)(size >> 8);
        frame[1] = (uint8_t)size;
        memcpy(frame + 2U, pdu, 6U);
        IsoTp_HandleIncomingCanMsg(&server.isotp, 0x7E0U, frame, sizeof(frame));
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
            IsoTp_HandleIncomingCanMsg(&server.isotp, 0x7E0U, frame, sizeof(frame));
            offset += count;
            sequence = (sequence + 1U) & 15U;
        }
    }
    step();
}

static void nrc(uint8_t sid, uint8_t result)
{
    assert(received[0] == 3U && received[1] == 0x7FU &&
           received[2] == sid && received[3] == result);
}

static void expect(const legacy_reply_t *r)
{
    assert(received[0] == r->len && memcmp(received + 1U, r->bytes, r->len) == 0);
}

static void complete(void)
{
    for (unsigned i = 0U; i < 100U && Uds_JobActive(&server); ++i) {
        step();
    }
    assert(!Uds_JobActive(&server));
}

static void erase_ready(void)
{
    request(session, sizeof(session));
    assert(received[1] == 0x50U);
    request(download, sizeof(download));
    nrc(0x34U, 0x78U);
    assert(Uds_JobActive(&server) && erases == 0U);
    complete();
    assert(received[1] == 0x74U && erases == 2U && owner.state == BOOT_DOWNLOAD);
}

/* The old wire dispatcher (separate Host-only translation unit) establishes
 * exact positive/negative expected responses and transaction effects. */
static void differential(void)
{
    legacy_reply_t r[7], temp;
    uint8_t expected_app[16], expected_meta[16];
    unsigned expected_erases, expected_writes;
    setup(true);
    legacy_init(&reference, &flash, true, false);
    legacy_request(&reference, session, sizeof(session), &r[0]);
    legacy_request(&reference, download, sizeof(download), &r[1]);
    do { legacy_poll(&reference, &r[2]); } while (r[2].len == 0U);
    legacy_request(&reference, transfer, sizeof(transfer), &r[3]);
    legacy_request(&reference, finish, sizeof(finish), &r[4]);
    do { legacy_poll(&reference, &r[5]); } while (r[5].len == 0U);
    legacy_request(&reference, reset, sizeof(reset), &r[6]);
    memcpy(expected_app, medium, sizeof(expected_app));
    memcpy(expected_meta, medium + BOOT_META_BASE - BOOT_APP_BASE, sizeof(expected_meta));
    expected_erases = erases;
    expected_writes = writes;
    assert(reference.image_valid);

    setup(true);
    boot_diag_app_handoff(&server);
    expect(&r[0]);
    request(download, sizeof(download));
    expect(&r[1]);
    assert(confirmations == 1U && erases == 0U);
    complete();
    expect(&r[2]);
    request(transfer, sizeof(transfer));
    nrc(0x36U, 0x78U);
    assert(writes == 0U);
    complete();
    expect(&r[3]);
    request(finish, sizeof(finish));
    expect(&r[4]);
    assert(!owner.image_valid);
    complete();
    expect(&r[5]);
    assert(owner.image_valid && owner.state == BOOT_DONE);
    assert(expected_erases == erases && expected_writes == writes);
    assert(memcmp(expected_app, medium, sizeof(expected_app)) == 0);
    assert(memcmp(expected_meta, medium + BOOT_META_BASE - BOOT_APP_BASE, sizeof(expected_meta)) == 0);
    assert(boot_image_valid(&flash, NULL));
    request(reset, sizeof(reset));
    expect(&r[6]);
    assert(resets == 1U);
    step();
    assert(resets == 1U);

    const uint8_t probes[][3] = {
        {0x22U,0xF1U,0x89U}, {0x22U,0xF1U,0xA0U}, {0x22U,0xF1U,0xB0U},
        {0x10U,0x82U,0U}, {0x11U,0x01U,0U}, {0x34U,0U,0U},
        {0x36U,0U,0U}, {0x37U,0U,0U}, {0x55U,0U,0U}, {0x3EU,0U,0U}
    };
    const uint8_t sizes[] = {3U,3U,3U,2U,2U,1U,1U,1U,1U,1U};
    for (unsigned gate = 0U; gate < 2U; ++gate) {
        setup(gate != 0U);
        legacy_init(&reference, &flash, gate != 0U, false);
        for (unsigned i = 0U; i < sizeof(sizes); ++i) {
            legacy_request(&reference, probes[i], sizes[i], &temp);
            request(probes[i], sizes[i]);
            expect(&temp);
        }
        assert(erases == 0U && writes == 0U);
    }
}

static void failures(void)
{
    setup(true);
    request(session, sizeof(session));
    confirm_ok = false;
    request(download, sizeof(download));
    nrc(0x34U, 0x78U);
    assert(!owner.maintenance && erases == 0U && !Uds_JobActive(&server));
    step();
    assert(erases == 0U);

    setup(true);
    request(session, sizeof(session));
    request(download, sizeof(download));
    boot_diag_revoke(&server);
    step();
    assert(!owner.maintenance && erases == 0U);
    request((const uint8_t[]){0x55U}, 1U);
    nrc(0x55U, 0x22U);

    setup(true);
    erase_ready();
    request((const uint8_t[]){0x36U}, 1U);
    nrc(0x36U, 0x78U);
    assert(writes == 0U);
    complete();
    nrc(0x36U, 0x13U);
    assert(owner.state == BOOT_FAILED && writes == 0U);

    setup(true);
    erase_ready();
    uint8_t wrong[sizeof(transfer)];
    memcpy(wrong, transfer, sizeof(wrong));
    wrong[1] = 2U;
    request(wrong, sizeof(wrong));
    nrc(0x36U, 0x78U);
    complete();
    nrc(0x36U, 0x73U);
    assert(owner.state == BOOT_FAILED && writes == 0U);

    setup(true);
    erase_ready();
    request(transfer, sizeof(transfer));
    nrc(0x36U, 0x78U);
    tx_result = ISOTP_RET_ERROR;
    complete();
    assert(writes == 1U && !owner.maintenance);
    step();
    assert(writes == 1U);

    setup(true);
    erase_ready();
    request((const uint8_t[]){0x37U}, 1U);
    nrc(0x37U, 0x13U);
    assert(owner.state == BOOT_FAILED && writes == 0U);

    setup(true);
    request(session, sizeof(session));
    request(download, sizeof(download));
    drop_on_erase = true;
    unsigned before_send = attempts;
    step();
    assert(erases == 1U && attempts == before_send && !owner.maintenance);
    assert(!Uds_JobActive(&server));

    setup(true);
    request(session, sizeof(session));
    drop_on_send = true;
    request(download, sizeof(download));
    assert(!owner.maintenance && erases == 0U && confirmations == 0U);

    setup(true);
    request(session, sizeof(session));
    fail_erase = 1U;
    request(download, sizeof(download));
    nrc(0x34U, 0x78U);
    complete();
    nrc(0x34U, 0x72U);
    assert(owner.state == BOOT_FAILED && erases == 1U);

    setup(true);
    request(session, sizeof(session));
    uint8_t long_download[sizeof(download)];
    memcpy(long_download, download, sizeof(download));
    long_download[9] = 0x28U; /* 10256 bytes, six sectors; renew after four steps. */
    request(long_download, sizeof(long_download));
    unsigned prior = confirmations;
    for (unsigned i = 0U; i < 4U; ++i) {
        step();
    }
    assert(Uds_JobActive(&server) && confirmations == prior + 1U);
    nrc(0x34U, 0x78U);
    complete();

    setup(true);
    erase_ready();
    request(transfer, sizeof(transfer));
    complete();
    request(finish, sizeof(finish));
    complete();
    confirm_ok = false;
    request(reset, sizeof(reset));
    assert(received[1] == 0x51U && resets == 0U);
    assert(owner.image_valid && !owner.maintenance);
}

static void reset_deadline(void)
{
    const uint32_t delays[] = {37U, 38U, 39U, 41U};
    for (unsigned i = 0; i < 4U; ++i) {
        setup(true);
        erase_ready();
        request(transfer, sizeof(transfer));
        complete();
        request(finish, sizeof(finish));
        complete();
        send_delay = 12U;
        confirm_delay = delays[i];
        const unsigned prior = replies;
        request(reset, sizeof(reset));
        step();
        assert(replies == prior + 1U);
        if (delays[i] < 38U) {
            assert(resets == 1U);
        } else {
            assert(resets == 0U && !owner.maintenance);
        }
    }
}

/** @brief 不完整的 36 不消耗块号。仅在链路连续时允许从首帧重新发送。 */
static void interrupted_block(void)
{
    uint8_t first[] = {0x10U, 18U, 0x36U, 1U, 0U, 0xF0U, 0U, 0x20U};
    uint8_t next[8] = {0x21U};
    for (unsigned fault = 0U; fault < 2U; ++fault) {
        setup(true);
        erase_ready();
        IsoTp_HandleIncomingCanMsg(&server.isotp, 0x7E0U, first, sizeof(first));
        if (fault == 0U) {
            now += 101;
            step();
        } else {
            next[0] = 0x22U;
            IsoTp_HandleIncomingCanMsg(&server.isotp, 0x7E0U, next, sizeof(next));
        }
        assert(server.isotp.receiveProtocolResult != 0);
        next[0] = 0x21U;
        IsoTp_HandleIncomingCanMsg(&server.isotp, 0x7E0U, next, sizeof(next));
        step();
        assert(owner.state == BOOT_DOWNLOAD && owner.maintenance);
        assert(owner.offset == 0U && owner.next_sequence == 1U && writes == 0U);
        request(transfer, sizeof(transfer));
        complete();
        assert(received[1] == 0x76U && writes == 1U);
        assert(owner.offset == 16U && owner.next_sequence == 2U);
        request(transfer, sizeof(transfer));
        complete();
        assert(writes == 1U && owner.state == BOOT_FAILED);
    }

    setup(true);
    erase_ready();
    IsoTp_HandleIncomingCanMsg(&server.isotp, 0x7E0U, first, sizeof(first));
    boot_diag_revoke(&server);
    request(transfer, sizeof(transfer));
    assert(!owner.maintenance && writes == 0U);
}

int main(void)
{
    interrupted_block();
    reset_deadline();
    differential();
    failures();
    puts("U6 production role: wire/medium differential, confirmed pending, failure and reset boundaries passed.");
    return 0;
}
