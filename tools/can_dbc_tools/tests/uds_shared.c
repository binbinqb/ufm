#include <assert.h>
#include <string.h>
#include "uds_service22.h"
#include "uds_elapsed.h"

static UdsType server;
static uint8_t tx[8], rx[64], last[8];
static unsigned calls, frames, attempts;
static bool busy;
static bool unknown_failure;

static int64_t clock_ms(void)
{
    return server.timeStamp_ms;
}

static int8_t send_frame(uint32_t id, const uint8_t *data, uint8_t len)
{
    assert(id == 0x7e8 && len <= sizeof(last));
    ++attempts;
    if (unknown_failure) {
        return ISOTP_RET_ERROR;
    }
    if (busy) {
        return ISOTP_RET_INPROGRESS;
    }
    ++frames;
    memcpy(last, data, len);
    return ISOTP_RET_OK;
}

static void sample(UdsType *obj, const uint8_t *pdu, uint16_t len)
{
    const uint8_t reply[] = {0x50, 0x01};
    (void)pdu;
    (void)len;
    ++calls;
    Uds_PositiveResponse(obj, reply, sizeof(reply));
}

static void sample_read(UdsType *obj, const uint8_t *pdu, uint16_t len)
{
    ++calls;
    UdsService22_ReadDataByIdentifier(obj, pdu, len);
}

static void request(uint32_t id, const uint8_t *pdu, uint8_t len)
{
    uint8_t sf[8] = {0};
    assert(len <= 7);
    sf[0] = len;
    memcpy(sf + 1, pdu, len);
    IsoTp_HandleIncomingCanMsg(&server.isotp, id, sf, sizeof(sf));
    Uds_Run(&server);
}

static void expect_nrc(uint8_t sid, uint8_t nrc)
{
    assert(last[0] == 3 && last[1] == 0x7f && last[2] == sid && last[3] == nrc);
}

static void setup(bool retain)
{
    static uint8_t pending[8];
    static uint8_t identity[4] = {0xB0, 1, 0, 0};
    static uint8_t big[6] = {0};
    static Uds_DidType did[] = {
        {0xF189, UDS_VAR_TYPE_MAY_READ, UDS_SESSION_DEFAULT, UDS_SA_NONE, identity, sizeof(identity)},
        {0xF1A0, UDS_VAR_TYPE_MAY_READ, UDS_SESSION_DEFAULT, UDS_SA_NONE, big, sizeof(big)}
    };
    static const Uds_ServiceType services[] = {
        {0x10, 2, true, sample},
        {0x22, 3, false, sample_read}
    };
    Uds_ParamsType config = {
        .isotpParams = {.recvPhysId=0x7e0,.recvFuncId=0x7df,.sendid=0x7e8,
            .sendBuf=tx,.sendBufSize=sizeof(tx),.recvBuf=rx,.recvBufSize=sizeof(rx),
            .sendCanMsg=send_frame,.getTimeMs=clock_ms},
        .p2Server_ms=50,.p2xServer_10ms=500,.s3Server_ms=5000
    };
    (void)retain;
    (void)pending;
#ifdef UFM_TEST_NEW_API
    if (retain) {
        config.unsupportedSidNrc = NRC_CONDITIONS_NOT_CORRECT;
        config.pendingResponse = pending;
        config.pendingResponseCapacity = sizeof(pending);
    }
#endif
    memset(&server, 0, sizeof(server));
    server.seviceTable = services;
    server.serviceNum = sizeof(services)/sizeof(services[0]);
    server.didTable = did;
    server.didNum = sizeof(did)/sizeof(did[0]);
    assert(Uds_Init(&server, &config) == ISOTP_RET_OK);
    frames = calls = attempts = 0;
    busy = false;
    unknown_failure = false;
}

int main(void)
{
    setup(false);
    request(0x7e0, (const uint8_t[]){0x10, 0x81}, 2);
    assert(calls == 1 && frames == 0);
    request(0x7e0, (const uint8_t[]){0x10}, 1);
    assert(calls == 1 && frames == 1);
    expect_nrc(0x10, NRC_INVALID_MESSAGE_LENGTH_OR_FORMAT);
    request(0x7e0, (const uint8_t[]){0x22, 0xf1, 0x89}, 3);
    assert(last[0] == 7 && last[1] == 0x62 && last[4] == 0xB0);
    request(0x7e0, (const uint8_t[]){0x22, 0xf1, 0xa0}, 3);
    expect_nrc(0x22, NRC_RESPONSE_TOO_LONG);
    request(0x7e0, (const uint8_t[]){0x34}, 1);
    expect_nrc(0x34, NRC_SERVICE_NOT_SUPPORTED);
    unsigned n = frames;
    request(0x7df, (const uint8_t[]){0x34}, 1);
    assert(frames == n);
#ifdef UFM_TEST_NEW_API
    setup(true);
    request(0x7e0, (const uint8_t[]){0x34}, 1);
    expect_nrc(0x34, NRC_CONDITIONS_NOT_CORRECT);
    busy = true;
    request(0x7e0, (const uint8_t[]){0x22, 0xF1, 0x89}, 3);
    assert(calls == 1 && server.pendingResponseLength == 7U);
    assert(server.lastResponseResult == ISOTP_RET_INPROGRESS);
    n = attempts;
    Uds_Run(&server);
    assert(attempts == n);
    busy = false;
    uds_advance_ms(&server, 1);
    Uds_Run(&server);
    assert(calls == 1 && server.pendingResponseLength == 0U);
    assert(last[1] == 0x62 && server.lastResponseResult == ISOTP_RET_OK);
    busy = true;
    request(0x7e0, (const uint8_t[]){0x22,0xf1,0x89}, 3);
    assert(server.pendingResponseLength == 7);
    n = attempts;
    uds_advance_ms(&server, 50);
    busy = false;
    Uds_Run(&server);
    assert(attempts == n && server.pendingResponseLength == 0U);
    busy = true;
    request(0x7e0, (const uint8_t[]){0x22,0xf1,0x89}, 3);
    assert(server.pendingResponseLength == 7);
    Uds_Abort(&server);
    assert(server.pendingResponseLength == 0U);
    busy = false;
    n = frames;
    uds_advance_ms(&server, 1);
    Uds_Run(&server);
    assert(frames == n);

    setup(true);
    unknown_failure = true;
    request(0x7e0, (const uint8_t[]){0x22,0xf1,0x89}, 3);
    assert(server.lastResponseResult == ISOTP_RET_ERROR && server.pendingResponseLength == 0U);
    unknown_failure = false;
    n = attempts;
    uds_advance_ms(&server, 1);
    Uds_Run(&server);
    assert(attempts == n);
    setup(false);
    static Uds_ServiceType duplicate[] = {{0x10, 2, true, sample}, {0x10, 2, true, sample}};
    server.seviceTable = duplicate;
    server.serviceNum = 2;
    request(0x7e0, (const uint8_t[]){0x10, 1}, 2);
    expect_nrc(0x10, NRC_GENERAL_REJECT);
    assert(calls == 0);
    server.serviceNum = 257;
    request(0x7e0, (const uint8_t[]){0x10, 1}, 2);
    expect_nrc(0x10, NRC_GENERAL_REJECT);
    server.serviceNum = 1;
    server.seviceTable = NULL;
    request(0x7e0, (const uint8_t[]){0x10, 1}, 2);
    expect_nrc(0x10, NRC_GENERAL_REJECT);
#endif
    return 0;
}
