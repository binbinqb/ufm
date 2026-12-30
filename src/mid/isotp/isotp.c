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

/**
 * @file    isotp.c
 * @brief   Segment and reassemble fixed-ID Classic CAN payloads.
 * @author  binbina <qingbinjia@qq.com> (UFM adaptation; original CVA notice retained)
 * @note    TP1 revision, 2026-12-24. One foreground; no dynamic allocation.
 */
/*
 * Send -> SendWithId -> SF or FF -> WAIT_FC (INPROGRESS, BS=0)
 *   -> physical CTS -> Poll -> CF -> WAIT_FC / submitted IDLE.
 * HandleIncomingCanMsg -> SF / FF -> FC submit -> CF reassembly -> FULL
 *   -> Receive (enough capacity) -> IDLE. Abort drops software state.
 * FULL survives invalid inputs; FC continues to serve independent TX.
 * Deadline and STmin observations use the processing/submission clock.
 */

/*******************************************************************************
 * the includes
 ******************************************************************************/

#include <stdint.h>
#include <stddef.h>
#include "isotp.h"

/*******************************************************************************
 * the defines
 ******************************************************************************/

/*! \brief Protocol Control Information (PCI) types, for identifying each frame of an ISO-TP message.
 */
#define ISOTP_PCI_TYPE_SINGLE_FRAME        (0x0)
#define ISOTP_PCI_TYPE_FIRST_FRAME         (0x1)
#define ISOTP_PCI_TYPE_CONSECUTIVE_FRAME   (0x2)
#define ISOTP_PCI_TYPE_FLOW_CONTROL_FRAME  (0x3)

/*! \brief Protocol Control Information (PCI) flow control identifiers.
 */
#define ISOTP_PCI_FLOW_STATUS_CONTINUE     (0x0)
#define ISOTP_PCI_FLOW_STATUS_WAIT         (0x1)
#define ISOTP_PCI_FLOW_STATUS_OVERFLOW     (0x2)

/* invalid bs */
#define ISOTP_INVALID_BS                   0xFFFF
#define ISOTP_MAX_PAYLOAD_SIZE             (4095U) /**< Classic 12-bit FF_DL maximum. */
#define ISOTP_MAX_STANDARD_ID              (0x7FFU) /**< Fixed standard CAN addressing. */

/*! \brief Network layer result code
 */
#define ISOTP_PROTOCOL_RESULT_OK           (0)
#define ISOTP_PROTOCOL_RESULT_TIMEOUT_A    (-1)
#define ISOTP_PROTOCOL_RESULT_TIMEOUT_BS   (-2)
#define ISOTP_PROTOCOL_RESULT_TIMEOUT_CR   (-3)
#define ISOTP_PROTOCOL_RESULT_WRONG_SN     (-4)
#define ISOTP_PROTOCOL_RESULT_INVALID_FS   (-5)
#define ISOTP_PROTOCOL_RESULT_UNEXP_PDU    (-6)
#define ISOTP_PROTOCOL_RESULT_WFT_OVRN     (-7)
#define ISOTP_PROTOCOL_RESULT_BUFFER_OVFLW (-8)
#define ISOTP_PROTOCOL_RESULT_ERROR        (-9)

/*! \brief Return logic true if 'a' is after 'b'
 */
#define IsoTp_TimeAfter(a, b)              ((int64_t)((int64_t)(b) - (int64_t)(a)) < 0)

#define IsoTp_SetPciType(byte, type)       (byte[0] = (0xFF & ((((uint8_t)type) << 4) | 0x0f)))
#define IsoTp_GetPciType(byte)             ((uint8_t)(byte[0] >> 4))

/*! \brief single frame
 *         +-------------------------+-----+
 *         | byte #0                 | ... |
 *         +-------------------------+-----+
 *         | nibble #0   | nibble #1 | ... |
 *         +-------------+-----------+ ... +
 *         | PCIType = 0 | SF_DL     | ... |
 *         +-------------+-----------+-----+
 */
#define IsoTp_SetSFDataLen(byte, len)      (byte[0] &= (((uint8_t)len) | 0xf0))
#define IsoTp_GetSFDataLen(byte)           (byte[0] & 0x0f)

/*! \brief first frame
 *         +-------------------------+-----------------------+-----+
 *         | byte #0                 | byte #1               | ... |
 *         +-------------------------+-----------+-----------+-----+
 *         | nibble #0   | nibble #1 | nibble #2 | nibble #3 | ... |
 *         +-------------+-----------+-----------+-----------+-----+
 *         | PCIType = 1 | FF_DL                             | ... |
 *         +-------------+-----------+-----------------------+-----+
 */
#define IsoTp_SetFFDataLen(byte, len)   \
    do                                  \
    {                                   \
        byte[0] &= ((len >> 8) | 0xf0); \
        byte[1] = (len & 0xff);         \
    } while(0)
#define IsoTp_GetFFDataLen(byte)       (((((uint16_t)byte[0]) & 0x0f) << 8) + byte[1])

/*! \brief consecutive frame
 *         +-------------------------+-----+
 *         | byte #0                 | ... |
 *         +-------------------------+-----+
 *         | nibble #0   | nibble #1 | ... |
 *         +-------------+-----------+ ... +
 *         | PCIType = 2 | SN        | ... |
 *         +-------------+-----------+-----+
 */
#define IsoTp_SetCFSn(byte, sn)        (byte[0] &= (((uint8_t)sn) | 0xf0))
#define IsoTp_GetCFSn(byte)            (byte[0] & 0x0f)

/*! \brief flow control frame
 *         +-------------------------+-----------------------+-----------------------+-----+
 *         | byte #0                 | byte #1               | byte #2               | ... |
 *         +-------------------------+-----------+-----------+-----------+-----------+-----+
 *         | nibble #0   | nibble #1 | nibble #2 | nibble #3 | nibble #4 | nibble #5 | ... |
 *         +-------------+-----------+-----------+-----------+-----------+-----------+-----+
 *         | PCIType = 3 | FS        | BS                    | STmin                 | ... |
 *         +-------------+-----------+-----------------------+-----------------------+-----+
 */
#define IsoTp_SetFCFlowState(byte, fs) (byte[0] &= (((uint8_t)fs) | 0xf0))
#define IsoTp_GetFCFlowState(byte)     (byte[0] & 0x0f)
#define IsoTp_SetFCBlockSize(byte, bs) (byte[1] = bs)
#define IsoTp_GetFCBlockSize(byte)     (byte[1])
#define IsoTp_SetFCStmin(byte, STmin)  (byte[2] = STmin)
#define IsoTp_GetFCStmin(byte)         (byte[2])

/*******************************************************************************
 * the typedefs
 ******************************************************************************/

/*! \brief ISOTP sender status
 */
typedef enum
{
    ISOTP_SEND_STATUS_IDLE,
    ISOTP_SEND_STATUS_INPROGRESS,
    ISOTP_SEND_STATUS_ERROR,
} IsoTp_SendStatusType;

/*! \brief ISOTP receiver status
 */
typedef enum
{
    ISOTP_RECEIVE_STATUS_IDLE,
    ISOTP_RECEIVE_STATUS_INPROGRESS,
    ISOTP_RECEIVE_STATUS_FULL,
} IsoTp_ReceiveStatusType;

/*! \brief ISOTP message
 */
typedef struct _IsoTp_MsgType_
{
    uint8_t byte[8];
} IsoTp_MsgType;

/*******************************************************************************
 * the globals
 ******************************************************************************/

/*******************************************************************************
 * the functions
 ******************************************************************************/

/* Encode the locally advertised STmin in milliseconds. */
static uint8_t IsoTp_MsToStMin(uint8_t ms)
{
    uint8_t stMin;

    stMin = ms;
    if(stMin > 0x7F)
    {
        stMin = 0x7F;
    }

    return stMin;
}

/* Decode STmin conservatively for a millisecond submission clock. */
static uint8_t IsoTp_StMinToMs(uint8_t stMin)
{
    uint8_t ms;

    if(stMin >= 0xF1 && stMin <= 0xF9)
    {
        ms = 1; /* Actually it should be 0.1 - 0.9 ms */
    }
    else if(stMin <= 0x7F)
    {
        ms = stMin;
    }
    else
    {
        /* Reserved STmin encodings use the conservative Classic CAN limit. */
        ms = 0x7F;
    }

    return ms;
}

static int8_t IsoTp_SendFlowControl(IsoTpType *obj, uint8_t flow_status, uint8_t block_size, uint8_t st_min_ms)
{
    int8_t        ret;
    uint8_t       index = 0;
    IsoTp_MsgType msg;

    /* Setup message */
    IsoTp_SetPciType(msg.byte, ISOTP_PCI_TYPE_FLOW_CONTROL_FRAME);
    IsoTp_SetFCFlowState(msg.byte, flow_status);
    IsoTp_SetFCBlockSize(msg.byte, block_size);
    IsoTp_SetFCStmin(msg.byte, IsoTp_MsToStMin(st_min_ms));

    /* Send message */
    if(obj->framePadding)
    {
        /* All pad with 0 */
        for(index = 3; index < 8; ++index)
        {
            msg.byte[index] = 0;
        }
        ret = obj->sendCanMsg(obj->sendArbitrationId, msg.byte, 8);
    }
    else
    {
        ret = obj->sendCanMsg(obj->sendArbitrationId, msg.byte, 3);
    }

    return ret;
}

static int8_t IsoTp_SendSingleFrame(IsoTpType *obj)
{
    int8_t        ret;
    uint8_t       i     = 0;
    uint8_t       index = 0;
    IsoTp_MsgType msg;

    /* Setup message */
    IsoTp_SetPciType(msg.byte, ISOTP_PCI_TYPE_SINGLE_FRAME);
    IsoTp_SetSFDataLen(msg.byte, (uint8_t)obj->sendSize);
    for(index = 0; index < obj->sendSize; ++index)
    {
        msg.byte[index + 1] = obj->sendBuffer[index];
    }

    /* Send message */
    if(obj->framePadding)
    {
        /* All pad with 0 */
        for(i = 0; i < 7 - obj->sendSize; ++i)
        {
            msg.byte[i + obj->sendSize + 1] = 0;
        }
        ret = obj->sendCanMsg(obj->sendArbitrationId, msg.byte, 8);
    }
    else
    {
        ret = obj->sendCanMsg(obj->sendArbitrationId, msg.byte, obj->sendSize + 1);
    }

    return ret;
}

static int8_t IsoTp_SendFirstFrame(IsoTpType *obj)
{
    int8_t        ret;
    IsoTp_MsgType msg;

    /* Setup message */
    IsoTp_SetPciType(msg.byte, ISOTP_PCI_TYPE_FIRST_FRAME);
    IsoTp_SetFFDataLen(msg.byte, obj->sendSize);
    uint8_t index = 0;
    for(index = 0; index < 6; ++index) /* 6 data bytes for the first frame */
    {
        msg.byte[index + 2] = obj->sendBuffer[index];
    }

    /* Send message */
    ret = obj->sendCanMsg(obj->sendArbitrationId, msg.byte, 8);
    if(ISOTP_RET_OK == ret)
    {
        obj->sendOffset += 6; /* 6 data bytes for the first frame */
        obj->sendSN = 1;
    }

    return ret;
}

static int8_t IsoTp_SendConsecutiveFrame(IsoTpType *obj)
{
    int8_t        ret;
    IsoTp_MsgType msg;
    uint16_t      dataLength;
    uint8_t       index = 0;

    /* setup message  */
    IsoTp_SetPciType(msg.byte, ISOTP_PCI_TYPE_CONSECUTIVE_FRAME);
    IsoTp_SetCFSn(msg.byte, obj->sendSN);
    dataLength = obj->sendSize - obj->sendOffset;
    if(dataLength > 7) /* Max 7 data bytes for the consecutive frame */
    {
        dataLength = 7;
    }
    for(index = 0; index < dataLength; ++index)
    {
        msg.byte[index + 1] = obj->sendBuffer[obj->sendOffset + index];
    }

    /* Send message */
    if(obj->framePadding)
    {
        /* All pad with 0 */
        uint8_t i = 0;
        for(i = 0; i < 7 - dataLength; ++i)
        {
            msg.byte[i + 1 + dataLength] = 0;
        }
        ret = obj->sendCanMsg(obj->sendArbitrationId, msg.byte, 8);
    }
    else
    {
        ret = obj->sendCanMsg(obj->sendArbitrationId, msg.byte, dataLength + 1);
    }

    if(ISOTP_RET_OK == ret)
    {
        obj->sendOffset += dataLength;
        if(++(obj->sendSN) > 0x0F)
        {
            obj->sendSN = 0;
        }
    }

    return ret;
}

static int8_t IsoTp_ReceiveSingleFrame(IsoTpType *obj, const IsoTp_MsgType *pMsg, uint8_t len)
{
    uint8_t index = 0;

    /* Check data length */
    if((0 == IsoTp_GetSFDataLen(pMsg->byte))
       || (IsoTp_GetSFDataLen(pMsg->byte) > (len - 1)))
    {
        if(obj->debug != NULL)
        {
            obj->debug("Single-frame length too small or too large.");
        }
        return ISOTP_RET_LENGTH;
    }

    if(IsoTp_GetSFDataLen(pMsg->byte) > obj->receiveBufferSize)
    {
        return ISOTP_RET_OVERFLOW;
    }

    /* Copying data */
    obj->receiveSize = IsoTp_GetSFDataLen(pMsg->byte);
    for(index = 0; index < obj->receiveSize; ++index)
    {
        obj->receiveBuffer[index] = pMsg->byte[index + 1];
    }

    return ISOTP_RET_OK;
}

static int8_t IsoTp_ReceiveFirstFrame(IsoTpType *obj, const IsoTp_MsgType *pMsg, uint8_t len)
{
    uint16_t payloadLength;
    uint8_t  index = 0;

    if(8 != len)
    {
        if(obj->debug != NULL)
        {
            obj->debug("First frame should be 8 bytes in length.");
        }
        return ISOTP_RET_LENGTH;
    }

    /* Check data length */
    payloadLength = IsoTp_GetFFDataLen(pMsg->byte);

    /* Should not use multiple frame transmission */
    if(payloadLength <= 7)
    {
        if(obj->debug != NULL)
        {
            obj->debug("First frame should not use multiple frame transmission.");
        }
        return ISOTP_RET_LENGTH;
    }

    if(payloadLength > obj->receiveBufferSize)
    {
        if(obj->debug != NULL)
        {
            obj->debug("Multi-frame response too large for receiving buffer.");
        }
        return ISOTP_RET_OVERFLOW;
    }

    /* Copying data */
    obj->receiveSize = payloadLength;
    for(index = 0; index < 6; ++index) /* 6 data bytes for the first frame */
    {
        obj->receiveBuffer[index] = pMsg->byte[index + 2];
    }
    obj->receiveOffset = 6; /* 6 data bytes for the first frame */
    obj->receiveSN     = 1;

    return ISOTP_RET_OK;
}

static int8_t IsoTp_ReceiveConsecutiveFrame(IsoTpType *obj, const IsoTp_MsgType *pMsg, uint8_t len)
{
    uint16_t remaining_bytes;
    uint8_t  index = 0;

    /* Check SN */
    if(obj->receiveSN != IsoTp_GetCFSn(pMsg->byte))
    {
        return ISOTP_RET_WRONG_SN;
    }

    /* Check data length */
    remaining_bytes = obj->receiveSize - obj->receiveOffset;
    if(remaining_bytes > 7) /* Max 7 data bytes for the consecutive frame */
    {
        remaining_bytes = 7;
    }
    if(remaining_bytes > len - 1)
    {
        if(obj->debug != NULL)
        {
            obj->debug("Consecutive frame too short.");
        }
        return ISOTP_RET_LENGTH;
    }

    /* Copying data */
    for(index = 0; index < remaining_bytes; ++index)
    {
        obj->receiveBuffer[index + obj->receiveOffset] = pMsg->byte[index + 1];
    }

    obj->receiveOffset += remaining_bytes;
    if(++(obj->receiveSN) > 0x0F)
    {
        obj->receiveSN = 0;
    }

    return ISOTP_RET_OK;
}

static int8_t IsoTp_ReceiveFlowControlFrame(IsoTpType *obj, const IsoTp_MsgType *pMsg, uint8_t len)
{
    (void)pMsg;
    /* Check message length */
    if(len < 3)
    {
        if(obj->debug != NULL)
        {
            obj->debug("Flow control frame too short.");
        }
        return ISOTP_RET_LENGTH;
    }

    return ISOTP_RET_OK;
}

int8_t IsoTp_Send(IsoTpType *obj, const uint8_t payload[], uint16_t size)
{
    if(obj == NULL || !obj->ready)
    {
        return ISOTP_RET_ERROR;
    }
    return IsoTp_SendWithId(obj, obj->sendArbitrationId, payload, size);
}

int8_t IsoTp_SendWithId(IsoTpType *obj, uint32_t id, const uint8_t payload[], uint16_t size)
{
    int8_t  ret;
    uint16_t i = 0;
    if(obj == NULL || !obj->ready)
    {
        return ISOTP_RET_ERROR;
    }
    if(payload == NULL || id != obj->sendArbitrationId)
    {
        return ISOTP_RET_ERROR;
    }
    if(size == 0U)
    {
        return ISOTP_RET_LENGTH;
    }
    if(size > ISOTP_MAX_PAYLOAD_SIZE)
    {
        return ISOTP_RET_OVERFLOW;
    }

    if(size > obj->sendBufferSize)
    {
        if(obj->debug != NULL)
        {
            obj->debug("Message size too large. Set a larger send buffer\n");
        }
        return ISOTP_RET_OVERFLOW;
    }

    if(ISOTP_SEND_STATUS_INPROGRESS == obj->sendStatus)
    {
        if(obj->debug != NULL)
        {
            obj->debug("Abort previous message, transmission in progress.\n");
        }
        return ISOTP_RET_INPROGRESS;
    }

    /* Copy into local buffer */
    obj->sendSize   = size;
    obj->sendOffset = 0;
    obj->sendSN = 0U;
    obj->sendBsRemain = 0U;
    obj->sendWaitFrameCount = 0U;
    for(i = 0; i < size; ++i)
    {
        obj->sendBuffer[i] = payload[i];
    }

    if(obj->sendSize < 8)
    {
        /* Send single frame */
        ret = IsoTp_SendSingleFrame(obj);
        if(ISOTP_RET_OK == ret)
        {
            obj->sendStatus = ISOTP_SEND_STATUS_IDLE;
            obj->sendProtocolResult = ISOTP_PROTOCOL_RESULT_OK;
        }
    }
    else
    {
        /* Send multiple frames */
        ret = IsoTp_SendFirstFrame(obj);

        /* Initialize multi-frame control flags */
        if(ISOTP_RET_OK == ret)
        {
            obj->sendBsRemain       = 0;
            obj->sendSTMin          = 0;
            obj->sendWaitFrameCount = 0;
            obj->sendTimerSeptime   = obj->getTimeMs();
            /* Refresh BS timer */
            obj->sendTimerBlockSize = obj->getTimeMs() + ISOTP_DEFAULT_RESPONSE_TIMEOUT;
            obj->sendProtocolResult = ISOTP_PROTOCOL_RESULT_OK;
            obj->sendStatus         = ISOTP_SEND_STATUS_INPROGRESS;
        }
    }
    if(ISOTP_RET_OK != ret)
    {
        obj->sendStatus = ISOTP_SEND_STATUS_ERROR;
        obj->sendProtocolResult = ISOTP_PROTOCOL_RESULT_ERROR;
    }
    return ret;
}

void IsoTp_HandleIncomingCanMsg(IsoTpType *obj, uint32_t id, const uint8_t *data, uint8_t len)
{
    int8_t        ret;
    IsoTp_MsgType msg;

    if(obj == NULL || !obj->ready || data == NULL)
    {
        return;
    }
    if(len < 2 || len > 8)
    {
        return;
    }

    uint8_t pci = IsoTp_GetPciType(data);
    if(id != obj->physId)
    {
        /* Functional addressing permits only SF, never interrupts physical RX. */
        if(id != obj->funcId || pci != ISOTP_PCI_TYPE_SINGLE_FRAME)
        {
            return;
        }
        if(obj->receiveStatus == ISOTP_RECEIVE_STATUS_INPROGRESS)
        {
            return;
        }
    }
    /* RX FULL belongs to the application. TX flow control remains independent. */
    if(obj->receiveStatus == ISOTP_RECEIVE_STATUS_FULL &&
       pci != ISOTP_PCI_TYPE_FLOW_CONTROL_FRAME)
    {
        return;
    }

    uint8_t i = 0;
    for(i = 0; i < len; ++i)
    {
        msg.byte[i] = data[i];
    }
    for(i = 0; i < 8 - len; ++i) /* len will NOT >  8 */
    {
        msg.byte[i + len] = 0; /* Padding */
    }

    switch(pci)
    {
    case ISOTP_PCI_TYPE_SINGLE_FRAME:
        {
            /* A malformed SF must not disturb an existing physical transfer. */
            ret = IsoTp_ReceiveSingleFrame(obj, &msg, len);
            if(ISOTP_RET_OK == ret)
            {
                obj->receiveArbitrationId = id;
                obj->receiveOffset = obj->receiveSize;
                obj->receiveProtocolResult = ISOTP_PROTOCOL_RESULT_OK;
                obj->receiveStatus = ISOTP_RECEIVE_STATUS_FULL;
            }
            break;
        }
    case ISOTP_PCI_TYPE_FIRST_FRAME:
        {
            ret = IsoTp_ReceiveFirstFrame(obj, &msg, len);
            if(ISOTP_RET_OVERFLOW == ret)
            {
                /* Reject an oversized FF without disturbing the current RX. */
                if(obj->receiveStatus == ISOTP_RECEIVE_STATUS_IDLE)
                {
                    obj->receiveProtocolResult = ISOTP_PROTOCOL_RESULT_BUFFER_OVFLW;
                    (void)IsoTp_SendFlowControl(obj, ISOTP_PCI_FLOW_STATUS_OVERFLOW, 0, 0);
                }
                break;
            }
            if(ISOTP_RET_OK != ret)
            {
                break;
            }

            obj->receiveArbitrationId = id;
            obj->receiveBlockSizeCount = obj->blockSize;
            ret = IsoTp_SendFlowControl(obj, ISOTP_PCI_FLOW_STATUS_CONTINUE,
                                       obj->receiveBlockSizeCount, ISOTP_DEFAULT_ST_MIN);
            if(ISOTP_RET_OK != ret)
            {
                /* The sender was not granted a block: never accept later CFs. */
                obj->receiveProtocolResult = ISOTP_PROTOCOL_RESULT_ERROR;
                obj->receiveStatus = ISOTP_RECEIVE_STATUS_IDLE;
                break;
            }
            obj->receiveProtocolResult = ISOTP_PROTOCOL_RESULT_OK;
            obj->receiveStatus = ISOTP_RECEIVE_STATUS_INPROGRESS;
            obj->receiveTimerCr = obj->getTimeMs() + ISOTP_DEFAULT_RESPONSE_TIMEOUT;
            break;
        }
    case ISOTP_PCI_TYPE_CONSECUTIVE_FRAME:
        {
            if(ISOTP_RECEIVE_STATUS_INPROGRESS != obj->receiveStatus)
            {
                break;
            }
            if(id != obj->receiveArbitrationId)
            {
                break;
            }

            /* A CF processed after the current CR deadline cannot revive RX. */
            if(IsoTp_TimeAfter(obj->getTimeMs(), obj->receiveTimerCr))
            {
                obj->receiveProtocolResult = ISOTP_PROTOCOL_RESULT_TIMEOUT_CR;
                obj->receiveStatus = ISOTP_RECEIVE_STATUS_IDLE;
                break;
            }
            ret = IsoTp_ReceiveConsecutiveFrame(obj, &msg, len);
            if(ISOTP_RET_WRONG_SN == ret)
            {
                obj->receiveProtocolResult = ISOTP_PROTOCOL_RESULT_WRONG_SN;
                obj->receiveStatus = ISOTP_RECEIVE_STATUS_IDLE;
                break;
            }
            if(ISOTP_RET_OK != ret)
            {
                break;
            }

            if(obj->receiveOffset >= obj->receiveSize)
            {
                obj->receiveStatus = ISOTP_RECEIVE_STATUS_FULL;
                break;
            }

            if(obj->blockSize > 0)
            {
                if(0 == --obj->receiveBlockSizeCount)
                {
                    obj->receiveBlockSizeCount = obj->blockSize;
                    ret = IsoTp_SendFlowControl(obj, ISOTP_PCI_FLOW_STATUS_CONTINUE,
                                               obj->receiveBlockSizeCount, ISOTP_DEFAULT_ST_MIN);
                    if(ISOTP_RET_OK != ret)
                    {
                        obj->receiveProtocolResult = ISOTP_PROTOCOL_RESULT_ERROR;
                        obj->receiveStatus = ISOTP_RECEIVE_STATUS_IDLE;
                        break;
                    }
                }
            }
            obj->receiveTimerCr = obj->getTimeMs() + ISOTP_DEFAULT_RESPONSE_TIMEOUT;
            break;
        }
    case ISOTP_PCI_TYPE_FLOW_CONTROL_FRAME:
        {
            /* INPROGRESS + BS remaining zero is the only WAIT_FC phase. */
            if(ISOTP_SEND_STATUS_INPROGRESS != obj->sendStatus)
            {
                break;
            }
            if(obj->sendBsRemain != 0U)
            {
                break;
            }
            ret = IsoTp_ReceiveFlowControlFrame(obj, &msg, len);
            if(ISOTP_RET_OK != ret)
            {
                break;
            }

            int64_t now = obj->getTimeMs();
            if(IsoTp_TimeAfter(now, obj->sendTimerBlockSize))
            {
                obj->sendProtocolResult = ISOTP_PROTOCOL_RESULT_TIMEOUT_BS;
                obj->sendStatus = ISOTP_SEND_STATUS_ERROR;
                break;
            }

            switch(IsoTp_GetFCFlowState(msg.byte))
            {
            case ISOTP_PCI_FLOW_STATUS_OVERFLOW:
                obj->sendProtocolResult = ISOTP_PROTOCOL_RESULT_BUFFER_OVFLW;
                obj->sendStatus = ISOTP_SEND_STATUS_ERROR;
                break;

            case ISOTP_PCI_FLOW_STATUS_WAIT:
                ++obj->sendWaitFrameCount;
                if(obj->sendWaitFrameCount > ISOTP_MAX_WFT_NUMBER)
                {
                    obj->sendProtocolResult = ISOTP_PROTOCOL_RESULT_WFT_OVRN;
                    obj->sendStatus = ISOTP_SEND_STATUS_ERROR;
                    break;
                }
                obj->sendTimerBlockSize = now + ISOTP_DEFAULT_RESPONSE_TIMEOUT;
                break;

            case ISOTP_PCI_FLOW_STATUS_CONTINUE:
                obj->sendBsRemain = IsoTp_GetFCBlockSize(msg.byte);
                if(obj->sendBsRemain == 0U)
                {
                    obj->sendBsRemain = ISOTP_INVALID_BS;
                }
                obj->sendSTMin = IsoTp_StMinToMs(IsoTp_GetFCStmin(msg.byte));
                obj->sendWaitFrameCount = 0U;
                break;

            default:
                obj->sendProtocolResult = ISOTP_PROTOCOL_RESULT_INVALID_FS;
                obj->sendStatus = ISOTP_SEND_STATUS_ERROR;
                break;
            }
            break;
        }
    default:
        break;
    };

    return;
}

int8_t IsoTp_Receive(IsoTpType *link, bool *IsFuncAddr, uint8_t *payload, uint16_t payload_size, uint16_t *out_size)
{
    uint16_t i = 0;

    if(link == NULL || !link->ready)
    {
        return ISOTP_RET_ERROR;
    }
    if(IsFuncAddr == NULL || payload == NULL || out_size == NULL)
    {
        return ISOTP_RET_ERROR;
    }
    if(ISOTP_RECEIVE_STATUS_FULL != link->receiveStatus)
    {
        return ISOTP_RET_NO_DATA;
    }

    if(payload_size < link->receiveSize)
    {
        return ISOTP_RET_OVERFLOW;
    }
    for(i = 0; i < link->receiveSize; ++i)
    {
        payload[i] = link->receiveBuffer[i];
    }
    *IsFuncAddr = (link->receiveArbitrationId == link->funcId);
    *out_size = link->receiveSize;

    link->receiveStatus = ISOTP_RECEIVE_STATUS_IDLE;

    return ISOTP_RET_OK;
}

bool IsoTp_IsSending(const IsoTpType *obj)
{
    if (obj == NULL || !obj->ready) {
        return false;
    }
    return obj->sendStatus == ISOTP_SEND_STATUS_INPROGRESS;
}

void IsoTp_Abort(IsoTpType *obj)
{
    if(obj == NULL || !obj->ready)
    {
        return;
    }
    if (obj->sendStatus == ISOTP_SEND_STATUS_INPROGRESS)
    {
        obj->sendStatus = ISOTP_SEND_STATUS_ERROR;
        obj->sendProtocolResult = ISOTP_PROTOCOL_RESULT_ERROR;
    }
    if (obj->receiveStatus != ISOTP_RECEIVE_STATUS_IDLE)
    {
        /* Drop incomplete and completed-but-unread RX; bytes need not be erased. */
        obj->receiveStatus = ISOTP_RECEIVE_STATUS_IDLE;
        obj->receiveProtocolResult = ISOTP_PROTOCOL_RESULT_ERROR;
        obj->receiveSize = 0U;
        obj->receiveOffset = 0U;
    }
}

int8_t IsoTp_Init(IsoTpType *obj, const IsoTp_Params *pParams)
{
    if(obj == NULL)
    {
        return ISOTP_RET_ERROR;
    }

    /* Reinitialization revokes the previous link before qualifying new inputs. */
    *obj = (IsoTpType){0};
    obj->sendStatus = ISOTP_SEND_STATUS_ERROR;
    obj->sendProtocolResult = ISOTP_PROTOCOL_RESULT_ERROR;
    obj->receiveProtocolResult = ISOTP_PROTOCOL_RESULT_ERROR;
    if(pParams == NULL)
    {
        return ISOTP_RET_ERROR;
    }
    if(pParams->sendBuf == NULL || pParams->recvBuf == NULL)
    {
        return ISOTP_RET_ERROR;
    }
    if(pParams->sendBufSize == 0U || pParams->recvBufSize == 0U)
    {
        return ISOTP_RET_ERROR;
    }
    if(pParams->sendCanMsg == NULL || pParams->getTimeMs == NULL)
    {
        return ISOTP_RET_ERROR;
    }
    if(pParams->recvPhysId > ISOTP_MAX_STANDARD_ID ||
       pParams->recvFuncId > ISOTP_MAX_STANDARD_ID ||
       pParams->sendid > ISOTP_MAX_STANDARD_ID)
    {
        return ISOTP_RET_ERROR;
    }
    if(pParams->recvPhysId == pParams->recvFuncId)
    {
        return ISOTP_RET_ERROR;
    }
    if(pParams->sendid == pParams->recvPhysId || pParams->sendid == pParams->recvFuncId)
    {
        return ISOTP_RET_ERROR;
    }

    obj->framePadding          = pParams->framePadding;
    obj->blockSize             = pParams->blockSize;
    obj->physId                = pParams->recvPhysId;
    obj->funcId                = pParams->recvFuncId;
    obj->sendArbitrationId     = pParams->sendid;
    obj->sendBuffer            = pParams->sendBuf;
    obj->sendBufferSize        = pParams->sendBufSize;
    obj->sendProtocolResult    = ISOTP_PROTOCOL_RESULT_OK;
    obj->sendStatus            = ISOTP_SEND_STATUS_IDLE;
    obj->receiveBuffer         = pParams->recvBuf;
    obj->receiveBufferSize     = pParams->recvBufSize;
    obj->receiveProtocolResult = ISOTP_PROTOCOL_RESULT_OK;
    obj->receiveStatus         = ISOTP_RECEIVE_STATUS_IDLE;

    obj->debug      = pParams->debug;
    obj->sendCanMsg = pParams->sendCanMsg;
    obj->getTimeMs  = pParams->getTimeMs;
    obj->ready = true;
    return ISOTP_RET_OK;
}

void IsoTp_Poll(IsoTpType *obj)
{
    if(obj == NULL || !obj->ready)
    {
        return;
    }

    if(ISOTP_SEND_STATUS_INPROGRESS == obj->sendStatus)
    {
        int64_t now = obj->getTimeMs();
        if(obj->sendBsRemain == 0U)
        {
            /* N_Bs applies only while waiting for a grant, not while using it. */
            if(IsoTp_TimeAfter(now, obj->sendTimerBlockSize))
            {
                obj->sendProtocolResult = ISOTP_PROTOCOL_RESULT_TIMEOUT_BS;
                obj->sendStatus = ISOTP_SEND_STATUS_ERROR;
            }
        }
        else if(obj->sendSTMin == 0U || now - obj->sendTimerSeptime >= obj->sendSTMin)
        {
            int8_t ret = IsoTp_SendConsecutiveFrame(obj);
            if(ISOTP_RET_OK != ret)
            {
                obj->sendProtocolResult = ISOTP_PROTOCOL_RESULT_ERROR;
                obj->sendStatus = ISOTP_SEND_STATUS_ERROR;
            }
            else
            {
                /* This is submission time, not a controller TX confirmation. */
                obj->sendTimerSeptime = obj->getTimeMs();
                if(ISOTP_INVALID_BS != obj->sendBsRemain)
                {
                    --obj->sendBsRemain;
                }
                if(obj->sendOffset >= obj->sendSize)
                {
                    obj->sendStatus = ISOTP_SEND_STATUS_IDLE;
                }
                else if(obj->sendBsRemain == 0U)
                {
                    obj->sendTimerBlockSize = obj->sendTimerSeptime +
                                              ISOTP_DEFAULT_RESPONSE_TIMEOUT;
                }
            }
        }
    }

    if(ISOTP_RECEIVE_STATUS_INPROGRESS == obj->receiveStatus)
    {
        if(IsoTp_TimeAfter(obj->getTimeMs(), obj->receiveTimerCr))
        {
            obj->receiveProtocolResult = ISOTP_PROTOCOL_RESULT_TIMEOUT_CR;
            obj->receiveStatus = ISOTP_RECEIVE_STATUS_IDLE;
        }
    }
}
