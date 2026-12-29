/**
 * @file app_diag.c
 * @brief APP-specific read-only DID configuration.
 * @details F189 retains the legacy role/protocol identity. Installed software
 *          version and build IDs come only from validated record snapshots.
 * @author binbina <qingbinjia@qq.com>
 */
#include "app_diag.h"
#include "evb_diag.h"

static uint8_t identity[] = {0xA0U, 1U, 0U, 0U};
static uint8_t pending_reply[8];
static boot_version_info_t boot_version;
static boot_version_info_t app_version;
static Uds_DidType dids[5] = {
    { .did = 0xF189U, .type = UDS_DID_TYPE_RAM_RO, .sessionLevel = 1U,
      .securityLevel = 0U, .pBytes = identity, .length = sizeof(identity) }
};

bool app_diag_init(UdsType *server, const IsoTp_Params *link,
                   const uint8_t *app_record, const uint8_t *boot_record)
{
    uint16_t count = 1U;
    count = evb_diag_add_version(dids, count, sizeof(dids) / sizeof(dids[0]),
                                 boot_record, BOOT_VERSION_ROLE_BOOT, &boot_version);
    count = evb_diag_add_version(dids, count, sizeof(dids) / sizeof(dids[0]),
                                 app_record, BOOT_VERSION_ROLE_APP, &app_version);
    return evb_diag_init(server, link, dids, count,
                        NRC_SERVICE_NOT_SUPPORTED, pending_reply);
}
