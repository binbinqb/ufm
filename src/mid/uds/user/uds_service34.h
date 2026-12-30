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

#ifndef _UDS_SERVICE34_H_
#define _UDS_SERVICE34_H_

/*! \brief Contains public interface to various functions related
 *         to the user-defined UDS service 34
 */

/*******************************************************************************
 * the includes
 ******************************************************************************/

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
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

/*! \brief Uds Service 34 processing
 */
extern void UdsService34_RequestDownload(UdsType *obj, const uint8_t msgBuf[], uint16_t msgLen);

/** @brief Decode an exact uncompressed, four-byte address/length download request.
 * @param[in] pdu Readable request of length bytes.
 * @param[in] length Request length including SID.
 * @param[out] address Decoded address, unchanged on failure.
 * @param[out] size Decoded payload byte count, unchanged on failure.
 * @return Zero or NRC. Product owns allowed address, size and alignment.
 */
uint8_t UdsService34_ParseFixedDownload(const uint8_t *pdu, uint16_t length,
                                        uint32_t *address, uint32_t *size);
/** @brief Encode the maximum block length including SID and sequence.
 * @param[out] out Writable buffer of at least four bytes.
 * @param[in] max_block Maximum complete transfer PDU length.
 * @return Encoded PDU length (4).
 */
uint8_t UdsService34_DownloadReply(uint8_t *out, uint16_t max_block);

#ifdef __cplusplus
}
#endif /* extern "C" */

#endif /* _UDS_SERVICE34_H_ */
