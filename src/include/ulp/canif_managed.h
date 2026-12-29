/**
 * @file    canif_managed.h
 * @brief   Foreground control and observation of opt-in Classic CAN ports.
 * @details Only the channel lifecycle owner may change attachment, gate or epoch.
 *          Control and observation calls return OK (0), INVALID for a bad
 *          channel/argument, STATE for a rejected transition, or IO when a
 *          controller observation or callback operation fails.
 *          The caller proves producer quiescence and isolation of old hardware
 *          mailboxes before opening a new epoch. Neither clearing faults nor
 *          removing an RX callback supplies that proof.
 * @par File type
 * UFM communication middleware interface.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-25
 */
#ifndef ULP_CANIF_MANAGED_H
#define ULP_CANIF_MANAGED_H

#include "ulp/can.h"
#if CONFIG_CAN_MANAGED == 1
#include <stdbool.h>

typedef enum {
	CANIF_UNBOUND = 0, CANIF_UNMANAGED, CANIF_MANAGED
} canif_owner_t;

typedef enum {
	CANIF_GATE_CLOSED = 0, CANIF_GATE_RX_ONLY, CANIF_GATE_FULL
} canif_gate_t;

typedef enum {
	CANIF_DETACHED = 0, CANIF_ATTACHED, CANIF_ATTACH_UNKNOWN
} canif_attach_state_t;

typedef enum {
	CANIF_CTRL_OK = 0, CANIF_CTRL_INVALID = -1,
	CANIF_CTRL_STATE = -2, CANIF_CTRL_IO = -3
} canif_ctrl_result_t;

#define CANIF_FAULT_STATUS  (1U << 0) /**< @brief Controller status could not be read. */
#define CANIF_FAULT_BUS_OFF (1U << 1) /**< @brief Controller reported Bus-Off. */
#define CANIF_FAULT_GEN_GAP (1U << 2) /**< @brief Driver Bus-Off generation changed. */

/** @brief Last foreground observation; software pending is not hardware occupancy. */
typedef struct {
	canif_gate_t gate;
	canif_attach_state_t attached;
	uint32_t epoch;                   /**< @brief Owner token, meaningful only if epoch_valid. */
	uint32_t faults;                  /**< @brief Sticky causes observed since last take_fault. */
	uint32_t bus_off_generation;
	can_node_state_t state;           /**< @brief Last actual sample; check status_known. */
	unsigned tx_pending;
	unsigned tx_discarded;            /**< @brief Accepted software entries discarded by gate or fault. */
	bool epoch_valid;
	bool protocol_only; /**< @brief FULL 下仅允许已配置的协议 ID 申请发送。 */
	bool observable;
	bool status_known;
	bool rx_pending;
	bool rx_queue_loss;               /**< @brief Receive software queue overflow since epoch admission. */
	bool rx_hardware_loss;            /**< @brief Driver-reported overflow; driver latch is not cleared here. */
	bool rx_loss;                     /**< @brief Either source reported loss. */
} canif_managed_obs_t;

/** @brief Number of bound managed identities; zero before binding or after failed mixed rollback. */
unsigned canif_managed_count(void);

/** @brief Enable controller status sampling after configuration; disable only when detached and closed. */
int canif_managed_set_observable(unsigned channel, bool configured);
/** @brief Sample the configured port and install its RX callback, leaving ingress closed. */
int canif_managed_attach(unsigned channel);
/** @brief Remove the callback from a closed port. Success is not a hardware-stop or queue-reset proof. */
int canif_managed_detach(unsigned channel);
/**
 * @brief Open a new owner epoch after all old producers and hardware responsibilities are isolated.
 * @param[in] channel Bound, configured and attached channel.
 * @param[in] token Fresh token from the lifecycle owner. Zero is valid after wrap.
 * @param[in] expected_generation Driver generation established during this start.
 * @return Zero on admission; a failed qualification leaves a closed port closed.
 */
int canif_managed_open_epoch(unsigned channel, uint32_t token, uint32_t expected_generation);
/**
 * @brief Change the software gate; RX_ONLY may resume the same valid epoch after a fresh status check.
 * @param[in] channel Managed channel selected by its lifecycle owner.
 * @param[in] gate Before requesting FULL, the owner proves preparation had no side effects
 *                 or its abort restored the old producer. CanIf cannot verify board restoration.
 */
int canif_managed_set_gate(unsigned channel, canif_gate_t gate);
/** @brief Restrict FULL to one standard data ID. Entering this mode discards queued TX. */
int canif_managed_limit_tx(unsigned channel, bool protocol_only, uint32_t id);
/** @brief Read cached status and current software queue facts; out is unchanged on failure. */
int canif_managed_observe(unsigned channel, canif_managed_obs_t *out);
/** @brief Consume sticky controller faults without opening ingress; out is unchanged on failure. */
int canif_managed_take_fault(unsigned channel, uint32_t *out);

#endif /* CONFIG_CAN_MANAGED */
#endif /* ULP_CANIF_MANAGED_H */
