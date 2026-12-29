/**
 * @file    can_nm_states.c
 * @brief   CAN NM timing and frame acceptance regression.
 * @par File type
 * Host test.
 */
#include <assert.h>
#include "ulp/can_nm.h"

int main(void)
{
	can_nm_t nm;
	can_nm_cfg_t cfg = {
		.rx_id = 0x511U, .tx_id = 0x510U,
		.cycle_ms = 100U, .repeat_ms = 400U,
		.quiet_ms = 1000U, .prepare_ms = 300U,
		.local_node = 16U, .peer_node = 17U
	};
	can_frame_t rx = { .id = 0x511U, .dlc = 8U, .data = {17U} };
	can_frame_t tx;

	cfg.cycle_ms = 0U;
	assert(!can_nm_init(&nm, &cfg));
	cfg.cycle_ms = 100U;
	assert(can_nm_init(&nm, &cfg));
	assert(nm.cfg == &cfg);
	assert(!can_nm_init(&nm, 0));
	assert(nm.cfg == &cfg);
	assert(!can_nm_run(&nm, 0U, true, &tx));
	can_nm_link(&nm, true, 1U, 0U);
	assert(!can_nm_run(&nm, 0U, true, 0));
	assert(nm.state == CAN_NM_BUS_SLEEP);
	assert(can_nm_run(&nm, 0U, true, &tx));
	assert(tx.id == 0x510U && tx.dlc == 8U && tx.data[0] == 16U);
	assert(!tx.ide && !tx.rtr && !tx.data[1]);
	assert(!can_nm_run(&nm, 99U, false, &tx));
	assert(can_nm_run(&nm, 100U, true, &tx));
	assert(can_nm_run(&nm, 400U, true, &tx));
	assert(nm.state == CAN_NM_NORMAL_OPERATION);
	assert(!can_nm_run(&nm, 500U, false, &tx));
	assert(nm.state == CAN_NM_READY_SLEEP && can_nm_hold(&nm));

	can_nm_receive(&nm, &rx, 1499U);
	assert(!can_nm_run(&nm, 1505U, false, &tx));
	assert(nm.state == CAN_NM_READY_SLEEP);
	rx.dlc = 7U;
	can_nm_receive(&nm, &rx, 2200U);
	rx.dlc = 8U;
	rx.data[0] = 16U;
	can_nm_receive(&nm, &rx, 2300U);
	rx.data[0] = 17U;
	rx.data[1] = 2U;
	can_nm_receive(&nm, &rx, 2400U);
	assert(nm.rejected == 3U);
	assert(!can_nm_run(&nm, 2499U, false, &tx));
	assert(nm.state == CAN_NM_PREPARE_BUS_SLEEP);
	rx.data[1] = 0U;
	can_nm_receive(&nm, &rx, 2799U);
	assert(can_nm_run(&nm, 2799U, false, &tx));
	assert(!can_nm_run(&nm, 3199U, false, &tx));
	rx.data[1] = 1U;
	can_nm_receive(&nm, &rx, 3200U);
	rx.data[1] = 0U;
	can_nm_receive(&nm, &rx, 3201U);
	assert(can_nm_run(&nm, 3201U, false, &tx));
	can_nm_receive(&nm, &rx, 3301U);
	can_nm_link(&nm, true, 2U, 3302U);
	assert(!can_nm_run(&nm, 3302U, false, &tx));
	assert(!can_nm_hold(&nm));
	can_nm_link(&nm, false, 2U, 3303U);
	assert(nm.state == CAN_NM_OFFLINE);

	can_nm_link(&nm, true, 3U, UINT32_MAX - 499U);
	can_nm_receive(&nm, &rx, UINT32_MAX - 499U);
	assert(can_nm_run(&nm, UINT32_MAX - 499U, false, &tx));
	assert(!can_nm_run(&nm, UINT32_MAX - 99U, false, &tx));
	assert(!can_nm_run(&nm, 900U, false, &tx));
	assert(nm.state == CAN_NM_PREPARE_BUS_SLEEP);
	assert(!can_nm_run(&nm, 1200U, false, &tx));
	assert(nm.state == CAN_NM_BUS_SLEEP && !can_nm_hold(&nm));
	return 0;
}
