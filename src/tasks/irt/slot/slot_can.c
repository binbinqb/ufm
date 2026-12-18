/**
 *  \file test.c
 *  \brief Brief description
 */

#include <intrinsics.h>
#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "linux/hashtable.h"
#include "linux/jhash.h"
#include "ulp/74hct595.h"
#include "ulp/spi.h"
#include "ulp/can.h"
#include "ulp/nvm.h"
#include "ulp/os.h"
#include "shell/cmd.h"
#include "shell/shell.h"
#include <string.h>
#include "slot.h"
#include "stm32g0xx_ll_system.h"
#include "common/compiler.h"
#include "ulp/led.h"

static cnsl_can_t *bsp_can_cnsl;
static can_msg_t bsp_rpt_misc;
static can_msg_t bsp_rpt_cnsl;
static time_t bsp_idnt_timer;
/*
bsp_can_send(msg)                 --- loop forever until msg sent
bsp_can_send(msg, 0)              --- loop forever until msg sent
bsp_can_send(msg, timeout_ms)     --- loop until msg sent or timeout_ms
bsp_can_send(msg, -1)             --- send once
*/

#define bsp_can_send(...) \
	__bsp_can_send(COUNT_ARGS(__VA_ARGS__), __VA_ARGS__)

//0->loop forever
static int __bsp_can_send(int argc, ...)
{
	const can_msg_t *msg;
	va_list args;
	va_start(args, argc);

	msg = (const can_msg_t *) va_arg(args, const can_msg_t *);
	int timeout_ms = (argc > 1) ? va_arg(args, int) : 0;
	time_t deadline = time_get(timeout_ms);

	while(bsp_can->send(msg)) {
		//wait until timeout_ms expired
		if(timeout_ms > 0) {
			if(time_left(deadline) < 0)
				break;
		}

		//do not wait
		if(timeout_ms < 0)
			break;
	}

	va_end(args);
	return 0;
}

static int bsp_can_on_ping_timeout(void)
{
	slot_flags.lost = 1;
	slot_on_status_change();
	led_y(LED_R);
	return 0;
}

static int bsp_can_on_ping(void)
{
	slot_flags.lost = 0;
	slot_on_status_change();
	led_n(LED_R);
	if(slot_nr) {
		bsp_rpt_misc.id  = CAN_ID(CAN_RPT_PING, slot_nr, 0);
		bsp_rpt_misc.dlc = sizeof(can_rpt_ping_t);
		#define ack_ping ((can_rpt_ping_t *)(bsp_rpt_misc.data))
		ack_ping->ecode = sys_ecode;
		bsp_can_send(&bsp_rpt_misc);
	}
	sys_alarm(CAN_PING_TIMEOUT_MS, bsp_can_on_ping_timeout);
	return 0;
}

static int bsp_can_on_identify(const void *p)
{
	int requester = (int) p;
	int mine = 0;

	if(requester == 0) {
		slot_change_slot_nr(0);
	}

	if(slot_nr <= 0) {
		mine = gpio_get("HAND_L");
		if(mine) {
			slot_change_slot_nr(requester + 1);
			bsp_rpt_misc.id  = CAN_ID(CAN_CMD_IDNT, slot_nr, 0);
			bsp_rpt_misc.dlc = 0;
			bsp_can_send(&bsp_rpt_misc);
		}
	}

	gpio_set("HAND_R", mine ? 1 : 0);
	return 0;
}

static int bsp_can_cnsl_on_tx(const void *data, int bytes)
{
	bsp_rpt_cnsl.dlc = bytes;
	memcpy(bsp_rpt_cnsl.data, data, bytes);
	bsp_can_send(&bsp_rpt_cnsl);
	return 0;
}

void bsp_can_on_can_rx_isr(const can_bus_t *canx, can_msg_t *msg)
{
	int err = IRT_E_SLOT_PARA;
	int cmd = CAN_MSG(msg->id);
	int src = CAN_SRC(msg->id);
	int dst = CAN_DST(msg->id);

	switch(cmd) {
	case CAN_CMD_PING:
		sys_alarm(0, bsp_can_on_ping);
		break;
	case CAN_CMD_MODE:
		sys_verify(msg->dlc == 1);
		err = IRT_E_SLOT_MODE;
		sys_verify(!slot_mode(msg->data[0]));
		break;
	case CAN_CMD_EXEC:
		sys_verify((msg->dlc % sizeof(irt_instr_t)) == 0);
		err = IRT_E_SLOT_EXEC;
		slot_instr_last.word = *((uint32_t *) &msg->data[0]);
		sys_verify(!slot_exec(&slot_instr_last));
		if(msg->dlc > sizeof(irt_instr_t)) {
			slot_instr_last.word = *((uint32_t *) &msg->data[4]);
			sys_verify(!slot_exec(&slot_instr_last));
		}
		break;
	case CAN_CMD_INIT:
		slot_mode(IRT_MODE_OFF);
		slot_flags.srst = 1;
		break;
	case CAN_CMD_IDNT:
		sys_verify(msg->dlc == 0);
		sys_alarm_ex(10, bsp_can_on_identify, (const void *) src);
		break;
	case CAN_CMD_CNSL:
		sys_verify(dst == slot_nr);
		bsp_rpt_cnsl.id = CAN_ID(CAN_RPT_CNSL, slot_nr, src);
		console_fifo_fill(&bsp_can_cnsl->fifo, msg->data, msg->dlc);
		break;
	default:
		break;
	}

	err = 0;
error:
	if(err) slot_error(err);
	return;
}

static int bsp_can_config(void)
{
	can_filter_t filter_list[] = {
		{.cid = CAN_ID(CAN_CMD_PING, 0, 0)      , .msk = CAN_CMD_MSK | CAN_DST_MSK}, //cmds to all
		{.cid = CAN_ID(CAN_CMD_PING, 0, slot_nr), .msk = CAN_CMD_MSK | CAN_DST_MSK}, //cmds to me
	};

	int filter_size = sizeof(filter_list)/sizeof(filter_list[0]);
	if(slot_nr <= 0) filter_size --; //do not response CAN_CMD_CNSL
	return bsp_can->filt(filter_list, filter_size);
}

void bsp_can_init(void)
{
	bsp_idnt_timer = 0;
	memset(&bsp_rpt_misc, 0x00, sizeof(can_msg_t));
	memset(&bsp_rpt_cnsl, 0x00, sizeof(can_msg_t));

	//note: ucpd2 ccx are shared with canfd_tx/rx
	LL_SYSCFG_DisableDBATT(LL_SYSCFG_UCPD2_STROBE);

	can_cmd = bsp_can;
	can_cfg_t cfg = CAN_CFG_DEF;
	cfg.baud = CAN_BAUD;
	bsp_can->init(&cfg);
	bsp_can_config();

	//cnsl init
	cmd_opt_prefix("sltx");
	bsp_can->ioctl(CAN_IOCTL_ISR_RX0, bsp_can_on_can_rx_isr);
	bsp_can_cnsl = console_register_can(bsp_can_cnsl_on_tx, "CAN");
	shell_register_can(bsp_can_cnsl);
	sys_alarm(CAN_PING_TIMEOUT_MS, bsp_can_on_ping_timeout);
}

void bsp_can_update(void)
{
	//slot_nr monitor
	if(slot_nr) bsp_idnt_timer = 0;
	else {
		if(!bsp_idnt_timer) bsp_idnt_timer = time_get(CAN_PING_MS);
		if(time_left(bsp_idnt_timer) < 0) {
			bsp_idnt_timer = time_get(CAN_PING_MS);

			bsp_rpt_misc.id  = CAN_ID(CAN_RPT_IDNT, 0, 0);
			bsp_rpt_misc.dlc = 0; //to avoid data conflict, dlc must be 0
			bsp_can_send(&bsp_rpt_misc, 10);
		}
	}
}

void bsp_can_on_slot_nr_change(void)
{
	bsp_can_config();
	cmd_opt_prefix(_xstr("slt%d", slot_nr));
}