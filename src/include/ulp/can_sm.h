/**
 * @file    can_sm.h
 * @brief   Own one managed CAN lifecycle and qualified channel epoch per port.
 * @par File type
 * UFM communication middleware interface.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-25
 */
#ifndef ULP_CAN_SM_H
#define ULP_CAN_SM_H
#include "ulp/canif_managed.h"
#if CONFIG_CAN_MANAGED == 1

typedef enum {
	CAN_SM_NOT_READY = 0, CAN_SM_STARTING, CAN_SM_AVAILABLE,
	CAN_SM_STOP_PENDING, CAN_SM_STOPPING, CAN_SM_STOPPED, CAN_SM_FAULT_UNKNOWN
} can_sm_phase_t;

typedef enum {
	CAN_SM_REASON_NONE = 0, CAN_SM_REASON_UNPROVEN, CAN_SM_REASON_UNSUPPORTED,
	CAN_SM_REASON_START, CAN_SM_REASON_STATUS, CAN_SM_REASON_STOP,
	CAN_SM_REASON_TIMEOUT
} can_sm_reason_t;

typedef struct {
	unsigned channel;
	const can_bus_t *bus;
	can_cfg_t can_cfg;
	uint32_t stop_budget_ms; /**< @brief Bound attempted quiesce/abort/stop, less than half tick range. */
} can_sm_cfg_t;

typedef enum {
	CAN_SM_PREPARE_CHECK = 0, CAN_SM_PREPARE_START
} can_sm_prepare_action_t;

typedef enum {
	CAN_SM_PREPARE_CHECK_OK = 0, CAN_SM_PREPARE_COLD_PROVEN,
	CAN_SM_PREPARE_OLD_ISOLATED, CAN_SM_PREPARE_UNPROVEN, CAN_SM_PREPARE_FAILED,
	CAN_SM_PREPARE_BENCH_ISOLATED
} can_sm_prepare_result_t;

typedef enum {
	CAN_SM_ENABLE_OK = 0, CAN_SM_ENABLE_FAILED
} can_sm_enable_result_t;

typedef enum {
	CAN_SM_QUIESCE_PREPARE = 0, CAN_SM_QUIESCE_ABORT,
	CAN_SM_QUIESCE_COMMIT, CAN_SM_QUIESCE_POLL, CAN_SM_QUIESCE_CONTAIN
} can_sm_quiesce_action_t;

typedef enum {
	CAN_SM_QUIESCE_READY = 0, CAN_SM_QUIESCE_PREP_PENDING,
	CAN_SM_QUIESCE_ACTIVITY, CAN_SM_QUIESCE_UNSUPPORTED,
	CAN_SM_QUIESCE_RESTORED, CAN_SM_QUIESCE_ABORT_PENDING,
	CAN_SM_QUIESCE_COMMITTED_PENDING, CAN_SM_QUIESCE_STOP_CONFIRMED,
	CAN_SM_QUIESCE_UNKNOWN, CAN_SM_QUIESCE_STANDBY_PAD_HIGH
} can_sm_quiesce_result_t;

typedef struct {
	bool requested, allowed, wake_pending;
	bool rx_pending, rx_loss, status_known;
	unsigned tx_pending;
} can_sm_stop_guard_t;

typedef struct {
	can_sm_phase_t phase;
	can_sm_reason_t reason;
	uint32_t epoch;
	uint32_t stop_start_ms, last_action_ms;
	bool epoch_valid;
	bool board_owned; /**< @brief START handed over containment responsibility; cleared before commit or fault. */
	bool quiesce_started, aborting, unsupported;
	bool stop_timer, action_seen;
	bool contain_attempted, standby_pad_high;
} can_sm_port_t;

typedef struct {
	can_sm_phase_t phase;
	can_sm_reason_t reason;
	uint32_t epoch;
	bool epoch_valid;
	canif_gate_t gate;
	bool protocol_only; /**< @brief CanIf 仍限制业务发送。 */
	bool contain_attempted; /**< CanSM issued CONTAIN after taking board ownership. */
	bool standby_pad_high; /**< STB sampled high at containment, not proof of STOPPED. */
} can_sm_view_t;

/**
 * @brief Bind static caller arrays once after CanIf binding. CHECK has no hardware effects.
 * @param[in] cfg All managed channel identities; must remain alive until reset.
 * @param[in,out] ports State array of count entries; exclusively owned by CanSM.
 * @param[in] count Number of managed channels.
 * @return Zero for valid binding, negative on error. All APIs are foreground-only;
 *         prepare/finalize return zero for valid processing, not physical success.
 */
int can_sm_init(const can_sm_cfg_t *cfg, can_sm_port_t *ports, unsigned count);
/** @brief Consume faults, start or revoke a pending stop before RX dispatch. */
int can_sm_prepare(unsigned channel, uint32_t now_ms, bool requested, bool allowed);
/** @brief Apply final demand and advance the sole stop/abort transaction after RX and APP. */
int can_sm_finalize(unsigned channel, uint32_t now_ms, bool requested, bool allowed, bool wake_pending);
/** @brief Read owner phase and actual gate, not a board measurement; STOPPED requires a confirmed
 *          stop and callback release. Invalid input leaves out unchanged. */
int can_sm_get(unsigned channel, can_sm_view_t *out);

/** @brief CHECK validates identity only; START proves cold/old isolation and prepares hardware. */
can_sm_prepare_result_t can_sm_port_prepare(const can_sm_cfg_t *cfg, can_sm_prepare_action_t action);
/** @brief Enable a prepared closed port; report actual readiness, not software request acceptance. */
can_sm_enable_result_t can_sm_port_enable(const can_sm_cfg_t *cfg);
/**
 * @brief Advance the named board transaction; the guard is only a preliminary snapshot.
 * @note The port must protect the producer and recheck real RX, hardware and wake facts
 *       at COMMIT. Only return STOP_CONFIRMED after checked controller isolation and standby.
 *       CONTAIN is the one-shot exception after a successful START handed over ownership;
 *       called only after software CLOSED, guard may be NULL. STANDBY_PAD_HIGH confirms a
 *       checked control pad only, never controller isolation, cancellation or physical stop.
 */
can_sm_quiesce_result_t can_sm_port_quiesce(const can_sm_cfg_t *cfg,
	can_sm_quiesce_action_t action, const can_sm_stop_guard_t *guard);

#endif /* CONFIG_CAN_MANAGED */
#endif /* ULP_CAN_SM_H */
