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

#ifndef _UDS_SERVICE11_H_
#define _UDS_SERVICE11_H_

/*! \brief Contains public interface to various functions related
 *         to the user-defined UDS service 11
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

/*! \brief  Uds Service 11 processing
 */
extern void UdsService11_ResetEcu(UdsType *obj, const uint8_t msgBuf[], uint16_t msgLen);

/** @brief Return 0 for exact raw hard reset, otherwise NRC.
 * @param[in] pdu Readable request of length bytes.
 * @param[in] length Request length including SID.
 */
uint8_t UdsService11_ParseHardReset(const uint8_t *pdu, uint16_t length);
/** @brief Encode hard-reset acknowledgement; does not reset hardware.
 * @param[out] out Writable buffer of at least two bytes.
 * @return Encoded PDU length (2).
 */
uint8_t UdsService11_HardResetReply(uint8_t *out);

#ifdef __cplusplus
}
#endif /* extern "C" */

#endif /* _UDS_SERVICE11_H_ */
