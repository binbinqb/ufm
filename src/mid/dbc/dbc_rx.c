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

bool DbcComm_TryReceive(DbcCommType *obj, DbcComm_CanNodeType node,
                        const DbcComm_CanMsgType *pMsg)
{
    return DbcComm_TryReceiveAged(obj, node, pMsg, 0u);
}

bool DbcComm_TryReceiveAged(DbcCommType *obj, DbcComm_CanNodeType node,
                            const DbcComm_CanMsgType *pMsg, uint32_t age)
{
    return DbcComm_TryReceiveTimed(obj, node, pMsg, age, 0u);
}

bool DbcComm_TryReceiveTimed(DbcCommType *obj, DbcComm_CanNodeType node,
                             const DbcComm_CanMsgType *pMsg, uint32_t age,
                             uint32_t received_ms)
{
    if(!obj || !pMsg || (unsigned)node >= DBCCOMM_NODE_NUM ||
       !obj->enableNodeRx[node] || pMsg->remote || !obj->rxMsgArray)
    {
        return false;
    }

    for(uint16_t i = 0; i < obj->rxMsgNum; ++i)
    {
        DbcComm_RxMsgType *slot = &obj->rxMsgArray[i];
        const DbcComm_RxMsgInfoType *info = slot->pInfo;
        if(!info || info->node != node || info->id != pMsg->id)
        {
            continue;
        }

        if (!info->unpackMsg && info->extended != pMsg->extended)
        {
            continue;
        }
        if (slot->timeoutCntMax && age >= slot->timeoutCntMax)
        {
            return false;
        }

        /* Keep the callback order expected by existing void decoders. */
        if(info->unpackMsg)
        {
            if(pMsg->length > sizeof(pMsg->data))
            {
                return false;
            }
            slot->timeoutCnt = slot->timeoutCntMax ? (uint16_t)age : 0u;
            slot->isTimeout = false;
            info->unpackMsg(obj, pMsg);
            return true;
        }

        if(!info->tryUnpack || pMsg->length > sizeof(pMsg->data) ||
           !info->tryUnpack(obj, pMsg))
        {
            return false;
        }
        slot->timeoutCnt = slot->timeoutCntMax ? (uint16_t)age : 0u;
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

void DbcComm_ReceiveCanMsg(DbcCommType *obj, DbcComm_CanNodeType node,
                           const DbcComm_CanMsgType *pMsg)
{
    (void)DbcComm_TryReceive(obj, node, pMsg);
}

void DbcComm_EnableRx(DbcCommType *obj, DbcComm_CanNodeType node, bool enable)
{
    if(!obj || (unsigned)node >= DBCCOMM_NODE_NUM)
    {
        return;
    }
    if(obj->enableNodeRx[node] != enable)
    {
        /* Change the enable status */
        uint16_t i = 0;
        for(i = 0; i < obj->rxMsgNum; ++i)
        {
            DbcComm_RxMsgType *slot = &obj->rxMsgArray[i];
            if (slot->pInfo->node == node)
            {
                if (!enable && slot->hasValid && slot->pInfo->onInvalidated)
                {
                    slot->pInfo->onInvalidated();
                }
                DbcComm_ResetRxTimeout(slot);
            }
        }
        obj->enableNodeRx[node] = enable;
    }
}

void DbcComm_RunRx(DbcCommType *obj, uint32_t elapsed)
{
    for (uint16_t i = 0; i < obj->rxMsgNum; ++i)
    {
        DbcComm_RxMsgType *slot = &obj->rxMsgArray[i];
        if (!obj->enableNodeRx[slot->pInfo->node] || slot->isTimeout || !slot->timeoutCntMax)
        {
            continue;
        }

        if (elapsed < (uint32_t)(slot->timeoutCntMax - slot->timeoutCnt))
        {
            slot->timeoutCnt += (uint16_t)elapsed;
        }
        else
        {
            slot->timeoutCnt = 0;
            slot->isTimeout = true;
            if (slot->hasValid && slot->pInfo->onInvalidated)
            {
                slot->pInfo->onInvalidated();
            }
            slot->hasValid = false;
        }
    }
}
