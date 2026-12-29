/**
 * @file boot_diag.c
 * @brief Read-only Boot DID configuration; compile only in the default Boot.
 * @details The engineering-only image retains its independent legacy transaction
 *          until the later transaction-integration review. This default image
 *          admits no write handler or session-changing service.
 * @author binbina <qingbinjia@qq.com>
 */
#include "boot_diag.h"
#include "evb_diag.h"

static uint8_t version[] = {0xB0U, 1U, 0U, 0U};
static uint8_t status[3]; /* gate=0, qualified image, idle state */
static uint8_t pending_reply[8];
static Uds_DidType dids[] = {
    { .did=0xF189U, .type=UDS_DID_TYPE_RAM_RO, .sessionLevel=1U,
      .securityLevel=0U, .pBytes=version, .length=sizeof(version) },
    { .did=0xF1A0U, .type=UDS_DID_TYPE_RAM_RO, .sessionLevel=1U,
      .securityLevel=0U, .pBytes=status, .length=sizeof(status) }
};

bool boot_diag_init(UdsType *server, const IsoTp_Params *link, bool image_valid)
{
    status[0] = 0U;
    status[1] = image_valid;
    status[2] = 0U;
    return evb_diag_init(server, link, dids, sizeof(dids) / sizeof(dids[0]),
                        NRC_CONDITIONS_NOT_CORRECT, pending_reply);
}
