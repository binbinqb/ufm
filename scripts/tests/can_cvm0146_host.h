/**
 * @file    can_cvm0146_host.h
 * @brief   Substitute CPU and peripheral effects for the CVM0146 CAN startup tests.
 * @details Driver, CAN API, FlexCAN types and shell command formatting stay unchanged.
 * @par File type
 * Host-only test fixture; installed as ulp/sys.h in a temporary include tree.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-23
 */
#ifndef CAN_CVM0146_HOST_H
#define CAN_CVM0146_HOST_H

#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include "flexcan_drv.h"

#define CONFIG_CPU_CVM0146 1
#define CONFIG_DRIVER_CAN0 1
#define CONFIG_DRIVER_CAN1 1
#define CONFIG_DRIVER_CAN2 1
#define CONFIG_DRIVER_CAN3 1
#define CONFIG_CANIF 1
#define CONFIG_CAN_CMD 1
#define CONFIG_LIB_SHELL 1
#define CONFIG_CANIF_RX_QUEUE_SIZE 2
#define CONFIG_CANIF_TX_QUEUE_SIZE 2
#define CONFIG_SHELL_NR_PARA_MAX 8
#define SYS_PRIORITY_DEF 2
#define CLOCKDRV_APB 0

typedef enum {
    CAN0_ORed_0_15_MB_IRQn, CAN0_ORed_IRQn, CAN0_Error_IRQn,
    CAN1_ORed_0_15_MB_IRQn, CAN1_ORed_IRQn, CAN1_Error_IRQn,
    CAN2_ORed_0_15_MB_IRQn, CAN2_ORed_IRQn, CAN2_Error_IRQn,
    CAN3_ORed_0_15_MB_IRQn, CAN3_ORed_IRQn, CAN3_Error_IRQn,
    HOST_IRQ_COUNT
} IRQn_Type;

typedef struct {
    FlexCanDrvType flexCanDrv0, flexCanDrv1, flexCanDrv2, flexCanDrv3;
    int clockDrv;
} host_mcu_t;

extern host_mcu_t cvm_mcu;
extern FlexCanRegType host_regs[4];
#define CAN0 (&host_regs[0])
#define CAN1 (&host_regs[1])
#define CAN2 (&host_regs[2])
#define CAN3 (&host_regs[3])

bool ClockDrv_GetFreq(const int *clock, int source, uint32_t *hz);
void NVIC_EnableIRQ(IRQn_Type irq);
void NVIC_DisableIRQ(IRQn_Type irq);
void NVIC_ClearPendingIRQ(IRQn_Type irq);
void NVIC_SetPriority(IRQn_Type irq, unsigned priority);

/* The model acknowledges HALT synchronously; do not truncate a Host pointer to 32 bits. */
#define FlexCanReg_GetFreezeAck FlexCanReg_GetHaltMode
#define FlexCanReg_GetNotReadyFlag FlexCanReg_GetHaltMode
#define FlexCanReg_GetMsgBufferStartAddr(reg) ((uintptr_t)&(reg)->MSGBUF[0])

#define __weak
#ifdef HOST_IRQ_MODEL
uint32_t host_irq_get(void);
void host_irq_disable(void);
void host_irq_restore(uint32_t mask);
#define __get_PRIMASK() host_irq_get()
#define __disable_irq() host_irq_disable()
#define __set_PRIMASK(mask) host_irq_restore(mask)
#else
#define __get_PRIMASK() 0U
#define __disable_irq() ((void)0)
#define __set_PRIMASK(mask) ((void)(mask))
#endif
#define sys_verify(x) do { if (!(x)) goto error; } while (0)
#if CONFIG_DEBUG == 1
#define sys_assert(x) assert(x)
#else
#define sys_assert(x) ((void)0)
#endif
#ifdef HOST_STARTUP_ALLOC
void *host_malloc(size_t size);
void host_free(void *ptr);
#define sys_malloc host_malloc
#define sys_free host_free
#else
#define sys_malloc malloc
#define sys_free free
#endif
#define DECLARE_CMD(name) const cmd_t name
extern char sys_line[256];
uint32_t time_now_ms(void);
#endif