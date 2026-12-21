#ifndef PRODUCT_COMM_H
#define PRODUCT_COMM_H

#include <stdint.h>

/* 初始化成功后，每轮先接收，应用完成输出和反馈后再发送。 */
int comm_init(void);
void comm_rx_run(uint32_t now_ms, uint32_t elapsed_ms);
void comm_tx_run(uint32_t elapsed_ms);

#endif
