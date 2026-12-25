/**
 * @file    body_demo.h
 * @brief   Foreground entry points shared by the firmware and Host-SIL.
 * @details Called from a single foreground context, not an interrupt. Initialize
 *          once after sys_init; a failed CAN setup does not disable local control.
 * @par File type
 * Product foreground interface.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-25
 */
#ifndef UFM_EVB_BODY_DEMO_H
#define UFM_EVB_BODY_DEMO_H
#include <stdint.h>

/** @brief Bind the physical EVB inputs, outputs and two communication ports. */
void body_demo_init(void);
/** @brief Run one foreground pass at the supplied raw millisecond tick. */
void body_demo_run(uint32_t now_ms);
#endif
