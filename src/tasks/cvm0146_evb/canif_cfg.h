#ifndef PRODUCT_CANIF_CFG_H
#define PRODUCT_CANIF_CFG_H

#include "canif.h"
#include "ulp/sys_monitor.h"

typedef struct {
	sys_fault_t status_error;
	sys_fault_t bus_off;
} comm_faults_t;

/* 与 comm_ports 同序，仅 EVB 前台写。 */
extern volatile comm_faults_t comm_faults[];

/* 产品内部的通道表、路由表及其回调。主循环只需包含 comm.h。 */
extern canif_channel_t comm_ports[];
extern const unsigned comm_port_count;
#if CONFIG_UDS == 1 || CONFIG_DBC == 1
extern const canif_route_t comm_routes[];
extern const unsigned comm_route_count;
#endif

#if CONFIG_DBC == 1
void comm_dbc_receive(unsigned channel, const can_msg_t *msg, uint32_t received_ms);
bool comm_set_dbc_rx(const canif_route_t *route, bool enable);
#endif
#if CONFIG_UDS == 1
#define DIAG_PHYS 0x7e0u
#define DIAG_FUNC 0x7dfu
#define DIAG_RESP 0x7e8u
void comm_diag_receive(unsigned channel, const can_msg_t *msg, uint32_t received_ms);
void comm_diag_tx_failed(const can_msg_t *msg);
#if CONFIG_LIB_SHELL == 1 && CONFIG_CANIF_CMD == 1
void comm_diag_debug_read(unsigned *received, uint8_t *session);
#endif
#endif
#endif
