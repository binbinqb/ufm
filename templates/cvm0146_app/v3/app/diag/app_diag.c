/**
 * @file app_diag.c
 * @brief APP role binding: read-only DIDs and deferred programming handoff.
 * @details F189 retains the legacy role/protocol identity. Installed software
 *          version and build IDs come only from validated record snapshots.
 * @author binbina <qingbinjia@qq.com>
 */
/*
 * app_diag_init -> evb_diag_init (read-only binding + one optional job)
 * app_diag_enable_programming -> register shared 10 02 handler
 * Uds_Run -> deferred handler -> programming_reply -> exact 78 submission
 *         -> programming_submitted -> confirm TX0 -> product reset to Boot
 * Cancel -> discard busy RX; no handoff or resend.
 */
#include "app_diag.h"
#include "evb_diag.h"
#include "evb_link.h"
#include "uds_service10.h"

static uint8_t identity[] = {0xA0U, 1U, 0U, 0U};
static uint8_t pending_reply[8];
static boot_version_info_t boot_version;
static boot_version_info_t app_version;
static Uds_DidType dids[5] = {
    { .did = 0xF189U, .type = UDS_DID_TYPE_RAM_RO, .sessionLevel = 1U,
      .securityLevel = 0U, .pBytes = identity, .length = sizeof(identity) }
};

static Uds_JobType programming_job;
static void (*reset_to_boot)(void);
static Uds_ServiceType services[2];

/** @brief Produce the one pending response for the retained 10 02 job. */
static Uds_JobStepResult programming_reply(UdsType *server, void *context,
                                          const uint8_t *request, uint16_t length,
                                          Uds_JobResponse *response)
{
    (void)server;
    (void)context;
    (void)request;
    (void)length;
    response->bytes[0] = NEGATIVE_RSP;
    response->bytes[1] = 0x10U;
    response->bytes[2] = NRC_SERVICE_BUSY;
    response->length = 3U;
    return UDS_JOB_REPLY;
}

/** @brief Confirm this exact SF before permitting the product's reset sequence. */
static bool programming_submitted(UdsType *server, void *context,
                                 const Uds_JobResponse *response, bool pending)
{
    (void)server;
    (void)context;
    if (!pending || response->bytes[1] != 0x10U || reset_to_boot == NULL) {
        return false;
    }
    if (!evb_link_confirm_tx()) {
        return false;
    }
    reset_to_boot();
    /* A successful system reset does not return. Never submit a second 78
     * or claim completion if the product callback unexpectedly returns. */
    return false;
}

/** @brief Revoke the old request and discard raw frames accumulated while busy. */
static void programming_cancel(UdsType *server, void *context, uint8_t sid,
                               Uds_JobCancelReason reason)
{
    (void)server;
    (void)context;
    (void)sid;
    (void)reason;
    if (!evb_link_discard_rx()) {
        /* Cannot prove that another received request is fresh. Disable
         * handoff for this startup; read-only diagnostics remain available. */
        reset_to_boot = NULL;
    }
}

/** @brief Maintain startup authorization for this physical handoff only. */
static uint8_t programming_admit(UdsType *server, void *context,
                                 const uint8_t *request, uint16_t length)
{
    (void)server;
    (void)context;
    (void)length;
    if (request[0] == 0x10U && reset_to_boot == NULL) {
        return NRC_CONDITIONS_NOT_CORRECT;
    }
    return 0U;
}

static const Uds_JobConfig programming_config = {
    .totalTimeout_ms = 5050U, /* P2 (50 ms) plus P2* (5000 ms). */
    .admit = programming_admit,
    .step = programming_reply,
    .cancel = programming_cancel,
    .submitted = programming_submitted
};

void app_diag_enable_programming(UdsType *server)
{
    services[0] = server->seviceTable[0];
    services[1] = (Uds_ServiceType){
        .sid = 0x10U, .minLen = 2U, .subFuncOwner = false,
        .service = UdsService10_DeferredProgramming
    };
    server->seviceTable = services;
    server->serviceNum = 2U;
}

bool app_diag_init(UdsType *server, const IsoTp_Params *link,
                   const uint8_t *app_record, const uint8_t *boot_record,
                   void (*handoff)(void))
{
    reset_to_boot = handoff;
    uint16_t count = 1U;
    count = evb_diag_add_version(dids, count, sizeof(dids) / sizeof(dids[0]),
                                 boot_record, BOOT_VERSION_ROLE_BOOT, &boot_version);
    count = evb_diag_add_version(dids, count, sizeof(dids) / sizeof(dids[0]),
                                 app_record, BOOT_VERSION_ROLE_APP, &app_version);
    return evb_diag_init(server, link, dids, count,
                        NRC_SERVICE_NOT_SUPPORTED, pending_reply,
                        &programming_job, &programming_config);
}
