/**
 * @file    demo_signals.h
 * @brief   Publish owned product outputs through the generated RTE.
 * @details Called only from the foreground after hardware and application updates.
 * @par File type
 * Product signal publication interface.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-25
 */
#ifndef UFM_DEMO_SIGNALS_H
#define UFM_DEMO_SIGNALS_H
#include "body_app.h"
#include "board_io.h"

/** @brief Publish one completed foreground decision and its measured I/O status. */
void demo_publish(const body_state_t *state, const body_io_t *io, uint32_t now_ms);
/** @brief Submit one stable key edge once; true means software queue accepted. */
bool demo_event(rte_button_id_t id, rte_button_action_t action, uint8_t seq, uint32_t now_ms);
#endif
