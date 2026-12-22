/**
 *  2022-07-20 miaofng initial version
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
#include "bcmio.h"
#include <string.h>
#include "common/circbuf.h"

#define EXEC_IN_ISR 0

int bcmio_idx;
static can_msg_t bcm_msg_rpt;
static can_msg_t bcm_msg_ack;
#define bcm_rpt ((bcmiox_rpt_t *)(bcm_msg_rpt.data))
static __nvm int bcm_probe_offset = 0;
static __nvm int bcm_relay_offset = 0;
static time_t bcm_timer;
static bcm_instr_t bcm_instr_last = {.code = BCM_CODE_INVALID}; //only for debug purpose

#if EXEC_IN_ISR == 1
#else
static circbuf_t bcm_instr_q;
#endif

//for shell use
static char bcm_prompt[16];
static char bcm_prefix[8];

static cnsl_fifo_t bcm_cnsl_can = {
	.rx_fifo_sz = 256,
	.tx_fifo_sz = 8,
	.tx_timeout_ms = 10,
};

static int bcm_execute(const bcm_instr_t *instr);

#define BCM_UPDATE_IDX_T_MS 1000
static int bcm_on_update_idx(void)
{
	int idx = bsp_get_idx();
	if(idx != bcmio_idx) {
		bcmio_idx = idx;
		bsp_cfg_can();

		//init glvars
		bcm_msg_rpt.id = CAN_ID_RPT;
		bcm_msg_ack.id = CAN_ID_ACK;

		printf("\n");
		printf(ANSI_FONT_WARN);
		printf("%16s = %d\n", "bcmio_idx", bcmio_idx);
		printf("%16s = 0x%03X\n", "can_id_rpt", bcm_msg_rpt.id);
		printf(ANSI_FONT_DEF);

		sprintf(bcm_prompt, "BCMIO%d# ", bcmio_idx);
		sprintf(bcm_prefix, "iox%d_", bcmio_idx);
		shell_prompt(NULL, bcm_prompt);
		cmd_opt_prefix(bcm_prefix);
	}

	return BCM_UPDATE_IDX_T_MS;
}

static int bcm_on_ping_timeout(void);
static int bcm_on_ping(can_msg_t *msg)
{
	led_off(LED_ERR);
	while(bsp_can->send(&bcm_msg_rpt));
	sys_alarm(BCM_PING_TIMEOUT_MS, bcm_on_ping_timeout);
	return 0;
}

static int bcm_on_ping_timeout(void)
{
	led_on(LED_ERR);
	return 0;
}

static int bcm_on_cnsl_cmd(can_msg_t *msg)
{
	buf_push(&bcm_cnsl_can.rx_fifo, msg->data, msg->dlc);
	return 0;
}

static int bcm_on_cnsl_ack(const uint8_t *data, int bytes)
{
	bcm_msg_ack.dlc = bytes;
	memcpy(bcm_msg_ack.data, data, bytes);
	while(bsp_can->send(&bcm_msg_ack));
	return 0;
}

#if EXEC_IN_ISR == 1
static void bcm_on_execute(can_msg_t *msg)
{
	bcm_instr_t *instr = (bcm_instr_t *) msg->data;
	if(msg->dlc >= 4) bcm_execute(&instr[0]);
	if(msg->dlc >= 8) bcm_execute(&instr[1]);
}
#else
static int bcm_on_execute(void)
{
	bcm_instr_t instr;
	sys_irq_state_t irq_state1 = sys_irq_save();
	while(1) {
		buf_pop(&bcm_instr_q, &instr, sizeof(instr));
		bcm_execute(&instr);
		int bytes = buf_size(&bcm_instr_q);
		if(bytes < sizeof(bcm_instr_t))
			break;
	}
	sys_irq_restore(irq_state1);
	bsp_execute();
}
#endif

static int bcm_clear_all(void)
{
	bsp_clear_all();
	bsp_execute();
	return 0;
}

void bcm_on_can_rx_isr(const can_bus_t *canx, can_msg_t *msg)
{
	switch(msg->id) {
	case CAN_ID_PING:
		if((msg->dlc == 0) || (msg->data[0] == bcmio_idx)) {
			bcm_on_ping(msg);
		}
		break;
	case CAN_ID_EXEC:
		if(bcmio_idx != BCM_IDX_MXC) { //mxc will not response to CAN_ID_EXEC
#if EXEC_IN_ISR == 1
			bcm_on_execute(msg);
#else
			buf_push(&bcm_instr_q, msg->data, msg->dlc);
			/*maybe two successive can exec frame*/
			sys_alarm(20, bcm_on_execute);
#endif
		}
		break;
	case CAN_ID_XALL:
	case CAN_ID_ESTOP:
#if EXEC_IN_ISR == 1
		bsp_clear_all();
		bsp_execute();
#else
		sys_alarm(0, bcm_clear_all);
#endif
		break;
	default:
		if(msg->id == CAN_ID_CMD) {
			bcm_on_cnsl_cmd(msg);
		}
		break;
	}
}

static void bcm_init(void)
{
	bcm_timer = time_get(1000);
	memset(&bcm_msg_rpt, 0x00, sizeof(bcm_msg_rpt));
	bcm_msg_rpt.dlc = sizeof(bcmiox_rpt_t);
	bcm_rpt->uuid = sys_uuid();
	bcm_rpt->nr_of_ch = bsp_nr_of_row;
	bcm_rpt->nr_of_probe = bsp_nr_of_row + bsp_nr_of_bus;

#if EXEC_IN_ISR == 1
#else
	buf_init(&bcm_instr_q, 4*32);
#endif

	//forced update
	bcmio_idx = -1;
	bcm_on_update_idx();
	sys_alarm(BCM_UPDATE_IDX_T_MS, bcm_on_update_idx);

	sys_alarm(BCM_PING_TIMEOUT_MS, bcm_on_ping_timeout);
	bsp_can->ioctl(CAN_IOCTL_ISR_RX0, bcm_on_can_rx_isr);

	bcm_cnsl_can.tx = bcm_on_cnsl_ack;
	console_t *console = console_register_fifo(&bcm_cnsl_can, "CAN");
	shell_register_ex(console, bcm_cnsl_can.rx_fifo_sz, bcm_cnsl_can.rx_fifo_sz, SHELL_CONFIG_MUTE);

	printf("%16s = %d\n", "probe_offset", bcm_probe_offset);
	printf("%16s = %d\n", "relay_offset", bcm_relay_offset);
}

static void bcm_update(void)
{
}

int main(void)
{
	sys_init();
	//shell_mute(NULL);
	bsp_init();
	bcm_init();
	__enable_interrupt();
	while(1) {
		sys_update();
		bsp_update();
		bcm_update();
	}
}

//range: [start, end), return n relays acted
int bcm_probe(int start, int end)
{
	int nrelays = 0;
	sys_verify(start <= end);
	start -= bcm_probe_offset;
	end   -= bcm_probe_offset;

	#define nprobe (bsp_nr_of_row +  bsp_nr_of_bus)

	start = start < 0 ? 0 : start;
	end = end > nprobe ? nprobe : end;
	bsp_clear_all();
	for(int idx = start; idx < end; idx ++) {
		if(!bsp_switch(idx, 1)) nrelays += 1;
		else break;
	}

	bsp_execute();
error:
	return nrelays;
}

//range: [start, end), return n relays acted
int bcm_switch(int start, int end, int yes)
{
	int nrelays = 0;
	sys_verify(start <= end);

	if(bcmio_idx != BCM_IDX_MXC) {
		start -= bcm_relay_offset;
		end   -= bcm_relay_offset;
	}

	#define nprobe (bsp_nr_of_row +  bsp_nr_of_bus)

	start = start < 0 ? 0 : start;
	end = end > bsp_nr_of_row ? bsp_nr_of_row : end;
	for(int idx = start; idx < end; idx ++) {
		if(!bsp_switch(idx, yes)) nrelays += 1;
		else break;
	}
error:
	return nrelays;
}

static int bcm_execute(const bcm_instr_t *instr)
{
	int ecode = -1;
	int nrelays = 0;

	bcm_instr_last.word = instr->word;
	sys_verify(!bcm_instr_check(instr));

	switch(instr->code) {
	case BCM_CODE_P:
		nrelays = bcm_probe(instr->from, instr->tail);
		break;
	case BCM_CODE_A: //output with asense
	case BCM_CODE_K: //output with ksense
	case BCM_CODE_O: //output without sense
		if(instr->empt) bsp_clear_all_output();
		nrelays = bcm_switch(instr->from, instr->tail, 1);
		if(nrelays > 0) {
			if(instr->code == BCM_CODE_K) bsp_switch(BSP_IDX_XSN(0), 1);
			if(instr->code == BCM_CODE_A) bsp_switch(BSP_IDX_XSN(1), 1);
		}
		break;

	case BCM_CODE_I: //input
		if(instr->empt) bsp_clear_all_input();
		bcm_switch(instr->from, instr->tail, 1);
		break;

	case BCM_CODE_Y: //input or output
		if(instr->empt) bsp_clear_all();
		bcm_switch(instr->from, instr->tail, 1);
		break;
	case BCM_CODE_X: //input or output
		if(instr->empt) bsp_clear_all();
		else {
			if(instr->dest == BCM_DEST_A)
				bcm_switch(instr->from, instr->tail, 0);
			if(instr->dest == BCM_DEST_I)
				bsp_clear_all_input();
			if(instr->dest == BCM_DEST_O)
				bsp_clear_all_output();
		}
		break;
	default:
		sys_verify(1 == 0);
	}

	ecode = 0;
error:
	return ecode;
}

#include "shell/cmd.h"
static int cmd_bcm_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"bcm probe [start] end   [start, end)=y\n"
		"bcm pofst xx            config probe offset\n"
		"bcm rofst xx            config ch relay offset\n"
		"bcm exec A0;+K1;P0-40   exec instr\n"
		"bcm last                print last exec instr\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_PROBE,
		CMD_POFST,
		CMD_ROFST,
		CMD_EXEC,
		CMD_LAST,
	};

	const char *cmd_list[] = {"probe", "pofst", "rofst", "exec", "last"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_PROBE:
		{
			int end, start = 0;
			sys_verify(argc >= 3);
			sys_verify(!xtoi(argv[2], &end));
			if(argc > 3) {
				start = end;
				sys_verify(!xtoi(argv[3], &end));
			}

			sys_verify(end >= start);
			int nrelays = bcm_probe(start, end);
			printf("<+0, probe_relays=%d\n", nrelays);
			return 0;
		}
		break;

	case CMD_POFST:
		if(argc > 2) {
			int offset;
			sys_verify(!xtoi(argv[2], &offset));
			sys_verify(offset >= 0);
			if(offset != bcm_probe_offset) {
				bcm_probe_offset = offset;
				nvm_save();
			}
		}
		else {
			printf("<%+d, probe_offset=%d\n", bcm_probe_offset, bcm_probe_offset);
			return 0;
		}
		break;

	case CMD_ROFST:
		if(argc > 2) {
			int offset;
			sys_verify(!xtoi(argv[2], &offset));
			sys_verify(offset >= 0);
			if(offset != bcm_relay_offset) {
				bcm_relay_offset = offset;
				nvm_save();
			}
		}
		else {
			printf("<%+d, relay_offset=%d\n", bcm_relay_offset, bcm_relay_offset);
			return 0;
		}
		break;

	case CMD_EXEC:
		sys_verify(argc > 2);
		{
			bcm_instr_t instr;
			const char *next = argv[2];
			while(*next != '\0') {
				next = bcm_instr_parse(next, &instr);
				emsg = CMD_ERR_PARA;
				sys_verify(next != NULL);
				emsg = CMD_ERR_EXEC;
				sys_verify(!bcm_execute(&instr));
			}
			bsp_execute();
		}
		break;

	case CMD_LAST:
		printf("<+0, last_instr='%s'\n", bcm_instr_print(&bcm_instr_last));
		return 0;

	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_bcm = {"bcm", cmd_bcm_func, "bcm debug cmds"};
DECLARE_SHELL_CMD(cmd_bcm)
