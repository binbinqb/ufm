/**
 * @file boot_diag.c
 * @brief Product-owned UDS service binding and single job scheduling.
 * @details Shared services encode/decode wire fields; boot_protocol owns all
 *          image state, address limits, sequence, media action and commit.
 * @author binbina <qingbinjia@qq.com>
 */
/*
 * boot_diag_init -> Uds_Init -> static six-service table, one U4 job
 * APP handoff -> session_reply -> accepted 50 02 before ingress
 * Uds_Run -> service wrapper -> typed owner/admission -> one job
 * job_step -> 78 (confirm) -> erase/transfer/verify -> terminal response
 * job_submitted -> confirm exact TX0; 51 -> reset
 * revoke/cancel -> close maintenance before dropping old RX/transport
 */
#include "boot_diag.h"
#include "boot_timing.h"
#include "board_can.h"
#include "uds_service10.h"
#include "uds_service11.h"
#include "uds_service22.h"
#include "uds_service34.h"
#include "uds_service36.h"
#include "uds_service37.h"
#include <stddef.h>

#define BOOT_P2_MS            (50U)     /**< Advertised physical session timing. */
#define BOOT_P2STAR_10MS       (500U)    /**< Advertised P2* in units of 10 ms. */
#define BOOT_JOB_LIMIT_MS      (120000U) /**< Bound one accepted job on visible link time. */
#define BOOT_NRC_BUSY_REPEAT   (0x21U)   /**< Old role response to an occupied transaction. */

typedef enum {
    JOB_NONE, JOB_ERASE, JOB_TRANSFER, JOB_VERIFY, JOB_RESET
} boot_job_action_t;

static boot_protocol_t *owner;
static Uds_JobType job;
static boot_job_action_t action;
static bool pending_confirmed;
static uint32_t last_pending_ms;
static unsigned completed_steps;
static void (*reset_target)(void);

static uint8_t identity[] = {0xB0U, 1U, 0U, 0U};
static uint8_t status[3];
static Uds_DidType dids[] = {
    { .did = 0xF189U, .type = UDS_DID_TYPE_RAM_RO, .sessionLevel = UDS_SESSION_DEFAULT,
      .securityLevel = UDS_SA_NONE, .pBytes = identity, .length = sizeof(identity) },
    { .did = 0xF1A0U, .type = UDS_DID_TYPE_RAM_RO, .sessionLevel = UDS_SESSION_DEFAULT,
      .securityLevel = UDS_SA_NONE, .pBytes = status, .length = sizeof(status) }
};

static void close_gate(UdsType *server)
{
    boot_protocol_revoke(owner);
    server->unsupportedSidNrc = NRC_CONDITIONS_NOT_CORRECT;
}

void boot_diag_revoke(UdsType *server)
{
    close_gate(server);
    Uds_Abort(server);
}

static void session_reply(UdsType *server)
{
    uint8_t reply[6];
    const uint32_t start = (uint32_t)server->isotp.getTimeMs();
    if (!board_can_discard_rx()) {
        boot_diag_revoke(server);
        return;
    }
    const uint8_t length = UdsService10_ProgrammingReply(reply, BOOT_P2_MS, BOOT_P2STAR_10MS);
    if (Uds_PositiveResponse(server, reply, length) != ISOTP_RET_OK) {
        boot_diag_revoke(server);
        return;
    }
    const uint32_t elapsed = (uint32_t)server->isotp.getTimeMs() - start;
    if (elapsed >= BOOT_P2_MS) {
        boot_diag_revoke(server);
        return;
    }
    /* 50 02 也必须由本次 TX0 确认，才开放后续下载。 */
    const int8_t result = board_can_confirm_tx(false, BOOT_P2_MS - elapsed);
    if (result != ISOTP_RET_OK || (uint32_t)server->isotp.getTimeMs() - start >= BOOT_P2_MS) {
        boot_diag_revoke(server);
        return;
    }
    boot_protocol_enter(owner);
}

void boot_diag_app_handoff(UdsType *server)
{
    /* No synthetic request: the startup handoff was consumed exactly once. */
    if (!owner->maintenance) {
        (void)Uds_NegativeResponse(server, 0x10U, NRC_CONDITIONS_NOT_CORRECT);
        return;
    }
    session_reply(server);
}

static bool begin(UdsType *server, boot_job_action_t requested, uint8_t sid)
{
    if (!Uds_JobBegin(server)) {
        close_gate(server);
        (void)Uds_NegativeResponse(server, sid, NRC_CONDITIONS_NOT_CORRECT);
        return false;
    }
    action = requested;
    pending_confirmed = false;
    completed_steps = 0U;
    return true;
}

static void service_session(UdsType *server, const uint8_t *pdu, uint16_t length)
{
    if (server->isFuncAddr) {
        return;
    }
    const uint8_t nrc = UdsService10_ParseProgramming(pdu, length);
    if (nrc != 0U) {
        (void)Uds_NegativeResponse(server, 0x10U, nrc);
        return;
    }
    session_reply(server);
}

static void service_reset(UdsType *server, const uint8_t *pdu, uint16_t length)
{
    if (server->isFuncAddr) {
        return;
    }
    uint8_t nrc = UdsService11_ParseHardReset(pdu, length);
    if (nrc == 0U && !boot_protocol_reset_allowed(owner)) {
        nrc = NRC_CONDITIONS_NOT_CORRECT;
    }
    if (nrc != 0U) {
        (void)Uds_NegativeResponse(server, 0x11U, nrc);
        return;
    }
    (void)begin(server, JOB_RESET, 0x11U);
}

static void service_read(UdsType *server, const uint8_t *pdu, uint16_t length)
{
    if (server->isFuncAddr) {
        return;
    }
    status[0] = (uint8_t)owner->maintenance;
    status[1] = (uint8_t)owner->image_valid;
    status[2] = (uint8_t)owner->state;
    UdsService22_ReadSingleDid(server, pdu, length);
}

static void service_download(UdsType *server, const uint8_t *pdu, uint16_t length)
{
    uint32_t address;
    uint32_t size;
    if (server->isFuncAddr) {
        return;
    }
    uint8_t nrc = UdsService34_ParseFixedDownload(pdu, length, &address, &size);
    if (nrc == 0U) {
        nrc = boot_protocol_download(owner, address, size);
    }
    if (nrc != 0U) {
        (void)Uds_NegativeResponse(server, 0x34U, nrc);
        return;
    }
    (void)begin(server, JOB_ERASE, 0x34U);
}

static void service_transfer(UdsType *server, const uint8_t *pdu, uint16_t length)
{
    (void)pdu;
    (void)length;
    if (server->isFuncAddr) {
        return;
    }
    /* Preserve the observed Boot contract: every 36 in DOWNLOAD first
     * receives 78, even when its sequence or payload later fails validation. */
    (void)begin(server, JOB_TRANSFER, 0x36U);
}

static void service_exit(UdsType *server, const uint8_t *pdu, uint16_t length)
{
    uint32_t crc;
    if (server->isFuncAddr) {
        return;
    }
    uint8_t nrc = UdsService37_ParseCrc(pdu, length, &crc);
    if (nrc != 0U) {
        boot_protocol_fail(owner);
    } else {
        nrc = boot_protocol_finish(owner, crc);
    }
    if (nrc != 0U) {
        (void)Uds_NegativeResponse(server, 0x37U, nrc);
        return;
    }
    (void)begin(server, JOB_VERIFY, 0x37U);
}

/* Minimum length 1 and no SPR stripping are deliberate. Role admission must
 * precede raw subfunction/length checks; shared typed parsers enforce length. */
static const Uds_ServiceType services[] = {
    { .sid = 0x10U, .minLen = 1U, .service = service_session },
    { .sid = 0x11U, .minLen = 1U, .service = service_reset },
    { .sid = 0x22U, .minLen = 1U, .service = service_read },
    { .sid = 0x34U, .minLen = 1U, .service = service_download },
    { .sid = 0x36U, .minLen = 1U, .service = service_transfer },
    { .sid = 0x37U, .minLen = 1U, .service = service_exit }
};

/** @brief Preserve role admission order; no hardware activity or state writes. */
static uint8_t admit(UdsType *server, void *context, const uint8_t *pdu, uint16_t length)
{
    (void)context;
    (void)length;
    const uint8_t sid = pdu[0];
    if (sid == 0x22U) {
        return 0U;
    }
    if (!Uds_JobActive(server)) {
        if (owner->state == BOOT_ERASE || owner->state == BOOT_VERIFY) {
            return BOOT_NRC_BUSY_REPEAT;
        }
    }
    if (!owner->maintenance) {
        return NRC_CONDITIONS_NOT_CORRECT;
    }
    if (Uds_JobActive(server)) {
        /* Reobserve physical link continuity after each work step and each
         * accepted send. This observes the board's existing epoch and clears
         * stale RX on discontinuity; it does not mutate the image transaction. */
        if (!board_can_ready()) {
            return NRC_CONDITIONS_NOT_CORRECT;
        }
        return 0U;
    }
    if (sid == 0x34U && owner->state != BOOT_READY) {
        return NRC_REQUEST_SEQUENCE_ERROR;
    }
    if ((sid == 0x36U || sid == 0x37U) && owner->state != BOOT_DOWNLOAD) {
        return NRC_REQUEST_SEQUENCE_ERROR;
    }
    return 0U;
}

/** @brief Encode a job's NRC response without re-entering the UDS transport. */
static void job_nrc(Uds_JobResponse *reply, uint8_t sid, uint8_t nrc)
{
    reply->bytes[0] = NEGATIVE_RSP;
    reply->bytes[1] = sid;
    reply->bytes[2] = nrc;
    reply->length = 3U;
}

static Uds_JobStepResult finish_reply(void)
{
    /* Clear frames received during work before sending the terminal reply.
     * A tester's next request after the terminal response must stay visible. */
    if (!board_can_discard_rx()) {
        return UDS_JOB_FAILED;
    }
    return UDS_JOB_REPLY;
}

static Uds_JobStepResult transfer_step(const uint8_t *pdu, uint16_t length,
                                       Uds_JobResponse *reply)
{
    uint8_t sequence;
    const uint8_t *data;
    uint16_t size;
    uint8_t nrc = UdsService36_ParseBlock(pdu, length, &sequence, &data, &size);
    if (nrc != 0U) {
        boot_protocol_fail(owner);
    } else {
        nrc = boot_protocol_transfer(owner, sequence, data, size);
    }
    if (nrc == 0U) {
        reply->length = UdsService36_BlockReply(reply->bytes, sequence);
    } else {
        job_nrc(reply, 0x36U, nrc);
    }
    return finish_reply();
}

static Uds_JobStepResult media_step(UdsType *server, Uds_JobResponse *reply, bool erasing)
{
    uint8_t sid = 0x37U;
    if (erasing) {
        sid = 0x34U;
    }
    const boot_work_t result = boot_protocol_poll(owner);
    ++completed_steps;
    if (result == BOOT_WORK_FAILED) {
        job_nrc(reply, sid, NRC_GENERAL_PROGRAMMING_FAILURE);
        return finish_reply();
    }
    if (result == BOOT_WORK_DONE) {
        if (erasing) {
            reply->length = UdsService34_DownloadReply(reply->bytes, BOOT_BLOCK_MAX + 2U);
        } else {
            reply->length = UdsService37_ExitReply(reply->bytes);
        }
        return finish_reply();
    }
    const uint32_t now_ms = (uint32_t)server->isotp.getTimeMs();
    if (boot_pending_due(now_ms, last_pending_ms, completed_steps, erasing)) {
        job_nrc(reply, sid, NRC_SERVICE_BUSY);
        pending_confirmed = false;
        return UDS_JOB_REPLY;
    }
    return UDS_JOB_WAIT;
}

static Uds_JobStepResult job_step(UdsType *server, void *context, const uint8_t *pdu,
                                 uint16_t length, Uds_JobResponse *reply)
{
    (void)context;
    if (action == JOB_RESET) {
        reply->length = UdsService11_HardResetReply(reply->bytes);
        return finish_reply();
    }
    if (action == JOB_NONE) {
        return UDS_JOB_FAILED;
    }
    if (!pending_confirmed) {
        /* No Flash operation is launched before the exact 78 is confirmed. */
        job_nrc(reply, pdu[0], NRC_SERVICE_BUSY);
        return UDS_JOB_REPLY;
    }
    switch (action) {
    case JOB_ERASE:
        return media_step(server, reply, true);
    case JOB_TRANSFER:
        return transfer_step(pdu, length, reply);
    case JOB_VERIFY:
        return media_step(server, reply, false);
    default:
        return UDS_JOB_FAILED;
    }
}

static bool job_submitted(UdsType *server, void *context,
                          const Uds_JobResponse *reply, bool pending)
{
    (void)context;
    (void)reply;
    if (pending) {
        pending_confirmed = true;
        last_pending_ms = (uint32_t)server->isotp.getTimeMs();
        completed_steps = 0U;
        return true;
    }
    if (action == JOB_RESET) {
        reset_target();
        return false; /* A real reset never returns; do not replay 51. */
    }
    action = JOB_NONE;
    return true;
}

static void job_cancel(UdsType *server, void *context, uint8_t sid, Uds_JobCancelReason reason)
{
    (void)context;
    (void)sid;
    (void)reason;
    close_gate(server);
    action = JOB_NONE;
    (void)board_can_discard_rx();
}

static const Uds_JobConfig job_config = {
    .totalTimeout_ms = BOOT_JOB_LIMIT_MS,
    .admit = admit,
    .step = job_step,
    .cancel = job_cancel,
    .confirm = board_can_confirm_tx,
    .submitted = job_submitted
};

bool boot_diag_init(UdsType *server, const IsoTp_Params *link,
                    boot_protocol_t *transaction, void (*reset)(void))
{
    if (server == NULL || link == NULL || transaction == NULL || reset == NULL) {
        return false;
    }
    owner = transaction;
    reset_target = reset;
    action = JOB_NONE;
    Uds_ParamsType params = {
        .isotpParams = *link,
        .p2Server_ms = BOOT_P2_MS,
        .p2xServer_10ms = BOOT_P2STAR_10MS,
        /* The old role has no S3 session expiry. Core stays DEFAULT and
         * the transaction owner is the only session/admission authority. */
        .s3Server_ms = 5000U,
        .unsupportedSidNrc = NRC_CONDITIONS_NOT_CORRECT,
        .job = &job,
        .jobConfig = &job_config
    };
    if (owner->maintenance) {
        params.unsupportedSidNrc = NRC_SERVICE_NOT_SUPPORTED;
    }
    if (Uds_Init(server, &params) != ISOTP_RET_OK) {
        return false;
    }
    server->seviceTable = services;
    server->serviceNum = sizeof(services) / sizeof(services[0]);
    server->didTable = dids;
    server->didNum = sizeof(dids) / sizeof(dids[0]);
    return true;
}
