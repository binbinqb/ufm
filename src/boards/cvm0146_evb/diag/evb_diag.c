/**
 * @file evb_diag.c
 * @brief Restrict the existing UDS 0x22 handler to this demo's single-DID contract.
 * @details The shared UDS core owns SID dispatch, pending replies, timers and ISO-TP.
 *          The default binding registers one read service; APP may add a handoff job.
 * @author binbina <qingbinjia@qq.com>
 */
#include "evb_diag.h"
#include "uds_service22.h"
#include <stddef.h>

static void read_single_did(UdsType *server, const uint8_t *pdu, uint16_t length)
{
    if (length != 3U) {
        Uds_NegativeResponse(server, 0x22U, NRC_INVALID_MESSAGE_LENGTH_OR_FORMAT);
        return;
    }
    UdsService22_ReadDataByIdentifier(server, pdu, length);
}

static const Uds_ServiceType services[] = {
    { .sid = 0x22U, .minLen = 3U, .subFuncOwner = false,
      .service = read_single_did }
};

bool evb_diag_init(UdsType *server, const IsoTp_Params *link,
                   Uds_DidTable dids, uint16_t count, uint8_t unknown_nrc,
                   uint8_t pending[8], Uds_JobType *job,
                   const Uds_JobConfig *job_config)
{
    if (server == NULL || link == NULL || dids == NULL || count == 0U || pending == NULL) {
        (void)Uds_Init(server, NULL);
        return false;
    }
    const Uds_ParamsType cfg = {
        .isotpParams = *link,
        .p2Server_ms = 50U,
        .p2xServer_10ms = 500U,
        .s3Server_ms = 5000U,
        .unsupportedSidNrc = unknown_nrc,
        .pendingResponse = pending,
        .pendingResponseCapacity = 8U,
        .job = job,
        .jobConfig = job_config
    };
    if (Uds_Init(server, &cfg) != ISOTP_RET_OK) {
        return false;
    }
    server->seviceTable = services;
    server->serviceNum = sizeof(services) / sizeof(services[0]);
    server->securityTable = NULL;
    server->didTable = dids;
    server->didNum = count;
    return true;
}

uint16_t evb_diag_add_version(Uds_DidType *dids, uint16_t count, uint16_t capacity,
                              const uint8_t *record, uint8_t expected_role,
                              boot_version_info_t *info)
{
    uint16_t software_did;
    uint16_t build_did;
    if (dids == NULL || count > capacity || capacity - count < 2) {
        return count;
    }
    if (!boot_version_decode(record, BOOT_VERSION_RECORD_SIZE, expected_role, info)) {
        return count;
    }
    if (expected_role == BOOT_VERSION_ROLE_BOOT) {
        software_did = BOOT_DID_SW_VERSION;
        build_did = BOOT_DID_BUILD_ID;
    } else {
        software_did = APP_DID_SW_VERSION;
        build_did = APP_DID_BUILD_ID;
    }

    dids[count++] = (Uds_DidType){
        .did = software_did, .type = UDS_DID_TYPE_RAM_RO,
        .sessionLevel = UDS_SESSION_DEFAULT, .securityLevel = UDS_SA_NONE,
        .pBytes = info->software, .length = sizeof(info->software)
    };
    dids[count++] = (Uds_DidType){
        .did = build_did, .type = UDS_DID_TYPE_RAM_RO,
        .sessionLevel = UDS_SESSION_DEFAULT, .securityLevel = UDS_SA_NONE,
        .pBytes = info->build_id, .length = sizeof(info->build_id)
    };
    return count;
}
