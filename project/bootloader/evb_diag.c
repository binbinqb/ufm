/**
 * @file evb_diag.c
 * @brief Restrict the existing UDS 0x22 handler to this demo's single-DID contract.
 * @details The shared UDS core owns SID dispatch, pending replies, timers and ISO-TP.
 *          Both images register exactly one read service and no write handlers.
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
                   uint8_t pending[8])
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
        .pendingResponseCapacity = 8U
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
