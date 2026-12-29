/**
 * @file host_boot_owner.c
 * @brief Host proof: shared UDS dispatch, one existing Boot transaction owner.
 * @details Uds_Run -> static service handler -> existing Boot request/step.
 *          Active owner -> drain other RX -> submit retained reply OR one work step.
 *          Any uncertain result -> abort old context; never replay a side effect.
 * @author binbina <qingbinjia@qq.com>
 */
#include "host_boot_owner.h"
#include "uds_elapsed.h"
#include "uds_service22.h"
#include <string.h>

/* The current service ABI has no caller context. This prototype owns one
 * server, as the isolated EVB does; it is not linked into any firmware target. */
static host_boot_owner_t *current;
static uint8_t role[] = {0xB0U, 1U, 0U, 0U};
static Uds_DidType dids[] = {
    {0xF189U, UDS_DID_TYPE_RAM_RO, UDS_SESSION_DEFAULT, UDS_SA_NONE, role, sizeof(role)},
    {0xF1A0U, UDS_DID_TYPE_RAM_RO, UDS_SESSION_DEFAULT, UDS_SA_NONE, NULL, 3U}
};

static bool permitted(const host_boot_owner_t *o)
{
    return o->maintenance && o->approved && o->online;
}

/* A model credential is latched at explicit initialization. Revocation must
 * not be misrepresented by a subsequently restored external input. */
static bool effective_permit(const host_boot_owner_t *o)
{
    return permitted(o) && o->transaction.maintenance;
}

static void invalidate(host_boot_owner_t *o)
{
    const boot_flash_t *media = o->transaction.flash;
    const bool image_valid = o->transaction.image_valid;
    const bool gate = effective_permit(o);

    o->active = false;
    o->deferred_len = 0U;
    o->reply.len = 0U;
    o->has_pending = false;
    o->result = HOST_OWNER_NOT_CONFIRMED;
    Uds_Abort(&o->uds);
    o->uds.session = UDS_SESSION_DEFAULT;
    o->uds.securityLevel = UDS_SA_NONE;
    Stimer_Init(&o->uds.s3ServerTimer);
    /* Qualification derives from the previous transaction fact, not from TX.
     * On uncertain medium operations the existing core already invalidates it. */
    boot_protocol_init(&o->transaction, media, gate, image_valid);
}

static bool response_pending(const boot_reply_t *r)
{
    return r->len == 3U && r->bytes[0] == NEGATIVE_RSP && r->bytes[2] == NRC_SERVICE_BUSY;
}

static void queue_reply(host_boot_owner_t *o, const boot_reply_t *r)
{
    o->reply = *r;
    o->reply_started_ms = o->now_ms;
    o->attempted = false;
}

static void accept(UdsType *server, const uint8_t *pdu, uint16_t size)
{
    host_boot_owner_t *o = current;
    boot_reply_t reply = {0};
    ++o->service_calls;
    if (server->isFuncAddr) {
        return;
    }
    if (!effective_permit(o)) {
        (void)Uds_NegativeResponse(server, pdu[0], NRC_CONDITIONS_NOT_CORRECT);
        return;
    }
    if (pdu[0] != 0x10U && server->session != UDS_SESSION_PROGRAMMING) {
        (void)Uds_NegativeResponse(server, pdu[0], NRC_REQUEST_SEQUENCE_ERROR);
        return;
    }

    /* The shared dispatcher validates the lower length bound; the existing
     * transaction validates exact length/address/sequence. */
    o->active = true;
    o->result = HOST_OWNER_ACTIVE;
    o->sid = pdu[0];
    o->job_started_ms = o->now_ms;
    o->has_pending = false;
    o->progressed = false;
    if (pdu[0] == 0x36U && size <= sizeof(o->deferred) &&
        o->transaction.state == BOOT_DOWNLOAD) {
        /* Retain the request exactly once, never reinterpret a late PDU. */
        memcpy(o->deferred, pdu, size);
        o->deferred_len = size;
        reply = (boot_reply_t){{NEGATIVE_RSP, 0x36U, NRC_SERVICE_BUSY}, 3U};
    } else {
        boot_protocol_request(&o->transaction, pdu, size, &reply);
    }
    if (reply.len == 0U) {
        invalidate(o);
        return;
    }
    queue_reply(o, &reply);
}

static const Uds_ServiceType services[] = {
    {0x10U, 2U, false, accept}, /* Preserve exact legacy subfunction, no suppression. */
    {0x22U, 3U, false, UdsService22_ReadDataByIdentifier},
    {0x34U, 11U, false, accept},
    {0x36U, 2U, false, accept},
    {0x37U, 5U, false, accept}
};

bool host_boot_owner_init(host_boot_owner_t *o, const boot_flash_t *mock,
                          const IsoTp_Params *link, bool maintenance, bool approved,
                          uint32_t now_ms, uint32_t epoch)
{
    if (o == NULL || mock == NULL || link == NULL) {
        return false;
    }
    const Uds_ParamsType cfg = {
        .isotpParams = *link, .p2Server_ms = HOST_REPLY_LIMIT_MS,
        .p2xServer_10ms = HOST_PENDING_LIMIT_MS / 10U,
        .s3Server_ms = HOST_PENDING_LIMIT_MS,
        .unsupportedSidNrc = NRC_CONDITIONS_NOT_CORRECT
    };
    memset(o, 0, sizeof(*o));
    o->maintenance = maintenance;
    o->approved = approved;
    o->online = true;
    o->now_ms = now_ms;
    o->epoch = epoch;
    current = o;
    boot_protocol_init(&o->transaction, mock, permitted(o), false);
    o->uds.seviceTable = services;
    o->uds.serviceNum = sizeof(services) / sizeof(services[0]);
    dids[1].pBytes = o->status;
    o->uds.didTable = dids;
    o->uds.didNum = sizeof(dids) / sizeof(dids[0]);
    return Uds_Init(&o->uds, &cfg) == ISOTP_RET_OK;
}

void host_boot_owner_receive(host_boot_owner_t *o, uint32_t id,
                             const uint8_t *data, uint8_t size)
{
    if (o->online) {
        IsoTp_HandleIncomingCanMsg(&o->uds.isotp, id, data, size);
    }
}

static void discard_busy_rx(host_boot_owner_t *o)
{
    bool functional = false;
    uint16_t length = 0U;
    IsoTp_Poll(&o->uds.isotp);
    if (IsoTp_Receive(&o->uds.isotp, &functional, o->uds.payload,
                      sizeof(o->uds.payload), &length) == ISOTP_RET_OK) {
        ++o->busy_dropped;
    }
}

static void submit(host_boot_owner_t *o)
{
    int8_t result;
    if ((uint32_t)(o->now_ms - o->reply_started_ms) >= HOST_REPLY_LIMIT_MS) {
        invalidate(o);
        return;
    }
    if (o->attempted && o->tried_ms == o->now_ms) {
        return;
    }
    o->attempted = true;
    o->tried_ms = o->now_ms;

    /* The existing Boot business core already produced the byte-exact reply.
     * Submit those bytes through the single shared server's transport, without
     * regenerating a response/dispatching the handler on mailbox retry. */
    result = IsoTp_Send(&o->uds.isotp, o->reply.bytes, o->reply.len);
    if (result == ISOTP_RET_INPROGRESS) {
        return; /* The adapter explicitly reports not accepted. */
    }
    if (result != ISOTP_RET_OK) {
        invalidate(o);
        return;
    }
    if (response_pending(&o->reply)) {
        o->has_pending = true;
        o->pending_ms = o->now_ms;
        o->progressed = false;
    } else {
        if (o->sid == 0x10U && o->reply.bytes[0] == 0x50U) {
            o->uds.session = UDS_SESSION_PROGRAMMING;
        }
        if (o->transaction.state == BOOT_FAILED) {
            o->uds.session = UDS_SESSION_DEFAULT;
        }
        Stimer_Start(&o->uds.s3ServerTimer, o->uds.s3Server_ms);
        o->active = false;
        o->result = HOST_OWNER_SUBMITTED; /* Submission, not physical ACK. */
        /* All owner replies are single-frame; discard partial or complete
         * concurrent RX before admitting a new request. No controller action. */
        IsoTp_Abort(&o->uds.isotp);
    }
    o->reply.len = 0U;
}

static void work_step(host_boot_owner_t *o, bool progress)
{
    boot_reply_t reply = {0};
    uint32_t offset = o->transaction.offset;
    bool meta = o->transaction.meta_erased;
    if (!progress) {
        return; /* Host-injected no-progress wait; never refresh P2*. */
    }
    if (o->deferred_len != 0U) {
        boot_protocol_request(&o->transaction, o->deferred, o->deferred_len, &reply);
        o->deferred_len = 0U;
    } else {
        boot_protocol_poll(&o->transaction, &reply);
    }
    if (reply.len != 0U) {
        queue_reply(o, &reply);
        return;
    }
    if (offset != o->transaction.offset || meta != o->transaction.meta_erased) {
        o->progressed = true;
    }
    if (o->progressed && (uint32_t)(o->now_ms - o->pending_ms) >= HOST_PENDING_STEP_MS) {
        reply = (boot_reply_t){{NEGATIVE_RSP, o->sid, NRC_SERVICE_BUSY}, 3U};
        queue_reply(o, &reply);
    }
}

void host_boot_owner_step(host_boot_owner_t *o, uint32_t now_ms,
                          bool online, uint32_t epoch, bool progress)
{
    uint32_t elapsed = now_ms - o->now_ms;
    o->now_ms = now_ms;
    uds_advance_ms(&o->uds, elapsed);

    if (!online || online != o->online || epoch != o->epoch) {
        o->online = online;
        o->epoch = epoch;
        o->transaction.maintenance = false;
        invalidate(o);
        return;
    }
    if (!permitted(o) && (o->transaction.maintenance || o->active ||
                          o->uds.session != UDS_SESSION_DEFAULT)) {
        invalidate(o);
        return;
    }
    if (o->active) {
        discard_busy_rx(o);
        if ((uint32_t)(now_ms - o->job_started_ms) >= HOST_JOB_TOTAL_MS) {
            invalidate(o);
            return;
        }
        /* A cached final result or queued 78 cannot extend the previous P2*.
         * Only a reply accepted within that interval may start a new interval. */
        if (o->has_pending && (uint32_t)(now_ms - o->pending_ms) >= HOST_PENDING_LIMIT_MS) {
            invalidate(o);
            return;
        }
        if (o->reply.len != 0U) {
            submit(o);
        } else if (o->has_pending) {
            work_step(o, progress);
        } else {
            invalidate(o);
        }
        return;
    }

    /* S3 is evaluated before admission of a new protected request. An accepted
     * active service uses its own bounded lifetime, then S3 restarts on final. */
    if (Stimer_Timeout(&o->uds.s3ServerTimer) && o->uds.session != UDS_SESSION_DEFAULT) {
        invalidate(o);
        return;
    }
    o->status[0] = (uint8_t)effective_permit(o);
    o->status[1] = (uint8_t)o->transaction.image_valid;
    o->status[2] = (uint8_t)o->transaction.state;
    Uds_Run(&o->uds);
}