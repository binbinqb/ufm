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

void DbcComm_Init(DbcCommType *obj, const DbcComm_ParamsType *pParams)
{
    uint8_t node = 0;
    for(node = 0; node < DBCCOMM_NODE_NUM; ++node)
    {
        obj->enableNodeTx[node] = false;
        obj->enableNodeRx[node] = false;
    }

    obj->packErrors = 0;
    obj->sendCanMsg = pParams->sendCanMsg;
    obj->trySendCanMsg = 0;

    uint16_t i = 0;
    /* Process send message */
    for(i = 0; i < obj->txMsgNum; ++i)
    {
        obj->txMsgArray[i].periodCntMax = (uint32_t)(pParams->runFreq_kHz * obj->txMsgArray[i].pInfo->period_ms);
        obj->txMsgArray[i].pending = false;
        obj->txMsgArray[i].retryTicks = 0u;
        obj->txMsgArray[i].periodCnt    = i; /* Stagger the start timing */
    }

    /* Process received message */
    for(i = 0; i < obj->rxMsgNum; ++i)
    {
        obj->rxMsgArray[i].timeoutCntMax = (uint32_t)(pParams->runFreq_kHz * obj->rxMsgArray[i].pInfo->timeout_ms);
        DbcComm_ResetRxTimeout(&obj->rxMsgArray[i]);
    }
}

void DbcComm_Run(DbcCommType *obj)
{
    DbcComm_RunTx(obj, 1u);
    DbcComm_RunRx(obj, 1u);
}
