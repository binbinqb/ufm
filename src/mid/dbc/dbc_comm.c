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
#include <stddef.h>

bool DbcComm_Init(DbcComm *obj, DbcComm_TrySendCanMsgType send)
{
    if (!obj)
    {
        return false;
    }

    obj->initialized = false;
    obj->send = NULL;
    obj->tx.enabled = false;
    obj->rx.enabled = false;

    if ((unsigned)obj->node >= DBCCOMM_NODE_NUM)
    {
        return false;
    }

    /* 纯接收通道不需要发送接口。 */
    if (obj->tx.messageCount > 0)
    {
        if (!obj->tx.config || !obj->tx.messages || !send)
        {
            return false;
        }
    }
    if (obj->rx.messageCount > 0 && (!obj->rx.config || !obj->rx.messages))
    {
        return false;
    }

    for (uint16_t i = 0; i < obj->tx.messageCount; ++i)
    {
        DbcComm_TxMsgType *slot = &obj->tx.messages[i];
        const DbcComm_TxMsgInfoType *info = &obj->tx.config[i];
        if (!info->tryPack)
        {
            return false;
        }
        slot->phaseMs = 0;
        slot->pending = false;
        slot->retryMs = 0;
    }

    for (uint16_t i = 0; i < obj->rx.messageCount; ++i)
    {
        DbcComm_RxMsgType *slot = &obj->rx.messages[i];
        const DbcComm_RxMsgInfoType *info = &obj->rx.config[i];
        if (!info->tryUnpack)
        {
            return false;
        }
        DbcComm_ResetRxState(slot, false);
    }

    obj->tx.packErrors = 0;
    obj->send = send;
    obj->initialized = true;
    return true;
}

void DbcComm_Run(DbcComm *obj)
{
    DbcComm_RunTx(obj, 1u);
    DbcComm_RunRx(obj, 1u);
}
