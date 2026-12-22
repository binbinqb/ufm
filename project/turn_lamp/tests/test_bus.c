/* 主机测试：应用写生成的 RTE，再经生成绑定、DbcComm 和 comm.c 走到模拟 CanIf。 */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "canif.h"
#include "app_signals.h"
#include "comm.h"
#include "hsd_sim.h"
#include "lamp_signals.h"
#include "turn_lamp.h"

enum { MAX_RECORDS = 64 };

typedef struct {
	uint32_t at;
	can_msg_t msg;
	bool latest;
} record_t;

static record_t records[MAX_RECORDS];
static unsigned record_count;
static unsigned next_record;
static uint32_t now_ms;
static unsigned busy_left;
static unsigned status_runs;
static unsigned rx_runs;
static unsigned tx_runs;
static hsd_channel_t outputs[HSD_COUNT];

/* comm.c 的静态端口持有这个常量对象的地址。测试不访问 CAN 寄存器。 */
const can_bus_t can0;

/* ---- 两路模拟 HSD，只保留转向模块和信号发布用到的字段。 ---- */
const hsd_channel_t *hsd_channel(unsigned channel)
{
	assert(channel < HSD_COUNT);
	return &outputs[channel];
}

bool hsd_set(unsigned channel, bool on, uint32_t now)
{
	assert(channel < HSD_COUNT);
	hsd_channel_t *output = &outputs[channel];
	if (output->on == on)
		return true;
	output->on = on;
	if (on)
		output->on_since = now;
	return true;
}

/* ---- 模拟 CanIf：只记录已经通过生成绑定和 DbcComm 的帧。 ---- */
static canif_tx_result_t record(unsigned channel, const can_msg_t *msg, bool latest)
{
	assert(channel == 0);
	if (latest && busy_left > 0) {
		--busy_left;
		return CANIF_TX_BUSY;
	}
	assert(record_count < MAX_RECORDS);
	records[record_count].at = now_ms;
	records[record_count].msg = *msg;
	records[record_count].latest = latest;
	++record_count;
	return CANIF_TX_ACCEPTED;
}

canif_tx_result_t canif_send(unsigned channel, const can_msg_t *msg)
{
	return record(channel, msg, false);
}

canif_tx_result_t canif_send_latest(unsigned channel, const can_msg_t *msg)
{
	return record(channel, msg, true);
}

int canif_init(canif_channel_t *channels, unsigned count,
		const canif_route_t *routes, unsigned route_count)
{
	assert(count == 1);
	assert(routes == NULL && route_count == 0);
	assert(channels[0].bus == &can0);
	assert(channels[0].channel == 0);
	return 0;
}

void canif_status_run(void)
{
	++status_runs;
}

void canif_rx_run(void)
{
	++rx_runs;
}

void canif_tx_run(void)
{
	++tx_runs;
}

/* 每次只推进 1 ms，顺序与 main.c 一致：接收、发布信号、发送。 */
static void tick(uint32_t ms)
{
	for (uint32_t i = 0; i < ms; ++i) {
		++now_ms;
		comm_rx_run(1);
		lamp_signals_publish();
		comm_tx_run(1);
	}
}

static void expect(uint32_t id, uint32_t at, const uint8_t *data)
{
	assert(next_record < record_count);
	const record_t *record = &records[next_record++];
	if (record->at != at || record->msg.id != id ||
			memcmp(record->msg.data, data, 8) != 0) {
		fprintf(stderr, "frame %u: got id=0x%lX at=%lu data=",
			next_record - 1, (unsigned long)record->msg.id,
			(unsigned long)record->at);
		for (unsigned i = 0; i < 8; ++i)
			fprintf(stderr, "%02X", record->msg.data[i]);
		fprintf(stderr, "; expected id=0x%lX at=%lu data=",
			(unsigned long)id, (unsigned long)at);
		for (unsigned i = 0; i < 8; ++i)
			fprintf(stderr, "%02X", data[i]);
		fprintf(stderr, "\n");
	}
	assert(record->at == at);
	assert(record->msg.id == id);
	assert(record->msg.dlc == 8);
	assert(record->msg.ide == 0);
	assert(record->msg.rtr == 0);
	assert(record->latest);
	assert(memcmp(record->msg.data, data, 8) == 0);
}

static void check_cadence(uint32_t id, uint32_t first_at, uint32_t period,
		unsigned expected)
{
	unsigned seen = 0;
	for (unsigned i = 0; i < record_count; ++i) {
		if (records[i].msg.id != id)
			continue;
		assert(records[i].at == first_at + seen * period);
		++seen;
	}
	assert(seen == expected);
}

int main(void)
{
	/* 先让左转亮起。本测试只核对通信链，不重复覆盖低压确认等状态机边界。 */
	outputs[HSD_CH1] = (hsd_channel_t){.valid = true, .mv = 1234};
	outputs[HSD_CH2] = (hsd_channel_t){.valid = true, .mv = 0};
	now_ms = 1000;
	app_signal_init();
	assert(comm_init());
	turn_step(now_ms, REQUEST_LEFT);
	lamp_signals_publish();

	/* 首次发送：模式 LEFT(1)、左开、左输出 1，对应状态 0x11 0x01。 */
	static const uint8_t left_on[8] = {0x11, 0x01, 0, 0, 0, 0, 0, 0};
	static const uint8_t left_voltage[8] = {0xD2, 0x04, 0, 0, 0, 0, 0, 0};
	tick(1); /* 1001 ms */
	assert(record_count == 2);
	expect(0x182, 1001, left_on);
	expect(0x183, 1001, left_voltage);

	/* 50 ms 电压先发，100 ms 时两帧同轮，状态帧在前。 */
	tick(50); /* 1051 ms */
	assert(record_count == 3);
	expect(0x183, 1051, left_voltage);
	tick(50); /* 1101 ms */
	assert(record_count == 5);
	expect(0x182, 1101, left_on);
	expect(0x183, 1101, left_voltage);

	/* 到 2000 ms 的完整周期：状态 10 帧，电压 20 帧。 */
	tick(899);
	assert(record_count == 30);
	check_cadence(0x182, 1001, 100, 10);
	check_cadence(0x183, 1001, 50, 20);
	/* 这一段的周期和数量已经逐条核对，后续断言从下一条新帧继续。 */
	next_record = record_count;

	/* 换右转：模式 RIGHT(2)、右开，左电压 4321、右电压 1200 原值发送。 */
	turn_step(2000, REQUEST_RIGHT);
	outputs[HSD_CH1].mv = 4321;
	outputs[HSD_CH2].mv = 1200;
	lamp_signals_publish();
	static const uint8_t right_on[8] = {0x24, 0x02, 0, 0, 0, 0, 0, 0};
	static const uint8_t right_voltage[8] = {0xE1, 0x10, 0xB0, 0x04, 0, 0, 0, 0};
	tick(1); /* 2001 ms */
	assert(record_count == 32);
	expect(0x182, 2001, right_on);
	expect(0x183, 2001, right_voltage);

	/* 期间电压照常每 50 ms 发送。到达状态帧发送点时让第一次入队失败。 */
	tick(99); /* 2100 ms */
	assert(record_count == 33);
	expect(0x183, 2051, right_voltage);
	busy_left = 1;
	tick(1); /* 2101 ms：状态帧 BUSY，电压帧照常发送 */
	assert(record_count == 34);
	expect(0x183, 2101, right_voltage);
	turn_step(2101, REQUEST_LEFT);
	lamp_signals_publish();
	tick(9); /* 2110 ms：仍在等待重试 */
	assert(record_count == 34);
	tick(1); /* 2111 ms：补发 LEFT，而不是 BUSY 前的 RIGHT */
	assert(record_count == 35);
	expect(0x182, 2111, left_on);

	/* 左路采样失效：输出仍亮，电压发 0xFFFF，状态变为 INVALID(3)。 */
	outputs[HSD_CH1].valid = false;
	lamp_signals_publish();
	static const uint8_t invalid_voltage[8] = {0xFF, 0xFF, 0xB0, 0x04, 0, 0, 0, 0};
	tick(40); /* 2151 ms */
	assert(record_count == 36);
	expect(0x183, 2151, invalid_voltage);
	static const uint8_t left_invalid[8] = {0x13, 0x01, 0, 0, 0, 0, 0, 0};
	tick(50); /* 2201 ms */
	assert(record_count == 38);
	expect(0x182, 2201, left_invalid);
	expect(0x183, 2201, invalid_voltage);

	assert(next_record == record_count);
	assert(status_runs == 1201);
	assert(rx_runs == 1201);
	assert(tx_runs == 1201);
	return 0;
}
