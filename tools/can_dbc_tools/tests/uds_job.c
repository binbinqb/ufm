/**
 * @file uds_job.c
 * @brief Exercise one optional production UDS job with actual ISO-TP and a fake CAN adapter.
 * @author binbina <qingbinjia@qq.com>
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "uds_elapsed.h"

static UdsType server;
static Uds_JobType job;
static Uds_JobConfig policy;
static Uds_ParamsType params;
static uint8_t rx[64], tx[8], last[8];
static unsigned starts, steps, attempts, frames, pending_count, final_count, cancels, other_calls;
static bool busy, tx_error, confirmation, allowed, revoke_in_step, revoke_in_send;
static uint32_t step_delay_ms, send_delay_ms;
static int64_t transport_ms;
static Uds_JobCancelReason cancelled;
static Uds_JobStepResult action;
static uint8_t reply_kind;

static int64_t clock_ms(void)
{
    return transport_ms;
}

static int8_t send_frame(uint32_t id, const uint8_t *data, uint8_t length)
{
    assert(id == 0x7e8U && length <= sizeof(last));
    ++attempts;
    transport_ms += send_delay_ms;
    if (revoke_in_send) {
        allowed=false;
    }
    if (tx_error) {
        return ISOTP_RET_ERROR;
    }
    if (busy) {
        return ISOTP_RET_INPROGRESS;
    }
    memcpy(last, data, length);
    ++frames;
    return ISOTP_RET_OK;
}

static uint8_t admit(UdsType *obj, void *context, const uint8_t *request, uint16_t length)
{
    (void)context;
    assert(length != 0U);
    if (request[0] == 0x34U && (!allowed || obj->session != UDS_SESSION_PROGRAMMING)) {
        return NRC_CONDITIONS_NOT_CORRECT;
    }
    return 0U;
}

static Uds_JobStepResult step(UdsType *obj, void *context, const uint8_t *request,
                              uint16_t length, Uds_JobResponse *response)
{
    (void)obj;
    assert(context == &job);
    assert(length == 2U && request[0] == 0x34U && request[1] == 0x25U);
    ++steps;
    transport_ms += step_delay_ms;
    if (revoke_in_step) {
        allowed=false;
    }
    if (action == UDS_JOB_REPLY) {
        if (reply_kind == 1U) {
            *response = (Uds_JobResponse){{0x7FU,0x34U,0x78U},3U};
        } else if (reply_kind == 2U) {
            *response = (Uds_JobResponse){{0x74U,0x20U},2U};
        } else {
            *response = (Uds_JobResponse){{0x76U,1U},2U};
        }
    }
    return action;
}

static void cancel(UdsType *obj, void *context, uint8_t sid, Uds_JobCancelReason reason)
{
    assert(obj == &server && context == &job);
    assert(sid == 0x34U || sid == 0U);
    assert(!job.active && obj->session == UDS_SESSION_DEFAULT);
    ++cancels;
    cancelled = reason;
}

static bool submitted(UdsType *obj, void *context, const Uds_JobResponse *response, bool pending)
{
    assert(obj == &server && context == &job);
    /* Callback runs in the accepted SF's own adapter call window. */
    assert(last[0] == response->length);
    assert(memcmp(last+1, response->bytes, response->length) == 0);
    if (pending) {
        ++pending_count;
    } else {
        ++final_count;
    }
    return confirmation;
}

static void begin(UdsType *obj, const uint8_t *request, uint16_t length)
{
    assert(length == 2U && request[0] == 0x34U);
    ++starts;
    if (!Uds_JobBegin(obj)) {
        (void)Uds_NegativeResponse(obj, request[0], NRC_CONDITIONS_NOT_CORRECT);
    }
}

static void other(UdsType *obj, const uint8_t *request, uint16_t length)
{
    const uint8_t reply[] = {0x62U,0xF1U,0x89U};
    (void)request;
    (void)length;
    ++other_calls;
    (void)Uds_PositiveResponse(obj, reply, sizeof(reply));
}

static const Uds_ServiceType services[] = {
    {0x34U,2U,true,begin}, {0x22U,3U,false,other}
};

static void setup(void)
{
    memset(&server,0,sizeof(server));
    starts=steps=attempts=frames=pending_count=final_count=cancels=other_calls=0;
    busy=tx_error=false;
    confirmation=allowed=true;
    revoke_in_step=revoke_in_send=false;
    step_delay_ms=send_delay_ms=0U;
    transport_ms=0;
    action=UDS_JOB_REPLY;
    reply_kind=1U;
    policy=(Uds_JobConfig){
        .context=&job,.totalTimeout_ms=150U,.admit=admit,.step=step,
        .cancel=cancel,.submitted=submitted
    };
    params=(Uds_ParamsType){
        .isotpParams={.recvPhysId=0x7e0,.recvFuncId=0x7df,.sendid=0x7e8,
            .sendBuf=tx,.sendBufSize=sizeof(tx),.recvBuf=rx,.recvBufSize=sizeof(rx),
            .sendCanMsg=send_frame,.getTimeMs=clock_ms},
        .p2Server_ms=50U,.p2xServer_10ms=10U,.s3Server_ms=10U,.job=&job,.jobConfig=&policy
    };
    server.seviceTable=services;
    server.serviceNum=sizeof(services)/sizeof(services[0]);
    assert(Uds_Init(&server,&params)==ISOTP_RET_OK);
    server.session=UDS_SESSION_PROGRAMMING;
}

static void request(uint32_t id, const uint8_t *pdu, uint8_t length)
{
    uint8_t sf[8]={0};
    sf[0]=length;
    memcpy(sf+1,pdu,length);
    IsoTp_HandleIncomingCanMsg(&server.isotp,id,sf,sizeof(sf));
    Uds_Run(&server);
}

static void advance(uint32_t elapsed)
{
    transport_ms += elapsed;
    uds_advance_ms(&server,elapsed);
    Uds_Run(&server);
}

/* The real retained request is 0x34 0x25: bit 7 clear for the subfunction owner. */
static void start_job(void)
{
    request(0x7e0U,(const uint8_t[]){0x34U,0x25U},2U);
}

static void test_retries(void)
{
    const uint8_t ff[8]={0x10U,0x09U,0x22U,0xf1U,0x89U,0,0,0};
    setup();
    busy=true;
    start_job();
    assert(Uds_JobActive(&server) && starts==1U && steps==1U && attempts==1U && pending_count==0U);
    Uds_Run(&server);
    assert(attempts==1U && steps==1U);
    busy=false;
    advance(1U);
    assert(pending_count==1U && job.active && steps==1U);
    action=UDS_JOB_WAIT;
    request(0x7e0U,(const uint8_t[]){0x22U,0xf1U,0x89U},3U);
    assert(other_calls==0U && steps==2U);
    IsoTp_HandleIncomingCanMsg(&server.isotp,0x7e0U,ff,sizeof(ff));
    advance(1U);
    assert(job.active && other_calls==0U);
    action=UDS_JOB_REPLY;reply_kind=2U;
    advance(1U);
    assert(!job.active && final_count==1U && cancels==0U);
    request(0x7e0U,(const uint8_t[]){0x22U,0xf1U,0x89U},3U);
    assert(other_calls==1U);
}

static void test_deadlines(void)
{
    setup();busy=true;start_job();advance(50U);
    assert(cancels==1U && cancelled==UDS_JOB_TIMEOUT && steps==1U && attempts==1U);

    setup();start_job();reply_kind=2U;busy=true;advance(99U);
    assert(job.active && final_count==0U);
    busy=false;advance(1U);
    assert(cancels==1U && cancelled==UDS_JOB_TIMEOUT && final_count==0U);

    setup();start_job();advance(80U);
    assert(pending_count==2U);
    advance(70U);
    assert(cancels==1U && cancelled==UDS_JOB_TIMEOUT && pending_count==2U);

    setup();server.timeStamp_ms=UINT32_MAX-2;transport_ms=server.timeStamp_ms;
    start_job();reply_kind=2U;advance(4U);
    assert(!job.active && final_count==1U && cancels==0U);
}

static void test_cancellation_and_admission(void)
{
    setup();start_job();allowed=false;advance(1U);
    assert(cancels==1U && cancelled==UDS_JOB_DENIED && steps==1U);
    allowed=true;start_job();assert(starts==1U && !job.active);

    setup();start_job();Uds_Abort(&server);Uds_Abort(&server);
    assert(cancels==1U && cancelled==UDS_JOB_ABORTED && !job.active);

    setup();confirmation=false;start_job();
    assert(pending_count==1U && cancels==1U && cancelled==UDS_JOB_TX_ERROR);
    setup();tx_error=true;start_job();
    assert(pending_count==0U && cancels==1U && cancelled==UDS_JOB_TX_ERROR);
    setup();reply_kind=3U;start_job();
    assert(frames==0U && cancels==1U && cancelled==UDS_JOB_INVALID_REPLY);

    setup();Stimer_Start(&server.s3ServerTimer,10U);start_job();
    action=UDS_JOB_WAIT;advance(11U);assert(job.active && cancels==0U);
    action=UDS_JOB_REPLY;reply_kind=2U;advance(1U);
    transport_ms += 10U;uds_advance_ms(&server,10U);start_job();
    assert(!job.active && starts==1U && cancelled==UDS_JOB_SESSION_EXPIRED);

    setup();request(0x7dfU,(const uint8_t[]){0x34U,0x25U},2U);
    assert(starts==1U && !job.active && steps==0U);
    setup();request(0x7e0U,(const uint8_t[]){0x34U,0xA5U},2U);
    assert(starts==1U && !job.active && steps==0U);
}

static void test_step_and_adapter_deadline(void)
{
    setup();
    step_delay_ms=50U;start_job();
    assert(cancels==1U && cancelled==UDS_JOB_TIMEOUT && frames==0U);

    setup();
    revoke_in_step=true;start_job();
    assert(cancels==1U && cancelled==UDS_JOB_DENIED && frames==0U);

    setup();
    revoke_in_send=true;start_job();
    assert(frames==1U && pending_count==0U && cancels==1U &&
           cancelled==UDS_JOB_DENIED && !Uds_JobActive(&server));

    setup();start_job();
    reply_kind=2U;send_delay_ms=1U;advance(99U);
    /* The adapter accepted the terminal SF across P2*. Do not replay or
     * signal successful submission to the service owner after expiry. */
    assert(frames==2U && final_count==0U && cancels==1U &&
           cancelled==UDS_JOB_TIMEOUT && !Uds_JobActive(&server));
}

static void test_no_multiframe_preemption(void)
{
    const uint8_t response[8]={0x62U,0xF1U,0x89U,0,0,0,0,0};
    const uint8_t fc[8]={0x30U,0,0,0,0,0,0,0};
    setup();
    assert(!IsoTp_IsSending(NULL));
    assert(IsoTp_Send(&server.isotp,response,sizeof(response))==ISOTP_RET_OK);
    assert(IsoTp_IsSending(&server.isotp));
    start_job();
    assert(!job.active && steps==0U && IsoTp_IsSending(&server.isotp));
    IsoTp_HandleIncomingCanMsg(&server.isotp,0x7e0U,fc,sizeof(fc));
    advance(1U);
    assert(!IsoTp_IsSending(&server.isotp));
    assert((last[0] & 0xF0U)==0x20U && cancels==0U);
}

static int8_t confirm_last_ms(bool pending, uint32_t remaining)
{
    assert(!pending && remaining == 1U);
    transport_ms += 1U;
    return ISOTP_RET_OK;
}

static void test_p2_star_confirmation(void)
{
    for (uint32_t elapsed = 4999U; elapsed <= 5001U; ++elapsed) {
        setup();
        policy.totalTimeout_ms = 120000U;
        server.p2xServer_10ms = 500U;
        start_job();
        reply_kind = 2U;
        advance(elapsed);
        if (elapsed == 4999U) {
            assert(final_count == 1U);
        } else {
            assert(final_count == 0U && cancelled == UDS_JOB_TIMEOUT);
        }
    }
    setup();
    start_job();
    policy.confirm = confirm_last_ms;
    reply_kind = 2U;
    advance(99U);
    assert(final_count == 0U && cancelled == UDS_JOB_TIMEOUT);
}

int main(void)
{
    test_p2_star_confirmation();
    test_step_and_adapter_deadline();
    test_no_multiframe_preemption();
    test_retries();
    test_deadlines();
    test_cancellation_and_admission();
    setup();params.jobConfig=NULL;assert(Uds_Init(&server,&params)==ISOTP_RET_ERROR);
    setup();params.p2Server_ms=0U;assert(Uds_Init(&server,&params)==ISOTP_RET_ERROR);
    puts("Optional UDS job: retry, exclusive original request, physical/suppression gate, P2/P2*/total/S3, cancellation and synchronous SF submission passed.");
    return 0;
}

