#ifndef ULP_DBC_INTERNAL_H
#define ULP_DBC_INTERNAL_H

#include "dbc_comm.h"

/* 初始化只重置状态。运行期间的失效通知由接收模块负责。 */
static inline void DbcComm_ResetRxState(DbcComm_RxMsgType *slot, bool timedOut)
{
    slot->elapsedMs = 0;
    slot->isTimeout = timedOut;
    slot->hasValid = false;
}

#endif
