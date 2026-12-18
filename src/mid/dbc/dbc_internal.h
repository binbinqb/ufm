#ifndef ULP_DBC_INTERNAL_H
#define ULP_DBC_INTERNAL_H

#include "dbc_comm.h"

/* Only the engine owns the timeout counters. */
static inline void DbcComm_ResetRxTimeout(DbcComm_RxMsgType *slot)
{
    slot->hasValid = false;
    slot->timeoutCnt = 0;
    slot->isTimeout = false;
}

#endif
