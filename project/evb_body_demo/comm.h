/**
 * @file    comm.h
 * @brief   EVB body demo communication and receive discontinuity contract.
 * @details Foreground only. The generated RTE owns the application signals;
 *          this module owns the CAN0/CAN1 routes and receive fences.
 * @par File type
 * Product interface.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-25
 * @version V0.2
 */
#ifndef EVB_BODY_DEMO_COMM_H
#define EVB_BODY_DEMO_COMM_H

#include "rte_types.h"
#include "ulp/config.h"

/** @brief Clear startup state before the board initializes CAN; not a runtime restart. */
void comm_reset(void);

/**
 * @brief Initialize DBC bindings and register CanIf once after board CAN init.
 * @return True when registered; otherwise both ports remain unready.
 */
bool comm_init(void);

/**
 * @brief Advance RX timeouts, observe port faults and dispatch new CAN frames.
 * @param[in] now_ms Current raw foreground tick, milliseconds.
 * @param[in] elapsed_ms Time since the previous call; zero still observes and dispatches.
 */
void comm_rx_run(uint32_t now_ms, uint32_t elapsed_ms);
#if CONFIG_CAN_MANAGED == 1
#define COMM_LAMP_GROUP (1U << 0) /**< @brief Lamp targets must be revalidated after a gate change. */
#define COMM_RGB_GROUP  (1U << 1) /**< @brief RGB targets and shared authority need revalidation. */
/** @brief Apply final demand before event/TX; return groups invalidated this pass. */
unsigned comm_finalize(uint32_t now_ms);
#endif

/**
 * @brief Enqueue periodic TX, service CanIf and retain newly observed port faults.
 * @param[in] elapsed_ms Time since the previous call, milliseconds.
 */
void comm_tx_run(uint32_t elapsed_ms);

/** @brief Discard queued/previous RX at LOCAL to REMOTE mode transition. */
void comm_enter_remote(void);

/**
 * @brief Consume the sticky remote-authority discontinuity.
 * @return True if authority was lost since the previous consumption.
 * @note Consume from the application step, never from a zero-elapsed loop.
 */
bool comm_take_permit_gap(void);

/** @brief True once a valid LampCommand has been accepted since startup. */
bool comm_lamp_seen(void);

/** @brief True once a valid RgbCommand has been accepted since startup. */
bool comm_rgb_seen(void);

/**
 * @brief Report the latest CanIf observation for a port.
 * @param[in] channel Physical CAN channel, 0 or 1.
 * @return Port state; UNREADY if not registered or channel invalid.
 */
rte_port_state_t comm_port_state(unsigned channel);

/**
 * @brief Attempt one ButtonEvent transmission when communication is ready.
 * @param[in] event Complete foreground event, borrowed only for this call.
 * @return True for software queue acceptance; not a controller or bus ACK.
 */
bool comm_event_send(const app_button_event_t *event);

#endif

