/**
 * @file    body_app.h
 * @brief   Product decisions for the independent EVB body demo.
 * @details Targets are computed in the foreground; returned state is module-owned
 *          and remains valid until the next product step or initialization.
 * @par File type
 * Product application interface.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-25
 */
#ifndef UFM_BODY_APP_H
#define UFM_BODY_APP_H
#include "rte_types.h"
#include "ulp/config.h"

typedef struct {
    rte_lamp_request_t lamp[3]; /**< Arbitrated modes, not observed pad levels. */
    bool level[3]; /**< Current-phase GPIO targets. */
    rte_control_source_t lamp_source;
    rte_command_quality_t lamp_quality;
    uint8_t tag;
    bool tag_valid; /**< Lamp command freshness, not execution status. */
    uint8_t generation; /**< Low 8 bits of RTE generation for observation only. */
    rte_authority_t authority;

    rte_rgb_mode_t rgb_mode;
    rte_control_source_t rgb_source;
    rte_command_quality_t rgb_quality;
    bool pot_fresh;
    uint8_t duty[3]; /**< Current-phase PWM targets in percent. */

    rte_button_state_t button[3];
    rte_selected_mode_t mode; /**< Selected LOCAL/REMOTE; fault does not change selection. */
    uint8_t seq; /**< Stable edge sequence, wraps at 255. */
    uint16_t event_rejects; /**< Saturating count of failed explicit attempts. */
} body_state_t;

/** @brief Start in LOCAL with both local latches off and all keys unqualified. */
void body_app_init(void);
/** @brief Debounce keys, arbitrate requests and update current-phase targets. */
const body_state_t *body_app_step(uint32_t now_ms);
#if CONFIG_CAN_MANAGED == 1
/** @brief Revalidate affected remote groups in the same owned state; never rescan keys or advance phases. */
const body_state_t *body_app_finalize_remote(unsigned groups);
#endif
/** @brief Publish this sample's confirmed edges once, in S2/S3/S4 order. */
void body_events_publish(uint32_t now_ms);
#endif
