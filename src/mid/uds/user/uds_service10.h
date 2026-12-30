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

#ifndef _UDS_SERVICE10_H_
#define _UDS_SERVICE10_H_

/*! \brief Contains public interface to various functions related
 *         to the user-defined UDS service 10
 */

/*******************************************************************************
 * the includes
 ******************************************************************************/

#include <stdbool.h>
#include <stdint.h>
#include "../stack/uds.h"

#ifdef __cplusplus
extern "C" {
#endif

/*******************************************************************************
 * the defines
 ******************************************************************************/

/*******************************************************************************
 * the typedefs
 ******************************************************************************/

/*******************************************************************************
 * the globals
 ******************************************************************************/

/*******************************************************************************
 * the function prototypes
 ******************************************************************************/

/*! \brief Uds Service 10 processing
 */
extern void UdsService10_SessionControl(UdsType *obj, const uint8_t msgBuf[], uint16_t msgLen);

/**
 * @brief Start the optional UDS job for physical 10 02, without changing session.
 * @param[in,out] obj Server with an installed job owner.
 * @param[in] msgBuf Received UDS PDU.
 * @param[in] msgLen PDU length.
 * @note Register with subFuncOwner=false to reject 10 82, not suppress it.
 *       The product job owns the pending response and any handoff/reset.
 */
extern void UdsService10_DeferredProgramming(UdsType *obj, const uint8_t msgBuf[],
                                             uint16_t msgLen);

/** @brief Return 0 for exact raw programming-session request, otherwise NRC.
 * @param[in] pdu Readable request with at least length bytes.
 * @param[in] length Received PDU length including SID.
 */
uint8_t UdsService10_ParseProgramming(const uint8_t *pdu, uint16_t length);
/** @brief Encode programming-session response.
 * @param[out] out Writable buffer of at least six bytes.
 * @param[in] p2_ms P2 in ms.
 * @param[in] p2star_10ms P2* in units of 10 ms.
 * @return Encoded PDU length (6).
 */
uint8_t UdsService10_ProgrammingReply(uint8_t *out, uint16_t p2_ms, uint16_t p2star_10ms);

#ifdef __cplusplus
}
#endif /* extern "C" */

#endif /* _UDS_SERVICE10_H_ */
