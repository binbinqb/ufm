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
 * @file    isotp.h
 * @brief   Fixed-address Classic CAN ISO-TP transport interface.
 * @details One caller-owned link and two static, non-overlapping buffers.
 *          The adapter filters data frames by format; this link validates numeric
 *          standard IDs and PCI. All calls and shims belong to one foreground.
 * @author  binbina <qingbinjia@qq.com> (UFM adaptation; original CVA notice retained)
 * @note    TP1 revision, 2026-12-24. Submission is not a hardware TX confirmation.
 */

#ifndef _ISOTP_H_
#define _ISOTP_H_

/*! \brief Contains public interface to various functions related
 *         to the ISO TP (ISO 15765-2)
 */

/*******************************************************************************
 * the includes
 ******************************************************************************/

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/*******************************************************************************
 * the defines
 ******************************************************************************/

/*! \brief Defines all the return values
 */
#define ISOTP_RET_OK                   (0)
#define ISOTP_RET_ERROR                (-1)
#define ISOTP_RET_INPROGRESS           (-2)
#define ISOTP_RET_OVERFLOW             (-3)
#define ISOTP_RET_WRONG_SN             (-4)
#define ISOTP_RET_NO_DATA              (-5)
#define ISOTP_RET_TIMEOUT              (-6)
#define ISOTP_RET_LENGTH               (-7)

/*! \brief The default timeout to use when waiting for a response during a multi-frame send or receive.
 */
#define ISOTP_DEFAULT_RESPONSE_TIMEOUT (100)

/*! \brief The STmin parameter value specifies the minimum time gap allowed between
 *         the transmission of consecutive frame network protocol data units
 */
#define ISOTP_DEFAULT_ST_MIN           (1)

/*! \brief This parameter indicate how many FC N_PDU WTs can be transmitted by the
 *         receiver in a row.
 */
#define ISOTP_MAX_WFT_NUMBER           (1)

/*******************************************************************************
 * the typedefs
 ******************************************************************************/

/*! \brief The declaration of the buffer used for both send and receive
 */
typedef uint8_t *IsoTp_Buffer;

/*! \brief User implemented, print debug message
 */
typedef void (*IsoTp_DebugShim)(const char *message, ...);

/*! \brief User implemented, send can message
 */
typedef int8_t (*IsoTp_SendCanMsgShim)(const uint32_t arbitrationId, const uint8_t *pData, const uint8_t size);

/*! \brief User implemented, get millisecond
 */
typedef int64_t (*IsoTp_GetTimeShimMs)(void);

/*! \brief Defines all the parameters used to initialize ISOTP object
 */
typedef struct _IsoTp_Params_
{
    bool                 framePadding;
    uint8_t              blockSize;
    uint32_t             recvPhysId;
    uint32_t             recvFuncId;
    uint32_t             sendid;
    uint8_t             *sendBuf;
    uint16_t             sendBufSize;
    uint8_t             *recvBuf;
    uint16_t             recvBufSize;
    IsoTp_DebugShim      debug;
    IsoTp_SendCanMsgShim sendCanMsg;
    IsoTp_GetTimeShimMs  getTimeMs;
} IsoTp_Params;

/*! \brief Structure containing the data for linking an application to a CAN instance.
 *         The data stored in this structure is used internally and may be used by software programs
 *         using this library.
 */
typedef struct _IsoTpType_
{
    bool    framePadding; /*!< whether need frame padding */
    uint8_t blockSize;    /*!< Max number of messages the receiver can receive at one time, this value is affected by CAN driver queue length */
    bool    ready;        /**< Initialization succeeded; owned by IsoTp_Init. */

    uint32_t physId; /*!< physical addressing id */
    uint32_t funcId; /*!< functional addressing id */

    uint32_t     sendArbitrationId; /*! used to reply consecutive frame */
    IsoTp_Buffer sendBuffer;        /*!< send buffer */
    uint16_t     sendBufferSize;    /*!< the size of send buffer */
    uint16_t     sendSize;          /*!< the size of data to send */
    uint16_t     sendOffset;        /*!< the offset of current send process */

    uint8_t  sendSN;             /*!< serial number of send message */
    uint16_t sendBsRemain;       /**< Zero = WAIT_FC if sending; 0xFFFF = unlimited. */
    uint8_t  sendSTMin;          /*!< Separation Time between consecutive frames, unit millisecond */
    uint8_t  sendWaitFrameCount; /*!< Maximum number of FC.Wait frame transmissions */
    int64_t  sendTimerSeptime;   /**< Last accepted FF/CF submission, ms. */
    int64_t  sendTimerBlockSize; /**< FC deadline, used only while WAIT_FC, ms. */
    int      sendProtocolResult; /*!< the result of send protocol */
    uint8_t  sendStatus;         /*!< the send status */

    uint32_t     receiveArbitrationId; /*! used to determine whether physical or functional addressing */
    IsoTp_Buffer receiveBuffer;        /*!< message receive buffer */
    uint16_t     receiveBufferSize;    /*!< the size of RX buffer */
    uint16_t     receiveSize;          /*!< the size to receive */
    uint16_t     receiveOffset;        /*!< the offset of receive process */

    uint8_t receiveSN;             /*!< serial number of receive message */
    uint8_t receiveBlockSizeCount; /**< Remaining RX CFs in current block; BS=0 is unlimited. */
    int64_t receiveTimerCr;        /**< Next CF processing deadline, ms. */
    int8_t  receiveProtocolResult; /*!< the result of receive protocol */
    uint8_t receiveStatus;         /*!< the receive status */

    IsoTp_DebugShim      debug;      /*!< the adapter of debug function */
    IsoTp_SendCanMsgShim sendCanMsg; /*!< the adapter of can-send-message function */
    IsoTp_GetTimeShimMs  getTimeMs;  /*!< the adapter of get-time-stamp function */

} IsoTpType;

/*******************************************************************************
 * the globals
 ******************************************************************************/

/*******************************************************************************
 * the function prototypes
 ******************************************************************************/

/**
 * @brief Report whether software ISO-TP still owns a multi-frame TX.
 * @param[in] obj Initialized foreground-owned link; null/inactive means false.
 * @return true while a multi-frame send awaits further protocol work.
 * @note False does not mean that the controller transmitted or acknowledged a frame.
 */
extern bool IsoTp_IsSending(const IsoTpType *obj);

/**
 * @brief Invalidate active software TX and pending or unread RX.
 * @param[in,out] obj  Initialized link; inactive/null links are ignored.
 * @note Does not revoke frames already accepted by the adapter/controller.
 */
extern void IsoTp_Abort(IsoTpType *obj);

/**
 * @brief Initialize one fixed-ID Classic CAN transport link.
 * @param[out] obj     Caller-owned link; no concurrent use during initialization.
 * @param[in]  pParams Non-null callbacks and distinct caller-owned TX/RX buffers
 *                     with positive capacity and non-overlapping storage for the lifetime
 *                     of the link; all three IDs are distinct standard 11-bit IDs.
 * @return ISOTP_RET_OK or ISOTP_RET_ERROR. Failure leaves a non-null link inactive.
 * @note Configured buffers may exceed 4095 bytes; the 12-bit PCI limits wire length.
 */
extern int8_t IsoTp_Init(IsoTpType *obj, const IsoTp_Params *pParams);

/**
 * @brief Check pending protocol deadlines and submit an eligible CF.
 * @param[in,out] obj  Initialized foreground-owned link.
 * @note TP1 measures adapter submission time; actual bus timing is not certified.
 */
extern void IsoTp_Poll(IsoTpType *obj);

/**
 * @brief Process one normal-addressed Classic CAN data frame.
 * @param[in,out] obj  Initialized link.
 * @param[in] id       Standard CAN identifier; caller rejects RTR/extended frames.
 * @param[in] pData    DLC bytes, valid for this call.
 * @param[in] len      Frame length, 2 through 8.
 * @note Functional addressing accepts SF only; unread RX cannot be overwritten.
 */
extern void IsoTp_HandleIncomingCanMsg(IsoTpType *obj, uint32_t id, const uint8_t *pData, uint8_t len);

/**
 * @brief Copy a payload and submit its SF or FF on the configured response ID.
 * @param[in,out] obj      Initialized link.
 * @param[in] pPayload     Data valid for this call.
 * @param[in] size         1 through min(send capacity, 4095).
 * @return ISOTP_RET_OK for accepted submission, or a named rejection/error.
 * @note Multi-frame CFs are submitted by Poll after valid FC; no TX confirmation.
 */
extern int8_t IsoTp_Send(IsoTpType *obj, const uint8_t pPayload[], uint16_t size);

/**
 * @brief Compatibility entry point; ID must equal the configured response ID.
 * @param[in,out] obj   Initialized link.
 * @param[in] id        Fixed configured response ID, not a dynamic destination.
 * @param[in] pPayload  Payload bytes.
 * @param[in] size      Payload length.
 * @return Same result as IsoTp_Send; mismatched ID is ISOTP_RET_ERROR.
 */
extern int8_t IsoTp_SendWithId(IsoTpType *obj, uint32_t id, const uint8_t pPayload[], uint16_t size);

/**
 * @brief Copy and consume one complete RX payload.
 * @param[in,out] obj      Initialized link.
 * @param[out] IsFuncAddr  True for a functional SF.
 * @param[out] pPayload    Destination owned by caller.
 * @param[in] payloadSize  Destination capacity in bytes.
 * @param[out] pOutSize    Actual payload length.
 * @return ISOTP_RET_OK, NO_DATA, OVERFLOW (short destination), or ERROR.
 * @note Failure leaves output values, bytes and any unread complete payload intact.
 */
extern int8_t IsoTp_Receive(IsoTpType *obj, bool *IsFuncAddr, uint8_t *pPayload, uint16_t payloadSize, uint16_t *pOutSize);

#ifdef __cplusplus
}
#endif /* extern "C" */

#endif /* _ISOTP_H_ */
