/*
 * Copyright (c) 2022, Shenzhen CVA Innovation CO.,LTD
 * All rights reserved.
 *
 * Shenzhen CVA Innovation CO.,LTD (CVA chip) is supplying this file for use
 * exclusively with CVA's microcontroller products. This file can be freely
 * distributed within development tools that are supporting such microcontroller
 * products.
 *
 * THIS SOFTWARE IS PROVIDED "AS IS".  NO WARRANTIES, WHETHER EXPRESS, IMPLIED
 * OR STATUTORY, INCLUDING, BUT NOT LIMITED TO, IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE APPLY TO THIS SOFTWARE.
 * CVA SHALL NOT, IN ANY CIRCUMSTANCES, BE LIABLE FOR SPECIAL, INCIDENTAL,
 * OR CONSEQUENTIAL DAMAGES, FOR ANY REASON WHATSOEVER.
 */

/*******************************************************************************
 * the includes
 ******************************************************************************/

#include "dbc_internal.h"

bool DbcComm_TryReceive(DbcComm *obj,
                        const DbcComm_CanMsgType *pMsg)
{
    return DbcComm_TryReceiveTimed(obj, pMsg, 0u, 0u);
}

bool DbcComm_TryReceiveAged(DbcComm *obj,
                            const DbcComm_CanMsgType *pMsg, uint32_t ageMs)
{
    return DbcComm_TryReceiveTimed(obj, pMsg, ageMs, 0u);
}

bool DbcComm_TryReceiveTimed(DbcComm *obj,
                             const DbcComm_CanMsgType *pMsg, uint32_t ageMs,
                             uint32_t received_ms)
{
    if (!obj || !obj->initialized || !obj->rx.enabled)
    {
        return false;
    }
    if (!pMsg || pMsg->rtr || pMsg->dlc > sizeof(pMsg->data))
    {
        return false;
    }

    for (uint16_t i = 0; i < obj->rx.messageCount; ++i)
    {
        DbcComm_RxMsgType *slot = &obj->rx.messages[i];
        const DbcComm_RxMsgInfoType *info = &obj->rx.config[i];
        if (info->id != pMsg->id ||
            info->extended != pMsg->ide)
        {
            continue;
        }
        if (info->timeout_ms > 0 && ageMs >= info->timeout_ms)
        {
            return false;
        }

        if (!info->tryUnpack || !info->tryUnpack(obj, pMsg))
        {
            return false;
        }

        /* 排队用掉的时间也算在超时内。 */
        if (info->timeout_ms > 0)
        {
            slot->elapsedMs = ageMs;
        }
        slot->isTimeout = false;
        slot->hasValid = true;
        if (info->onAccepted)
        {
            info->onAccepted(received_ms);
        }
        return true;
    }
    return false;
}

/* 先提交状态，再通知上层。只有有效到无效的转换才触发一次回调。 */
static void invalidate_rx(DbcComm_RxMsgType *slot,
                          const DbcComm_RxMsgInfoType *info, bool timedOut)
{
    const bool wasValid = slot->hasValid;
    DbcComm_ResetRxState(slot, timedOut);
    if (wasValid && info->onInvalidated)
    {
        info->onInvalidated();
    }
}

void DbcComm_EnableRx(DbcComm *obj, bool enable)
{
    if (!obj || !obj->initialized || obj->rx.enabled == enable)
    {
        return;
    }

    obj->rx.enabled = enable;
    for (uint16_t i = 0; i < obj->rx.messageCount; ++i)
    {
        DbcComm_RxMsgType *slot = &obj->rx.messages[i];
        invalidate_rx(slot, &obj->rx.config[i], false);
    }
}

void DbcComm_RunRx(DbcComm *obj, uint32_t elapsedMs)
{
    if (!obj || !obj->initialized || !obj->rx.enabled || elapsedMs == 0)
    {
        return;
    }

    for (uint16_t i = 0; i < obj->rx.messageCount; ++i)
    {
        DbcComm_RxMsgType *slot = &obj->rx.messages[i];
        const uint32_t timeoutMs = obj->rx.config[i].timeout_ms;
        if (slot->isTimeout || timeoutMs == 0)
        {
            continue;
        }

        /* 先比较剩余时间，避免累计时间加上本次间隔后溢出。 */
        const uint32_t remaining = timeoutMs - slot->elapsedMs;
        if (elapsedMs < remaining)
        {
            slot->elapsedMs += elapsedMs;
            continue;
        }

        invalidate_rx(slot, &obj->rx.config[i], true);
    }
}
