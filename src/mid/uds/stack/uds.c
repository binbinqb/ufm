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

/**
 * @file uds.c
 * @brief Validate and dispatch one foreground UDS request at a time.
 * @author binbina <qingbinjia@qq.com> (UFM adaptation)
 */
#include "uds.h"

/*
 * Uds_Init -> configure transport and timers.
 * Uds_Run  -> poll transport -> retained read-only response OR one received PDU.
 * dispatch -> bounds check -> unique service -> handler -> response submission.
 * Uds_Abort -> clear retained response and abort transport on link loss.
 *
 * Product code owns immutable service/DID tables and authorization. The legacy
 * securityTable field is not a service-level access-control implementation.
 */

static bool config_valid(const Uds_ParamsType *params)
{
    if (params->isotpParams.recvBufSize > UDS_MAX_PAYLOAD_SIZE) {
        return false;
    }
    if (params->unsupportedSidNrc != 0U &&
        params->unsupportedSidNrc != NRC_SERVICE_NOT_SUPPORTED &&
        params->unsupportedSidNrc != NRC_CONDITIONS_NOT_CORRECT) {
        return false;
    }
    if (params->pendingResponse == NULL) {
        return params->pendingResponseCapacity == 0U;
    }
    if (params->pendingResponseCapacity < 3U ||
        params->pendingResponseCapacity > 8U ||
        params->pendingResponseCapacity > params->isotpParams.sendBufSize) {
        return false;
    }
    /* Retention is optional and bounded by the configured P2, not P2*. */
    return params->p2Server_ms != 0U;
}

int8_t Uds_Init(UdsType *obj, const Uds_ParamsType *pParams)
{
    int8_t result;
    if (obj == NULL) {
        return ISOTP_RET_ERROR;
    }
    obj->active = false;
    obj->pendingResponseLength = 0U;
    obj->lastResponseResult = ISOTP_RET_NO_DATA;
    if (pParams == NULL || !config_valid(pParams)) {
        (void)IsoTp_Init(&obj->isotp, NULL);
        return ISOTP_RET_ERROR;
    }
    result = IsoTp_Init(&obj->isotp, &pParams->isotpParams);
    if (result != ISOTP_RET_OK) {
        return result;
    }

    obj->session = UDS_SESSION_DEFAULT;
    obj->securityLevel = UDS_SA_NONE;
    obj->suppressPosRsp = false;
    obj->isFuncAddr = false;
    obj->curServiceIdx = 0U;
    obj->timeStamp_ms = 0;
    obj->p2Server_ms = pParams->p2Server_ms;
    obj->p2xServer_10ms = pParams->p2xServer_10ms;
    obj->s3Server_ms = pParams->s3Server_ms;
    obj->unsupportedSidNrc = pParams->unsupportedSidNrc;
    if (obj->unsupportedSidNrc == 0U) {
        obj->unsupportedSidNrc = NRC_SERVICE_NOT_SUPPORTED;
    }
    obj->pendingResponse = pParams->pendingResponse;
    obj->pendingResponseCapacity = pParams->pendingResponseCapacity;
    obj->pendingSince_ms = 0;
    obj->pendingLastTry_ms = 0;

    Stimer_Init(&obj->p2ServerTimer);
    Stimer_Init(&obj->p2xServerTimer);
    Stimer_Init(&obj->s3ServerTimer);
    memset(obj->payload, 0, sizeof(obj->payload));
    obj->active = true;
    return ISOTP_RET_OK;
}

uint16_t Uds_ResponseCapacity(const UdsType *obj)
{
    uint16_t limit;
    if (obj == NULL || !obj->active) {
        return 0U;
    }
    limit = obj->isotp.sendBufferSize;
    if (obj->pendingResponseCapacity != 0U &&
        obj->pendingResponseCapacity < limit) {
        limit = obj->pendingResponseCapacity;
    }
    if (obj->pendingResponse != NULL && limit > 7U) {
        /* Retention is restricted to complete single-frame replies. */
        limit = 7U;
    }
    return limit;
}

static int8_t submit_response(UdsType *obj, const uint8_t *data, uint16_t len)
{
    if (obj->pendingResponseLength != 0U) {
        return ISOTP_RET_INPROGRESS;
    }
    if (data == NULL || len == 0U) {
        obj->lastResponseResult = ISOTP_RET_ERROR;
        return obj->lastResponseResult;
    }
    if (len > Uds_ResponseCapacity(obj)) {
        obj->lastResponseResult = ISOTP_RET_OVERFLOW;
        return obj->lastResponseResult;
    }

    obj->lastResponseResult = IsoTp_Send(&obj->isotp, data, len);
    /* Only explicitly not accepted. ERROR is not a retry authorization.
     * Products shall enable retention only for side-effect-free response flows. */
    if (obj->lastResponseResult == ISOTP_RET_INPROGRESS &&
        obj->pendingResponse != NULL &&
        (data[0] == UDS_GET_POSITIVE_RSP(0x22U) || data[0] == NEGATIVE_RSP)) {
        memcpy(obj->pendingResponse, data, len);
        obj->pendingResponseLength = len;
        obj->pendingSince_ms = obj->timeStamp_ms;
        obj->pendingLastTry_ms = obj->timeStamp_ms;
    }
    return obj->lastResponseResult;
}

int8_t Uds_PositiveResponse(UdsType *obj, const uint8_t data[], uint16_t len)
{
    if (obj == NULL || !obj->active) {
        return ISOTP_RET_ERROR;
    }
    Stimer_Start(&obj->s3ServerTimer, obj->s3Server_ms);
    if (obj->suppressPosRsp) {
        obj->lastResponseResult = ISOTP_RET_OK;
        return ISOTP_RET_OK;
    }
    return submit_response(obj, data, len);
}

int8_t Uds_NegativeResponse(UdsType *obj, uint8_t sid, uint8_t rsp_nrc)
{
    const uint8_t response[] = {NEGATIVE_RSP, sid, rsp_nrc};
    if (obj == NULL || !obj->active) {
        return ISOTP_RET_ERROR;
    }
    if (rsp_nrc != NRC_SERVICE_BUSY) {
        Stimer_Start(&obj->s3ServerTimer, obj->s3Server_ms);
    }
    if (obj->isFuncAddr) {
        switch (rsp_nrc) {
        case NRC_SERVICE_NOT_SUPPORTED:
        case NRC_SUBFUNCTION_NOT_SUPPORTED:
        case NRC_REQUEST_OUT_OF_RANGE:
        case NRC_SUBFUNC_NOT_SUPPORTED_IN_ACTIVE_SESSION:
        case NRC_SERVICE_NOT_SUPPORTED_IN_ACTIVE_SESSION:
            obj->lastResponseResult = ISOTP_RET_OK;
            return ISOTP_RET_OK;
        default:
            break;
        }
    }
    return submit_response(obj, response, sizeof(response));
}

void Uds_Abort(UdsType *obj)
{
    if (obj == NULL) {
        return;
    }
    obj->pendingResponseLength = 0U;
    obj->lastResponseResult = ISOTP_RET_ERROR;
    IsoTp_Abort(&obj->isotp);
}

static void retry_response(UdsType *obj)
{
    if (obj->timeStamp_ms - obj->pendingSince_ms >= obj->p2Server_ms) {
        obj->lastResponseResult = ISOTP_RET_TIMEOUT;
        obj->pendingResponseLength = 0U;
        return;
    }
    if (obj->timeStamp_ms == obj->pendingLastTry_ms) {
        return;
    }
    obj->pendingLastTry_ms = obj->timeStamp_ms;
    obj->lastResponseResult = IsoTp_Send(&obj->isotp, obj->pendingResponse,
                                         obj->pendingResponseLength);
    if (obj->lastResponseResult != ISOTP_RET_INPROGRESS) {
        obj->pendingResponseLength = 0U;
    }
}

static void dispatch(UdsType *obj, uint16_t length)
{
    const Uds_ServiceType *service = NULL;
    uint8_t sid;
    uint32_t i;
    obj->suppressPosRsp = false;
    obj->lastResponseResult = ISOTP_RET_NO_DATA;
    if (length == 0U) {
        return;
    }
    sid = obj->payload[0];
    /* curServiceIdx is 8-bit; never narrow an out-of-range table index. */
    if (obj->serviceNum > (uint32_t)UINT8_MAX + 1U ||
        (obj->serviceNum != 0U && obj->seviceTable == NULL)) {
        (void)Uds_NegativeResponse(obj, sid, NRC_GENERAL_REJECT);
        return;
    }
    for (i = 0U; i < obj->serviceNum; ++i) {
        if (obj->seviceTable[i].sid != sid) {
            continue;
        }
        if (service != NULL || obj->seviceTable[i].service == NULL) {
            (void)Uds_NegativeResponse(obj, sid, NRC_GENERAL_REJECT);
            return;
        }
        service = &obj->seviceTable[i];
        obj->curServiceIdx = (uint8_t)i;
    }
    if (service == NULL) {
        (void)Uds_NegativeResponse(obj, sid, obj->unsupportedSidNrc);
        return;
    }
    if (length < service->minLen ||
        (service->subFuncOwner && length < 2U)) {
        (void)Uds_NegativeResponse(obj, sid, NRC_INVALID_MESSAGE_LENGTH_OR_FORMAT);
        return;
    }
    if (service->subFuncOwner) {
        obj->suppressPosRsp = (obj->payload[1] & 0x80U) != 0U;
    }
    service->service(obj, obj->payload, length);
}

void Uds_Run(UdsType *obj)
{
    uint16_t length = 0U;
    int8_t result;
    if (obj == NULL || !obj->active) {
        return;
    }
    IsoTp_Poll(&obj->isotp);
    if (obj->pendingResponseLength != 0U) {
        if (Stimer_Timeout(&obj->s3ServerTimer)) {
            obj->lastResponseResult = ISOTP_RET_TIMEOUT;
            obj->pendingResponseLength = 0U;
        } else {
            retry_response(obj);
        }
    } else {
        result = IsoTp_Receive(&obj->isotp, &obj->isFuncAddr, obj->payload,
                               sizeof(obj->payload), &length);
        if (result == ISOTP_RET_OK) {
            dispatch(obj, length);
        }
    }

    /* Preserve established caller ordering: elapsed time is advanced by the
     * application and expiry is evaluated after this foreground dispatch. */
    if (Stimer_Timeout(&obj->s3ServerTimer)) {
        obj->session = UDS_SESSION_DEFAULT;
        obj->securityLevel = UDS_SA_NONE;
        Stimer_Init(&obj->s3ServerTimer);
    }
}
