/**
 * @file app_diag.c
 * @brief APP-specific DID configuration for the common read-only UDS service.
 * @author binbina <qingbinjia@qq.com>
 */
#include "app_diag.h"
#include "evb_diag.h"

static uint8_t version[] = {0xA0U, 1U, 0U, 0U};
static uint8_t pending_reply[8];
static Uds_DidType dids[] = {
    { .did = 0xF189U, .type = UDS_DID_TYPE_RAM_RO, .sessionLevel = 1U,
      .securityLevel = 0U, .pBytes = version, .length = sizeof(version) }
};

bool app_diag_init(UdsType *server, const IsoTp_Params *link)
{
    return evb_diag_init(server, link, dids, sizeof(dids) / sizeof(dids[0]),
                        NRC_SERVICE_NOT_SUPPORTED, pending_reply);
}
