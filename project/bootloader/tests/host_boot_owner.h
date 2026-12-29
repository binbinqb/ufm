/**
 * @file host_boot_owner.h
 * @brief Host-only proof of a single UDS request and service transaction owner.
 * @author binbina <qingbinjia@qq.com>
 */
#ifndef UFM_HOST_BOOT_OWNER_H
#define UFM_HOST_BOOT_OWNER_H
#ifndef UFM_BL04A_HOST_TEST
#error "Host transaction prototype must not be built into a target"
#endif

#include "uds.h"
#include "boot_protocol.h"

typedef enum {
    HOST_OWNER_IDLE,
    HOST_OWNER_ACTIVE,
    HOST_OWNER_SUBMITTED,      /**< Final reply accepted by simulated transport. */
    HOST_OWNER_NOT_CONFIRMED   /**< Cancellation or unknown transport outcome. */
} host_owner_result_t;

/* These timing values are model inputs, not measured target limits. */
#define HOST_JOB_TOTAL_MS   6000U
#define HOST_REPLY_LIMIT_MS   50U
#define HOST_PENDING_LIMIT_MS 5000U
#define HOST_PENDING_STEP_MS 1000U

typedef struct {
    UdsType uds;
    boot_protocol_t transaction;
    boot_reply_t reply;
    uint8_t deferred[BOOT_BLOCK_MAX + 2U];
    uint16_t deferred_len;
    uint8_t sid;
    uint8_t status[3];
    uint32_t now_ms;
    uint32_t epoch;
    uint32_t job_started_ms;
    uint32_t reply_started_ms;
    uint32_t tried_ms;
    uint32_t pending_ms;
    unsigned service_calls;
    unsigned busy_dropped;
    bool active;
    bool online;
    bool maintenance;
    bool approved; /**< Injected model fact, never a security implementation. */
    bool attempted;
    bool has_pending;
    bool progressed;
    host_owner_result_t result;
} host_boot_owner_t;

/** @brief One simulated owner with a RAM-only medium and fake ISO-TP adapter. */
bool host_boot_owner_init(host_boot_owner_t *owner, const boot_flash_t *mock,
                          const IsoTp_Params *link, bool maintenance, bool approved,
                          uint32_t now_ms, uint32_t epoch);

/** @brief Deliver a model CAN frame using the actual ISO-TP decoder. */
void host_boot_owner_receive(host_boot_owner_t *owner, uint32_t id,
                             const uint8_t *data, uint8_t size);

/** @brief Run one simulated foreground step; false progress stalls mock work. */
void host_boot_owner_step(host_boot_owner_t *owner, uint32_t now_ms,
                          bool online, uint32_t epoch, bool progress);
#endif