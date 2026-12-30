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
 * Optional job: dispatch -> service -> Uds_JobBegin (retain existing payload).
 *             Run -> deadline/admission -> one step OR retry retained SF
 *                 -> accepted 78: renew P2*; terminal: release job.
 *             Abort/expiry -> cancel context; discard software RX/TX.
 * Concurrent requests are dropped while a job owns the payload.
 *
 * Product code owns immutable service/DID tables and authorization. The legacy
 * securityTable field is not a service-level access-control implementation.
 */

static bool job_config_valid(const Uds_ParamsType *params)
{
    if (params->job == NULL) {
        return params->jobConfig == NULL;
    }
    if (params->jobConfig == NULL) {
        return false;
    }
    if (params->jobConfig->step == NULL || params->jobConfig->cancel == NULL) {
        return false;
    }
    if (params->jobConfig->totalTimeout_ms == 0U ||
        params->jobConfig->totalTimeout_ms > UINT32_C(0x7FFFFFFF)) {
        return false;
    }
    if (params->p2Server_ms == 0U || params->p2xServer_10ms == 0U ||
        params->s3Server_ms == 0U) {
        return false;
    }
    return params->isotpParams.sendBufSize >= 3U;
}

static bool config_valid(const Uds_ParamsType *params)
{
    if (!job_config_valid(params)) {
        return false;
    }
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
    obj->job = NULL;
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
    if (pParams->job != NULL) {
        obj->job = pParams->job;
        memset(obj->job, 0, sizeof(*obj->job));
        obj->job->config = pParams->jobConfig;
    }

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
    if (obj->job != NULL && obj->job->active) {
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
    if (obj->job != NULL && obj->job->active) {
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

static void cancel_job(UdsType *obj, Uds_JobCancelReason reason, int8_t result)
{
    Uds_JobType *job = obj->job;
    uint8_t sid = 0U;
    bool notify = obj->session != UDS_SESSION_DEFAULT || obj->securityLevel != UDS_SA_NONE;

    if (job->active) {
        sid = job->sid;
        notify = true;
    }
    job->active = false;
    job->confirming = false;
    job->dispatching = false;
    job->response.length = 0U;
    job->requestLength = 0U;
    obj->pendingResponseLength = 0U;
    obj->lastResponseResult = result;
    obj->session = UDS_SESSION_DEFAULT;
    obj->securityLevel = UDS_SA_NONE;
    Stimer_Init(&obj->p2ServerTimer);
    Stimer_Init(&obj->p2xServerTimer);
    Stimer_Init(&obj->s3ServerTimer);
    IsoTp_Abort(&obj->isotp);
    if (notify) {
        job->config->cancel(obj, job->config->context, sid, reason);
    }
}

void Uds_Abort(UdsType *obj)
{
    if (obj == NULL) {
        return;
    }
    if (obj->active && obj->job != NULL) {
        cancel_job(obj, UDS_JOB_ABORTED, ISOTP_RET_ERROR);
        return;
    }
    obj->pendingResponseLength = 0U;
    obj->lastResponseResult = ISOTP_RET_ERROR;
    IsoTp_Abort(&obj->isotp);
}

bool Uds_JobActive(const UdsType *obj)
{
    if (obj == NULL || !obj->active || obj->job == NULL) {
        return false;
    }
    return obj->job->active;
}

bool Uds_JobBegin(UdsType *obj)
{
    Uds_JobType *job;
    if (obj == NULL || !obj->active || obj->job == NULL) {
        return false;
    }
    job = obj->job;
    if (!job->dispatching || job->active || job->requestLength == 0U) {
        return false;
    }
    if (obj->isFuncAddr || obj->suppressPosRsp ||
        obj->lastResponseResult != ISOTP_RET_NO_DATA ||
        obj->pendingResponseLength != 0U ||
        IsoTp_IsSending(&obj->isotp)) {
        return false;
    }

    job->sid = obj->payload[0];
    job->confirming = false;
    job->pendingAccepted = false;
    job->attempted = false;
    job->response.length = 0U;
    job->active = true;
    return true;
}

/* Use the existing link clock. The product supplies its monotonic timing
 * source, including any known elapsed time of a blocking operation. */
static uint32_t job_now_ms(const UdsType *obj)
{
    return (uint32_t)obj->isotp.getTimeMs();
}

/** @brief 无符号差值允许毫秒计数器回绕，到达截止值即超时。 */
static uint32_t remaining_ms(uint32_t now, uint32_t start, uint32_t limit)
{
    const uint32_t elapsed = now - start;
    if (elapsed >= limit) {
        return 0U;
    }
    return limit - elapsed;
}

/** @brief 作业总限、当前 P2/P2* 和本帧发送窗口均不能被确认等待延长。 */
static uint32_t job_budget(const UdsType *obj, uint32_t now)
{
    const Uds_JobType *job = obj->job;
    uint32_t interval = obj->p2Server_ms;
    if (job->pendingAccepted) {
        interval = (uint32_t)obj->p2xServer_10ms * 10U;
    }
    uint32_t budget = remaining_ms(now, job->started_ms, job->config->totalTimeout_ms);
    uint32_t left = remaining_ms(now, job->interval_ms, interval);
    if (left < budget) {
        budget = left;
    }
    if (job->response.length != 0U) {
        left = remaining_ms(now, job->response_ms, obj->p2Server_ms);
        if (left < budget) {
            budget = left;
        }
    }
    return budget;
}

static bool job_reply_valid(const UdsType *obj)
{
    const Uds_JobType *job = obj->job;
    const Uds_JobResponse *response = &job->response;

    if (response->length == 0U || response->length > sizeof(response->bytes) ||
        response->length > Uds_ResponseCapacity(obj)) {
        return false;
    }
    if (response->bytes[0] == NEGATIVE_RSP) {
        if (response->length != 3U || response->bytes[1] != job->sid) {
            return false;
        }
        return response->bytes[2] != 0U;
    }
    return response->bytes[0] == (uint8_t)UDS_GET_POSITIVE_RSP(job->sid);
}

static uint8_t job_admission(UdsType *obj, uint16_t length)
{
    if (obj->job->config->admit == NULL) {
        return 0U;
    }
    return obj->job->config->admit(obj, obj->job->config->context,
                                   obj->payload, length);
}

/** @brief 已提交的单帧只查完成状态。旧期限复核通过后才能复位或允许下一步擦写。 */
static void confirm_response(UdsType *obj)
{
    Uds_JobType *job = obj->job;
    const bool pending = job->response.bytes[0] == NEGATIVE_RSP &&
                         job->response.bytes[2] == NRC_SERVICE_BUSY;
    const uint32_t budget = job_budget(obj, job_now_ms(obj));
    if (budget == 0U) {
        cancel_job(obj, UDS_JOB_TIMEOUT, ISOTP_RET_TIMEOUT);
        return;
    }
    if (job->config->confirm != NULL) {
        const int8_t result = job->config->confirm(pending, budget);
        if (job_budget(obj, job_now_ms(obj)) == 0U || result == ISOTP_RET_TIMEOUT) {
            cancel_job(obj, UDS_JOB_TIMEOUT, ISOTP_RET_TIMEOUT);
            return;
        }
        if (result == ISOTP_RET_INPROGRESS) {
            return;
        }
        if (result != ISOTP_RET_OK) {
            cancel_job(obj, UDS_JOB_TX_ERROR, ISOTP_RET_ERROR);
            return;
        }
        if (job_admission(obj, job->requestLength) != 0U) {
            cancel_job(obj, UDS_JOB_DENIED, ISOTP_RET_ERROR);
            return;
        }
        if (job_budget(obj, job_now_ms(obj)) == 0U) {
            cancel_job(obj, UDS_JOB_TIMEOUT, ISOTP_RET_TIMEOUT);
            return;
        }
    }
    if (pending) {
        job->pendingAccepted = true;
        job->interval_ms = job->accepted_ms;
    }
    if (job->config->submitted != NULL) {
        if (!job->config->submitted(obj, job->config->context,
                                   &job->response, pending)) {
            cancel_job(obj, UDS_JOB_TX_ERROR, ISOTP_RET_ERROR);
            return;
        }
    }
    job->confirming = false;
    job->response.length = 0U;
    if (!pending) {
        job->active = false;
        job->requestLength = 0U;
        Stimer_Start(&obj->s3ServerTimer, obj->s3Server_ms);
        IsoTp_Abort(&obj->isotp);
    }
}

static void run_job(UdsType *obj)
{
    Uds_JobType *job = obj->job;
    uint32_t now_ms = job_now_ms(obj);
    Uds_JobStepResult step;

    /* The job only sends single frames. Drop other complete and partial
     * software RX without overwriting the original request or claiming
     * cancellation of frames already submitted to the CAN controller. */
    IsoTp_Abort(&obj->isotp);
    if (job_budget(obj, now_ms) == 0U) {
        cancel_job(obj, UDS_JOB_TIMEOUT, ISOTP_RET_TIMEOUT);
        return;
    }
    if (job_admission(obj, job->requestLength) != 0U) {
        cancel_job(obj, UDS_JOB_DENIED, ISOTP_RET_ERROR);
        return;
    }

    if (job->confirming) {
        confirm_response(obj);
        return;
    }
    if (job->response.length == 0U) {
        step = job->config->step(obj, job->config->context, obj->payload,
                                  job->requestLength, &job->response);
        now_ms = job_now_ms(obj);
        job->response_ms = now_ms;
        job->attempted = false;
        if (job_budget(obj, now_ms) == 0U) {
            cancel_job(obj, UDS_JOB_TIMEOUT, ISOTP_RET_TIMEOUT);
            return;
        }
        if (job_admission(obj, job->requestLength) != 0U) {
            cancel_job(obj, UDS_JOB_DENIED, ISOTP_RET_ERROR);
            return;
        }
        if (step == UDS_JOB_WAIT && job->response.length == 0U) {
            return;
        }
        if (step == UDS_JOB_FAILED) {
            cancel_job(obj, UDS_JOB_SERVICE_FAILED, ISOTP_RET_ERROR);
            return;
        }
        if (step != UDS_JOB_REPLY || !job_reply_valid(obj)) {
            cancel_job(obj, UDS_JOB_INVALID_REPLY, ISOTP_RET_ERROR);
            return;
        }
    }

    if (job->attempted && job->lastTry_ms == now_ms) {
        return;
    }
    job->attempted = true;
    job->lastTry_ms = now_ms;
    obj->lastResponseResult = IsoTp_Send(&obj->isotp, job->response.bytes,
                                         job->response.length);
    now_ms = job_now_ms(obj);
    if (job_budget(obj, now_ms) == 0U) {
        /* A late accepted response may already be in hardware. Do not renew
         * P2*, invoke the completion hook or replay the operation. */
        cancel_job(obj, UDS_JOB_TIMEOUT, ISOTP_RET_TIMEOUT);
        return;
    }
    if (obj->lastResponseResult == ISOTP_RET_INPROGRESS) {
        return; /* Adapter explicitly did not accept the PDU. */
    }
    if (obj->lastResponseResult != ISOTP_RET_OK) {
        cancel_job(obj, UDS_JOB_TX_ERROR, obj->lastResponseResult);
        return;
    }

    /* An adapter may have observed revocation while accepting the frame.
     * Never deliver a stale submission event to the product owner. */
    if (job_admission(obj, job->requestLength) != 0U) {
        cancel_job(obj, UDS_JOB_DENIED, ISOTP_RET_ERROR);
        return;
    }
    job->accepted_ms = now_ms;
    job->confirming = true;
    confirm_response(obj);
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
    if (obj->job != NULL) {
        uint8_t nrc;
        obj->job->started_ms = job_now_ms(obj);
        obj->job->interval_ms = obj->job->started_ms;
        nrc = job_admission(obj, length);
        if (nrc != 0U) {
            (void)Uds_NegativeResponse(obj, sid, nrc);
            return;
        }
        obj->job->dispatching = true;
        obj->job->requestLength = length;
    }
    service->service(obj, obj->payload, length);
    if (obj->job != NULL) {
        obj->job->dispatching = false;
        if (!obj->job->active) {
            obj->job->requestLength = 0U;
        }
    }
}

void Uds_Run(UdsType *obj)
{
    uint16_t length = 0U;
    int8_t result;
    if (obj == NULL || !obj->active) {
        return;
    }
    if (Uds_JobActive(obj)) {
        run_job(obj);
        return;
    }
    IsoTp_Poll(&obj->isotp);
    if (obj->job != NULL) {
        /* Opt-in sessions expire before admitting another protected request.
         * An active service has its own bounded lifetime instead of S3. */
        if (Stimer_Timeout(&obj->s3ServerTimer) &&
            obj->session != UDS_SESSION_DEFAULT) {
            cancel_job(obj, UDS_JOB_SESSION_EXPIRED, ISOTP_RET_TIMEOUT);
            return;
        }
    }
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
            if (obj->job != NULL && obj->job->active) {
                run_job(obj);
                return;
            }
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
