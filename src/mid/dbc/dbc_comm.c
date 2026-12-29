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
/*
DbcComm 夹在 CanIf 和生成绑定之间，只管「报文什么时候收/发、什么时候失效」
—— 对外 API ——

DbcComm_Init(obj,send)      → 校验 node/配置表/回调 → 清 tx/rx 状态与开关 → initialized=true
DbcComm_Run(obj)            → RunTx(obj,1) → RunRx(obj,1)    兼容入口，与拆分调度二选一
DbcComm_SendByIndex(obj,i)  → send_frame(false) → 成功则清 pending/retry    主动发送
DbcComm_EnableTx(obj,en)    → 逐条设 phaseMs=period-1 / 0 → 清 pending/retry
DbcComm_RunTx(obj,elapsed)  → advance_period → 重试等待 → send_frame(true) → 结果分支
DbcComm_EnableRx(obj,en)    → 逐条 invalidate_rx(false)    关闭时让有效数据失效
DbcComm_RunRx(obj,elapsed)  → 逐条 remaining 比较 → 超时则 invalidate_rx(true)
DbcComm_TryReceive(obj,msg) → TryReceiveTimed(obj,msg,0,0)
DbcComm_TryReceiveAged(obj,msg,age) → TryReceiveTimed(obj,msg,age,0)
DbcComm_TryReceiveTimed(obj,msg,age,ts) → 四道门 → tryUnpack → 更新状态 → onAccepted(ts)

—— 内部支撑 ——

send_frame(obj,info,latest) ← SendByIndex / RunTx → tryPack → obj->send(node,msg,latest)
advance_period(slot,period,elapsed) ← RunTx   相位推进，到点置 pending
invalidate_rx(slot,info,timedOut) ← EnableRx / RunRx → ResetRxState → onInvalidated（仅有效→无效）
DbcComm_ResetRxState(slot,timedOut) ← Init / invalidate_rx   清 elapsedMs、valid，设 isTimeout

产品 comm_init   → dbc_bind_init(dbc_send) → 各实例 DbcComm_Init
产品 comm_rx_run → dbc_bind_rx_elapsed → DbcComm_RunRx；canif_rx_run → DbcComm_TryReceiveTimed
产品 comm_tx_run → dbc_bind_tx_elapsed → DbcComm_RunTx
生成绑定 send_frame → tryPack → cantools pack → obj->send → dbc_send → CanIf


*/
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
        slot->periodOverrideMs = 0;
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
