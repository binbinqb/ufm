/**
 * @file boot_diag.c
 * @brief Read-only Boot DID configuration; compile only in the default Boot.
 * @details The engineering-only image retains its independent legacy transaction.
 *          This image admits no write handler or session-changing service.
 * @author binbina <qingbinjia@qq.com>
 */
#include "boot_diag.h"
#include "evb_diag.h"

static uint8_t identity[] = {0xB0U, 1U, 0U, 0U};
static uint8_t status[3]; /* gate=0, qualified image, idle state */
static uint8_t pending_reply[8];
static boot_version_info_t boot_version;
static boot_version_info_t app_version;
static Uds_DidType dids[6] = {
    { .did=0xF189U, .type=UDS_DID_TYPE_RAM_RO, .sessionLevel=1U,
      .securityLevel=0U, .pBytes=identity, .length=sizeof(identity) },
    { .did=0xF1A0U, .type=UDS_DID_TYPE_RAM_RO, .sessionLevel=1U,
      .securityLevel=0U, .pBytes=status, .length=sizeof(status) }
};

bool boot_diag_init(UdsType *server, const IsoTp_Params *link, bool image_valid,
                    const uint8_t *boot_record, const uint8_t *qualified_app_record)
{
    uint16_t count = 2U;
    status[0] = 0U;
    status[1] = image_valid;
    status[2] = 0U;
    count = evb_diag_add_version(dids, count, sizeof(dids) / sizeof(dids[0]),
                                 boot_record, BOOT_VERSION_ROLE_BOOT, &boot_version);
    if (image_valid) {
        count = evb_diag_add_version(dids, count, sizeof(dids) / sizeof(dids[0]),
                                     qualified_app_record, BOOT_VERSION_ROLE_APP, &app_version);
    }
    return evb_diag_init(server, link, dids, count,
                        NRC_CONDITIONS_NOT_CORRECT, pending_reply, NULL, NULL);
}
