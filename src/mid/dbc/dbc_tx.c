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

bool DbcComm_SendByIndex(DbcCommType *obj, uint16_t index)
{
    DbcComm_CanMsgType msg = CAN_MSG_DEFAULT;

    if (!obj || !obj->txMsgArray || index >= obj->txMsgNum || !obj->sendCanMsg)
    {
        return false;
    }

    const DbcComm_TxMsgInfoType *info = obj->txMsgArray[index].pInfo;
    if (!info || (unsigned)info->node >= DBCCOMM_NODE_NUM || !obj->enableNodeTx[info->node])
    {
        return false;
    }

    if (info->packMsg)
    {
        /* Legacy packers cannot report an encoding error. */
        info->packMsg(obj, &msg);
    }
    else if (!info->tryPack || !info->tryPack(obj, &msg))
    {
        ++obj->packErrors;
        return false;
    }

    if (msg.length > sizeof(msg.data))
    {
        ++obj->packErrors;
        return false;
    }

    obj->sendCanMsg(info->node, &msg);
    return true;
}

void DbcComm_RunTx(DbcCommType *obj, uint32_t elapsed)
{
    if (!elapsed)
    {
        return;
    }

    for (uint16_t i = 0; i < obj->txMsgNum; ++i)
    {
        DbcComm_TxMsgType *slot = &obj->txMsgArray[i];
        if (!obj->enableNodeTx[slot->pInfo->node] || !slot->periodCntMax)
        {
            continue;
        }

        /* Enable requests the first transmission on the next tick. */
        uint32_t remaining = 1u;
        if (slot->periodCnt < slot->periodCntMax)
        {
            remaining = slot->periodCntMax - slot->periodCnt;
        }
        if (elapsed < remaining)
        {
            slot->periodCnt += elapsed;
        }
        else
        {
            /* Skip missed periods, preserve phase and send only the latest sample. */
            slot->periodCnt = (elapsed - remaining) % slot->periodCntMax;
            (void)DbcComm_SendByIndex(obj, i);
        }
    }
}

void DbcComm_EnableTx(DbcCommType *obj, DbcComm_CanNodeType node, bool enable)
{
    if(!obj || (unsigned)node >= DBCCOMM_NODE_NUM)
    {
        return;
    }
    if(obj->enableNodeTx[node] != enable)
    {
        /* Change the enable status */
        uint16_t i = 0;
        for(i = 0; i < obj->txMsgNum; ++i)
        {
            if(obj->txMsgArray[i].pInfo->node == node)
            {
                if(obj->txMsgArray[i].periodCntMax > 0)
                {
                    obj->txMsgArray[i].periodCnt = obj->txMsgArray[i].periodCntMax;
                }
            }
        }
        obj->enableNodeTx[node] = enable;
    }
}
