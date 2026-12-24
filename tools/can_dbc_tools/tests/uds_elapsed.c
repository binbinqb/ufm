#include <assert.h>
#include "uds_elapsed.h"
#include "uds_service10.h"

static UdsType server;
static unsigned sends;

static int64_t clock_ms(void)
{
	return server.timeStamp_ms;
}

static int8_t send_frame(uint32_t id, const uint8_t *data, uint8_t len)
{
	assert(id == 0x7e8 && len >= 7 && data[1] == 0x50 && data[2] == 3);
	assert(server.timeStamp_ms == 500 && server.session == 3);
	++sends;
	return ISOTP_RET_OK;
}

static void compare_timer(StimerType a, StimerType b)
{
	assert(a.counter == b.counter && a.period == b.period);
	assert(a.enable == b.enable && a.overflow == b.overflow);
}

static void check_ticks(uint32_t period, uint32_t counter, uint32_t elapsed)
{
	UdsType ref = {.active = true};
	ref.timeStamp_ms = UINT32_MAX - 2;
	ref.p2ServerTimer = (StimerType){counter, period, true, false};
	ref.p2xServerTimer = (StimerType){counter, period, false, false};
	ref.s3ServerTimer = (StimerType){counter, period, true, true};
	server = ref;
	for (uint32_t i = 0; i < elapsed; ++i)
		Uds_Tick(&ref);
	uds_advance_ms(&server, elapsed);
	assert(server.timeStamp_ms == ref.timeStamp_ms);
	compare_timer(server.p2ServerTimer, ref.p2ServerTimer);
	compare_timer(server.p2xServerTimer, ref.p2xServerTimer);
	compare_timer(server.s3ServerTimer, ref.s3ServerTimer);
}

/* 前台先处理 S3 超时，再分发本轮排队的会话请求。 */
static void check_order(bool batch)
{
	static uint8_t tx[128], rx[128];
	static const Uds_ServiceType services[] = {{0x10, 2, true, UdsService10_SessionControl}};
	const Uds_ParamsType params = {
		.isotpParams = {.recvPhysId = 0x7e0, .sendid = 0x7e8,
			.sendBuf = tx, .sendBufSize = sizeof(tx), .recvBuf = rx, .recvBufSize = sizeof(rx),
			.sendCanMsg = send_frame, .getTimeMs = clock_ms},
		.s3Server_ms = 500
	};
	memset(&server, 0, sizeof(server));
	server.seviceTable = services;
	server.serviceNum = 1;
	assert(Uds_Init(&server, &params) == ISOTP_RET_OK);
	server.session = 3;
	Stimer_Start(&server.s3ServerTimer, 500);
	sends = 0;
	if (batch)
		uds_advance_ms(&server, 500);
	else
		for (unsigned i = 0; i < 500; ++i)
			Uds_Tick(&server);
	Uds_Run(&server);
	assert(server.session == 1 && !sends);
	uint8_t request[8] = {2, 0x10, 3};
	IsoTp_HandleIncomingCanMsg(&server.isotp, 0x7e0, request, sizeof(request));
	Uds_Run(&server);
	assert(server.session == 3 && sends == 1);
}

int main(void)
{
	for (unsigned i = 0; i <= 501; ++i) {
		check_ticks(500, 0, i);
		check_ticks(500, 499, i);
		check_ticks(UINT32_MAX, UINT32_MAX - 5, i);
	}
	check_ticks(0, 0, 500);
	check_ticks(10, 11, 500);
	check_ticks(5000, 0, 5001);
	Stimer_Start(&server.p2ServerTimer, UINT32_MAX);
	uds_advance_ms(&server, UINT32_MAX);
	assert(server.p2ServerTimer.overflow && server.p2ServerTimer.counter == UINT32_MAX);
	check_order(false);
	check_order(true);
	return 0;
}
