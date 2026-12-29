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

enum
{
    TX_BUSY_RETRY_MS = 10u,
    TX_OFFLINE_RETRY_MS = 50u
};

/* 主动发送和周期发送都走这里。每次重试都重新打包，避免发出旧数据。 */
static DbcComm_TxResult send_frame(DbcComm *obj, const DbcComm_TxMsgInfoType *info,
                                   bool latest_only)
{
    if (!obj->send)
    {
        return DBC_TX_INVALID;
    }

    DbcComm_CanMsgType msg = {0};
    if (!info->tryPack || !info->tryPack(obj, &msg))
    {
        ++obj->tx.packErrors;
        return DBC_TX_INVALID;
    }

    if (msg.id != info->id || msg.dlc > sizeof(msg.data))
    {
        ++obj->tx.packErrors;
        return DBC_TX_INVALID;
    }

    return obj->send(obj->node, &msg, latest_only);
}

/* Zero is reserved for "use the configured period", never "disable TX". */
static uint32_t active_period(const DbcComm *obj, uint16_t index)
{
    const uint16_t override = obj->tx.messages[index].periodOverrideMs;
    if (override != 0u)
        return override;
    return obj->tx.config[index].period_ms;
}

static bool periodic_slot(const DbcComm *obj, uint16_t index)
{
    if (!obj || !obj->initialized || index >= obj->tx.messageCount)
        return false;
    return obj->tx.config[index].period_ms != 0u;
}

bool DbcComm_RequestLatest(DbcComm *obj, uint16_t index)
{
    if (!periodic_slot(obj, index) || !obj->tx.enabled)
        return false;

    /* Multiple requests share the same pending bit as a periodic deadline. */
    obj->tx.messages[index].pending = true;
    return true;
}

bool DbcComm_SetPeriod(DbcComm *obj, uint16_t index, uint16_t periodMs)
{
    if (!periodic_slot(obj, index) || periodMs == 0u)
        return false;
    if (active_period(obj, index) == periodMs)
        return true;

    DbcComm_TxMsgType *slot = &obj->tx.messages[index];
    slot->periodOverrideMs = periodMs;
    slot->phaseMs = 0;
    return true;
}

bool DbcComm_SendByIndex(DbcComm *obj, uint16_t index)
{
    if (!obj || !obj->initialized || index >= obj->tx.messageCount)
    {
        return false;
    }

    DbcComm_TxMsgType *slot = &obj->tx.messages[index];
    if (!obj->tx.enabled)
    {
        return false;
    }

    if (send_frame(obj, &obj->tx.config[index], false) != DBC_TX_ACCEPTED)
    {
        return false;
    }

    /* 同一条报文刚发过，之前挂起的周期发送不用再重试。 */
    slot->pending = false;
    slot->retryMs = 0;
    return true;
}

/* 先算离下次发送还剩多久，避免直接相加时计数溢出。 */
static void advance_period(DbcComm_TxMsgType *slot, uint32_t periodMs,
                           uint32_t elapsedMs)
{
    const uint32_t remaining = periodMs - slot->phaseMs;
    if (elapsedMs < remaining)
    {
        slot->phaseMs += elapsedMs;
        return;
    }

    /* 例如周期为 20 ms，跨过 43 ms 只发一次，并保留 3 ms 的相位。 */
    slot->phaseMs = elapsedMs - remaining;
    if (slot->phaseMs >= periodMs)
    {
        slot->phaseMs %= periodMs;
    }
    slot->pending = true;
}

void DbcComm_RunTx(DbcComm *obj, uint32_t elapsedMs)
{
    if (!obj || !obj->initialized || !obj->tx.enabled || elapsedMs == 0)
    {
        return;
    }

    for (uint16_t i = 0; i < obj->tx.messageCount; ++i)
    {
        DbcComm_TxMsgType *slot = &obj->tx.messages[i];
        const uint32_t periodMs = active_period(obj, i);
        if (periodMs == 0)
        {
            continue;
        }

        advance_period(slot, periodMs, elapsedMs);
        if (!slot->pending)
        {
            continue;
        }

        /* 等待重试期间仍推进周期计时。 */
        if (elapsedMs < slot->retryMs)
        {
            slot->retryMs -= (uint8_t)elapsedMs;
            continue;
        }

        const DbcComm_TxResult result = send_frame(obj, &obj->tx.config[i], true);
        switch (result)
        {
        case DBC_TX_BUSY:
            slot->retryMs = TX_BUSY_RETRY_MS;
            break;
        case DBC_TX_OFFLINE:
            slot->retryMs = TX_OFFLINE_RETRY_MS;
            break;
        default:  /* 已经入队，或报文本身有错，都不用重试。 */
            slot->pending = false;
            slot->retryMs = 0;
            break;
        }
    }
}

void DbcComm_EnableTx(DbcComm *obj, bool enable)
{
    if (!obj || !obj->initialized || obj->tx.enabled == enable)
    {
        return;
    }

    for (uint16_t i = 0; i < obj->tx.messageCount; ++i)
    {
        DbcComm_TxMsgType *slot = &obj->tx.messages[i];
        const uint32_t periodMs = active_period(obj, i);
        if (periodMs == 0)
        {
            continue;
        }

        /* 使能时把相位放到周期结束前 1 ms。 */
        if (enable)
        {
            slot->phaseMs = periodMs - 1u;
        }
        else
        {
            slot->phaseMs = 0;
        }
        slot->pending = false;
        slot->retryMs = 0;
    }
    obj->tx.enabled = enable;
}
