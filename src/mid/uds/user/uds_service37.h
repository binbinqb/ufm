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

#ifndef _UDS_SERVICE37_H_
#define _UDS_SERVICE37_H_

/*! \brief Contains public interface to various functions related
 *         to the user-defined UDS service 37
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

/*! \brief Uds Service 37 processing
 */
void UdsService37_RequestTransferExit(UdsType *obj, const uint8_t msgBuf[], uint16_t msgLen);

/** @brief Decode the exact four-byte big-endian image CRC parameter record.
 * @param[in] pdu Readable request of length bytes.
 * @param[in] length Request length including SID.
 * @param[out] crc Decoded CRC, unchanged on failure.
 * @return Zero or NRC.
 */
uint8_t UdsService37_ParseCrc(const uint8_t *pdu, uint16_t length, uint32_t *crc);
/** @brief Encode successful transfer exit; call only after actual image commit.
 * @param[out] out Writable buffer of at least one byte.
 * @return Encoded PDU length (1).
 */
uint8_t UdsService37_ExitReply(uint8_t *out);

#ifdef __cplusplus
}
#endif /* extern "C" */

#endif /* _UDS_SERVICE37_H_ */
