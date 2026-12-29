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

#ifndef ULP_DBC_COMM_H
#define ULP_DBC_COMM_H

#include <stdbool.h>
#include <stdint.h>
#include "ulp/can_frame.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef can_frame_t DbcComm_CanMsgType;

/* 每路 CAN 有自己的编号，发送时交给底层选择通道。 */
typedef enum
{
    DBCCOMM_NODE_0 = 0,
    DBCCOMM_NODE_1,
    DBCCOMM_NODE_2,
    DBCCOMM_NODE_3,
    DBCCOMM_NODE_4,
    DBCCOMM_NODE_5,
    DBCCOMM_NODE_6,
    DBCCOMM_NODE_7,
    DBCCOMM_NODE_8,

    DBCCOMM_NODE_NUM
} DbcComm_CanNodeType;

typedef struct DbcComm DbcComm;

/* 每条发送报文的只读配置。tryPack 负责填写完整帧，失败时不提交。 */
typedef struct _DbcComm_TxMsgInfoType_
{
    uint32_t id;
    uint32_t period_ms;   /* 0 表示仅主动发送 */
    bool (*tryPack)(DbcComm *obj, DbcComm_CanMsgType *msg);
} DbcComm_TxMsgInfoType;

/* 每条接收报文的只读配置。仅在 tryUnpack 成功后刷新计时并通知上层。 */
typedef struct _DbcComm_RxMsgInfoType_
{
    uint32_t id;
    uint32_t timeout_ms;  /* 0 表示关闭超时检测 */
    bool (*tryUnpack)(DbcComm *obj, const DbcComm_CanMsgType *msg);
    bool extended;     /* 匹配 IDE */
    void (*onAccepted)(uint32_t received_ms);
    void (*onInvalidated)(void);
} DbcComm_RxMsgInfoType;

/* 保存一条发送报文在程序运行过程中的状态，计时单位为毫秒。 */
typedef struct _DbcComm_TxMsgType_
{
    uint32_t phaseMs;     /* 本周期已经走过的毫秒数 */
    bool pending;           /* 是否还有一帧周期报文等着发 */
    uint8_t retryMs;     /* 再等多少毫秒才能重试 */
    uint16_t periodOverrideMs; /**< Zero selects the descriptor period; valid until Init. */
} DbcComm_TxMsgType;

/* 刚使能时还没收到有效帧，也没超时，两个标志都为 false。 */
typedef struct _DbcComm_RxMsgType_
{
    uint32_t elapsedMs;    /* 包含报文在接收队列中等待的时间 */
    bool hasValid;     /* 上次收到的数据还能用 */
    bool isTimeout;    /* 已经等到超时 */
} DbcComm_RxMsgType;

typedef enum
{
    DBC_TX_ACCEPTED = 0,
    DBC_TX_BUSY,
    DBC_TX_OFFLINE,
    DBC_TX_INVALID
} DbcComm_TxResult;

/* 仅周期发送允许更新队列中的旧值。msg 指向临时帧，异步发送须在返回前复制。 */
typedef DbcComm_TxResult (*DbcComm_TrySendCanMsgType)(
    DbcComm_CanNodeType node, const DbcComm_CanMsgType *msg, bool latest_only);

typedef struct
{
    const DbcComm_TxMsgInfoType *config;
    DbcComm_TxMsgType *messages;  /* 和 config 使用相同下标。 */
    uint16_t messageCount;
    bool enabled;
    uint32_t packErrors;
} DbcTx;

typedef struct
{
    const DbcComm_RxMsgInfoType *config;
    DbcComm_RxMsgType *messages;  /* 和 config 使用相同下标。 */
    uint16_t messageCount;
    bool enabled;
} DbcRx;

/* 一路 CAN 一个对象。通道号只存一次，收发各管自己的报文和开关。 */
struct DbcComm
{
    DbcComm_CanNodeType node;
    bool initialized;
    DbcComm_TrySendCanMsgType send;
    DbcTx tx;
    DbcRx rx;
};

/** 调用前绑定等长的配置表和状态表，运行中保持绑定不变。
 * 成功返回 true，收发仍关闭。有发送报文时必须提供发送接口。
 * 配置错误返回 false，阻止收发；可在前台重新初始化。
 * 周期和超时均为整数毫秒，0 分别表示不周期发送、不检测超时。 */
bool DbcComm_Init(DbcComm *obj, DbcComm_TrySendCanMsgType send);

/** 在同一前台任务中调用，每次先发后收各推进 1 ms。分开调度时不要再调用它。 */
void DbcComm_Run(DbcComm *obj);

/** 发送索引是 tx.messages 的下标。返回 true 表示下层已接受，硬件确认另行处理。 */
bool DbcComm_SendByIndex(DbcComm *obj, uint16_t index);

/** 开启发送后，周期报文在下一毫秒 首次发送。 */
void DbcComm_EnableTx(DbcComm *obj, bool enable);

/** 推进 elapsedMs 毫秒，错过多个周期也只发最新一帧。 */
void DbcComm_RunTx(DbcComm *obj, uint32_t elapsedMs);

/** 关闭接收时让本通道的有效数据失效。 */
void DbcComm_EnableRx(DbcComm *obj, bool enable);

/** 先推进 elapsedMs 毫秒的超时计时，再处理队列中的帧。 */
void DbcComm_RunRx(DbcComm *obj, uint32_t elapsedMs);

/** 立即处理刚收到的帧。只有解包成功才返回 true 并刷新计时。 */
bool DbcComm_TryReceive(DbcComm *obj,
                        const DbcComm_CanMsgType *msg);

/** ageMs 是报文在队列中等了多少毫秒，过期的帧直接丢弃。 */
bool DbcComm_TryReceiveAged(DbcComm *obj,
                            const DbcComm_CanMsgType *msg, uint32_t ageMs);

/** 同时提供帧龄和接收时间戳。onAccepted 收到的是 received_ms，前两个入口传 0。 */
bool DbcComm_TryReceiveTimed(DbcComm *obj,
                             const DbcComm_CanMsgType *msg, uint32_t ageMs,
                             uint32_t received_ms);

#ifdef __cplusplus
}
#endif /* extern "C" */

#endif /* ULP_DBC_COMM_H */
