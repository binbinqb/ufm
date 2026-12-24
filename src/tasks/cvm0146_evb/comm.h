#ifndef PRODUCT_COMM_H
#define PRODUCT_COMM_H

#include <stdint.h>

/* 初始化成功后，每轮先接收，应用完成输出和反馈后再发送。 */
int comm_init(void);
/** @brief Return the physical CAN port mask required by the EVB communication table. */
unsigned comm_required_can_mask(void);
void comm_rx_run(uint32_t now_ms, uint32_t elapsed_ms);
/* 仅在本轮已刷新总线状态后采样，未知状态不清除已知离线故障。 */
void comm_observe_status(uint32_t now_ms);
void comm_tx_run(uint32_t elapsed_ms);

#endif
