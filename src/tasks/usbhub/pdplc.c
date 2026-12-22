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
#include <string.h>
#include "common/circbuf.h"
#include "ulp/console.h"
#include "pdplc.h"

#define WITH_INSTR_FOWARDING_SOCKETS 1

static plc_status_t plc_status;
int can_idx = CAN_IDX_PLC;
static int plc_id_sql = 0;
static int plc_slot = 0; //range: 1-16

//for failsafe purpose, useful only when ridx identify fail
static __nvm int plc_slot_nvm = 0; //range: 1-16

static can_msg_t plc_txmsg;
//static can_msg_t plc_rxmsg_ack_ping[NR_OF_CARDS];
static can_msg_t plc_rxmsg_ack_gpio_aux;
static can_msg_t plc_rxmsg_ack_gpio_iox;
static uint32_t plc_eslave = 0;
static time_t plc_timers[NR_OF_CARDS]; //for card lost detection
#define card_is_active(idx) \
	(plc_timers[idx] && (time_left(plc_timers[idx]) > 0))

static can_cmd_mode_t plc_req_mode_para;

static char plc_jig_name[9] = ""; //plcctrl fetched it from jig

const sys_emsg_t sys_emsg_list[] = {
	{PDERR_LOST,        "LOST"},
	{PDERR_ESTP,        "ESTOP"},
	{PDERR_SLAVE,       "SLAVE_HAS_ERR"},
	{PDERR_AUX,         "AUX"},

	//end of list
	{PDERR_OK,          "OK"},
};

#if WITH_INSTR_FOWARDING_SOCKETS == 1
static cnsl_net_t *plc_net_cnsl;
static cnsl_can_t *plc_sig_cnsl;
#endif

//response to cmdline from can bus
static cnsl_can_t *plc_can_cnsl = NULL;
static circbuf_t plc_data_fm_can; //shared by slt/plc

static void plc_on_test_status_change(void);
static int plc_error(int ecode, int yes);

static int plc_set_ip_addr(int slot)
{
	int ecode = -1;
	ip_addr_t ip_addr;
	uint8_t *p = (uint8_t *)&ip_addr;

	net_set_ip_addr(NULL);
	struct netif *netif = netif_find(NETIF_NAME_DEFAULT);
	sys_verify(netif != NULL);
	ip_addr_copy(ip_addr, netif->ip_addr);
	p[3] += slot;
	netif_set_ipaddr(netif, &ip_addr);
error:
	return ecode;
}

static void plc_dump_status(void *str, int sz, const char *prefix)
{
	#define iox_rpt ((can_ack_gpio_t *)(plc_rxmsg_ack_gpio_iox.data))
	#define aux_rpt ((can_ack_gpio_t *)(plc_rxmsg_ack_gpio_aux.data))

	char *line = str;
	sprintf(line, "%s{"
			"'type':'%s', 'slot':%d, 'imag':'0x%08X%08X', "
			"'pcnt':%d, 'ccnt':%d, 'warn':%d, 'estop':%d, 'end':%d, 'ng':%d, 'uuid':'0x%08X', "
			"'sig':%d, 'iox':%d, 'aux':%d, 'cards':'0x%04X', 'ecard':'0x%04X', 'ecode':%d}",

		prefix ? prefix : "",
		plc_status.jig_is_ready ? plc_jig_name : "LOST", /*fixture name*/
		plc_slot,

		/*note: python support long int, but js do not support
		but it could process it 1st 32bit then 2nd 32bit*/
		aux_rpt->gpio, iox_rpt->gpio,

		plc_status.pcnt,   /*probe press counter*/
		plc_status.ccnt,   /*cable press counter*/
		cmd_wdt_is_timeout(), /*wdt timeout, py died?*/
		aux_rpt->estop,
		plc_status.test_end,  /*changed by cmd 'FDPLC'*/
		plc_status.test_ng,   /*changed by cmd 'FDPLC'*/
		plc_status.sn, //sys_uuid(),

		(plc_status.cards & (1 << CAN_IDX_SIG)) ? 1 : 0,
		(plc_status.cards & (1 << CAN_IDX_IOX)) ? 1 : 0,
		(plc_status.cards & (1 << CAN_IDX_AUX)) ? 1 : 0,
		plc_status.cards,
		plc_eslave,
		sys_ecode
	);
}

//report status to udp
static int plc_report_to_udp(void)
{
	memset(sys_line, 0x00, sizeof(sys_line));
	plc_dump_status(sys_line, sizeof(sys_line), NULL);

	int bytes = strlen(sys_line);
	net_broadcast(sys_line, bytes);
	return 0;
}

static int plc_can_send(void)
{
	int ecode = -1;
	time_t deadline = time_get(10);
	ecode = 0;
	while(time_left(deadline) > 0) {
		sys_verify(bsp_can->send(&plc_txmsg));
		//sys_update();
	}

	ecode = -1;
error:
	return ecode;
}

static void plc_ping(void)
{
	plc_txmsg.id  = CAN_CMD_PING;
	plc_txmsg.dlc = 0;
	plc_can_send();
}

void plc_can_request(int req, ...)
{
	va_list args;
	va_start(args, req);

	plc_txmsg.id  = CAN_ID_CMD(req, CAN_IDX_ALL);
	plc_txmsg.dlc = 0;

	switch(req) {
	case CAN_REQ_NAME:
	case CAN_REQ_UUID:
		break;
	case CAN_REQ_TEST:
		#define req_test ((can_cmd_test_t *)(plc_txmsg.data))
		req_test->sql_id = va_arg(args, int);
		plc_txmsg.dlc = sizeof(can_cmd_test_t);
		break;
	case CAN_REQ_CAPW:
		#define req_capw ((can_cmd_capw_t *)(plc_txmsg.data))
		req_capw->depth = va_arg(args, int);
		req_capw->dtms  = va_arg(args, int);
		plc_txmsg.dlc = sizeof(can_cmd_capw_t);
		break;
	default:
		sys_verify(1 == 0);
	}

	/*note: we can not ensure plc card has recv the request!!!
	requester should poll the plc status report*/
	plc_can_send();
error:
	va_end(args);
}

int pdiox_on_set(int idx, int yes)
{
	//process virtual gpio
	if(yes) {
		switch(idx) {
		case BSP_GPO_FCNG:
			//the same as cmd 'TEST FAIL'
			plc_status.test_ng  = 1;
			plc_status.test_end = 1;
			plc_on_test_status_change();
			break;
		case BSP_GPO_FCOK:
			//the same as cmd 'TEST PASS'
			plc_status.test_ng  = 0;
			plc_status.test_end = 1;
			plc_on_test_status_change();
			break;
		default:
			break;
		}
	}

	#define req_gpio ((can_cmd_gpio_t *)(plc_txmsg.data))
	plc_txmsg.id  = CAN_ID_CMD(CAN_REQ_GPIO, CAN_IDX_ALL);
	plc_txmsg.dlc = sizeof(can_cmd_gpio_t);
	req_gpio->idx = idx;
	req_gpio->yes = yes;
	return plc_can_send();
}

static int plc_on_estop(void)
{
	plc_error(PDERR_ESTP, 1);
	turn_off_all();
	return 0;
}

static int plc_on_mode(void)
{
	sys_irq_state_t irq_state1 = sys_irq_save();
	//power_set_mode(UUT_PMOD_OFF);
	power_set_mode((uut_power_mode_t) plc_req_mode_para.pmod);
	bsp_vll_set_volt(plc_req_mode_para.vlly);
	eload_set_input((const char *) plc_req_mode_para.inpt);
	sys_irq_restore(irq_state1);
	return 0;
}

//response to cmdline from can bus
static int plc_can_cnsl_on_rx(can_msg_t *msg)
{
	return plc_can_cnsl ? console_fifo_fill(
		&plc_can_cnsl->fifo,
		msg->data,
		msg->dlc
	) : -1;
}

static int plc_can_cnsl_on_tx(const void *data, int bytes)
{
	plc_txmsg.id  = CAN_ID_ACK(CAN_REQ_CNSL, can_idx);
	plc_txmsg.dlc = bytes;
	memcpy(plc_txmsg.data, data, bytes);
	plc_can_send();
	return 0;
}

//data foward between tcp <> can
static int plc_sig_cnsl_on_rx(can_msg_t *msg)
{
	return plc_sig_cnsl ? console_fifo_fill(
		&plc_sig_cnsl->fifo,
		msg->data,
		msg->dlc
	) : -1;
}

static int plc_sig_cnsl_on_tx(const void *data, int bytes)
{
	plc_txmsg.id  = CAN_ID_CMD(CAN_REQ_CNSL2, CAN_IDX_SIG);
	plc_txmsg.dlc = bytes;
	memcpy(plc_txmsg.data, data, bytes);
	plc_can_send();
	return 0;
}

void plc_on_can_rx_isr(const can_bus_t *canx, can_msg_t *can_msg)
{
	int cmd = CAN_CMD(can_msg->id);
	int slt = CAN_IDX(can_msg->id);
	switch(cmd) {
	case CAN_CMD_ESTP:
		sys_alarm(0, plc_on_estop);
		break;
	case CAN_CMD_MODE:
		memcpy(&plc_req_mode_para, can_msg->data, sizeof(can_cmd_mode_t));
		sys_alarm(0, plc_on_mode);
		break;

	case CAN_ACK_NAME:
		memset(plc_jig_name, 0x00, sizeof(plc_jig_name));
		memcpy(plc_jig_name, can_msg->data, can_msg->dlc);
		plc_status.jig_is_ready = 1;
		break;
	case CAN_ACK_PING:
		//memcpy(&plc_rxmsg_ack_ping[slt], can_msg, sizeof(can_msg_t));
		#define ack_ping ((can_ack_ping_t *)(can_msg->data))
		if(ack_ping->ecode) plc_eslave |= (1 << slt);
		else  plc_eslave &= ~(1 << slt);
		plc_timers[slt] = time_get(CAN_RPT_TIMEOUT_MS);
		break;
	case CAN_ACK_PCNT:
		{
			int pressed[2];
			memcpy(&pressed, can_msg->data, sizeof(pressed));
			plc_status.pcnt = pressed[0];
			plc_status.ccnt = pressed[1];
		}
		break;
	case CAN_ACK_UUID:
		sys_verify(slt == CAN_IDX_SIG);
		{
			unsigned uuid;
			memcpy(&uuid, can_msg->data, sizeof(uuid));
			plc_status.sn = uuid;
		}
		break;
	case CAN_ACK_GPIO:
		sys_verify(can_msg->dlc == sizeof(can_ack_gpio_t));
		if(slt == CAN_IDX_AUX) {
			memcpy(&plc_rxmsg_ack_gpio_aux, can_msg, sizeof(can_msg_t));
			pdiox_on_rpt_aux(&plc_rxmsg_ack_gpio_aux);
		}
		if(slt == CAN_IDX_IOX) {
			memcpy(&plc_rxmsg_ack_gpio_iox, can_msg, sizeof(can_msg_t));
			pdiox_on_rpt_iox(&plc_rxmsg_ack_gpio_iox);
		}
		sys_alarm(0, plc_report_to_udp);
		break;

	case CAN_CMD_CNSL:
		//used by self can console to rx new cmd fm sig card
		sys_verify(slt == can_idx);
		plc_can_cnsl_on_rx(can_msg);
		break;

	case CAN_ACK_CNSL:
		//reply by xxx card can console
		buf_push(&plc_data_fm_can, can_msg->data, can_msg->dlc);
		break;

	case CAN_ACK_CNSL2:
		//reply by sig card aux console
		plc_sig_cnsl_on_rx(can_msg);
		break;

	default:
		break;
	}

error:
	return;
}

static int plc_update_slot(void) {
	int slot = bsp_get_slot();
	if((slot == 0) && (plc_slot_nvm > 0)) slot = plc_slot_nvm;
	if(slot != plc_slot) {
		plc_slot = slot;
		plc_set_ip_addr(plc_slot);
	}
	return 0;
}

static int plc_on_tick(void)
{
	if(card_is_active(CAN_IDX_SIG)) {
		if(!plc_status.jig_is_ready) {
			plc_can_request(CAN_REQ_NAME);
			plc_can_request(CAN_REQ_UUID);
		}
	}

	if(!plc_slot) {
		plc_update_slot();
	}

	plc_ping();
	plc_report_to_udp();
	return CAN_PING_MS;
}

void turn_off_all(void)
{
	//turn off the uut power
	power_set_mode(UUT_PMOD_OFF);

	plc_txmsg.id  = CAN_CMD_XALL;
	plc_txmsg.dlc = 0;
	plc_can_send();
}

static void plc_on_test_status_change(void)
{
	if(!plc_status.test_end) led_f(LED_EXT_Y);
	else {
		if(plc_status.test_ng) led_y(LED_EXT_R);
		else led_y(LED_EXT_G);
	}
}

static int plc_forward_cmd_to_aux(const char *cmdline, int bytes)
{
	int left = bytes;
	int sent = 0;

	while(left > 0) {
		plc_txmsg.dlc = (left > 8) ? 8 : left;
		plc_txmsg.id = CAN_ID_CMD(CAN_REQ_CNSL, CAN_IDX_AUX);
		memcpy(plc_txmsg.data, &cmdline[sent], plc_txmsg.dlc);
		plc_can_send();

		left -= plc_txmsg.dlc;
		sent += plc_txmsg.dlc;
	}
	return 0;
}

static int plc_forward_cmd_to_sig(const char *cmdline, int bytes)
{
	int left = bytes;
	int sent = 0;

	while(left > 0) {
		plc_txmsg.dlc = (left > 8) ? 8 : left;
		plc_txmsg.id = CAN_ID_CMD(CAN_REQ_CNSL, CAN_IDX_SIG);
		memcpy(plc_txmsg.data, &cmdline[sent], plc_txmsg.dlc);
		plc_can_send();

		left -= plc_txmsg.dlc;
		sent += plc_txmsg.dlc;
	}
	return 0;
}

static int plc_forward_cmd_to_iox(const char *cmdline, int bytes)
{
	int left = bytes;
	int sent = 0;

	while(left > 0) {
		plc_txmsg.dlc = (left > 8) ? 8 : left;
		plc_txmsg.id = CAN_ID_CMD(CAN_REQ_CNSL, CAN_IDX_IOX);
		memcpy(plc_txmsg.data, &cmdline[sent], plc_txmsg.dlc);
		plc_can_send();

		left -= plc_txmsg.dlc;
		sent += plc_txmsg.dlc;
	}
	return 0;
}

static int plc_forward_cmd_to_trap1(const char *cmdline, int bytes)
{
	int left = bytes;
	int sent = 0;

	while(left > 0) {
		plc_txmsg.dlc = (left > 8) ? 8 : left;
		plc_txmsg.id = CAN_ID_CMD(CAN_REQ_CNSL, CAN_IDX_1);
		memcpy(plc_txmsg.data, &cmdline[sent], plc_txmsg.dlc);
		plc_can_send();

		left -= plc_txmsg.dlc;
		sent += plc_txmsg.dlc;
	}
	return 0;
}

static int plc_forward_cmd_to_trap2(const char *cmdline, int bytes)
{
	int left = bytes;
	int sent = 0;

	while(left > 0) {
		plc_txmsg.dlc = (left > 8) ? 8 : left;
		plc_txmsg.id = CAN_ID_CMD(CAN_REQ_CNSL, CAN_IDX_2);
		memcpy(plc_txmsg.data, &cmdline[sent], plc_txmsg.dlc);
		plc_can_send();

		left -= plc_txmsg.dlc;
		sent += plc_txmsg.dlc;
	}
	return 0;
}

static int plc_forward_cmd_to_trap3(const char *cmdline, int bytes)
{
	int left = bytes;
	int sent = 0;

	while(left > 0) {
		plc_txmsg.dlc = (left > 8) ? 8 : left;
		plc_txmsg.id = CAN_ID_CMD(CAN_REQ_CNSL, CAN_IDX_3);
		memcpy(plc_txmsg.data, &cmdline[sent], plc_txmsg.dlc);
		plc_can_send();

		left -= plc_txmsg.dlc;
		sent += plc_txmsg.dlc;
	}
	return 0;
}

static void plc_init(void)
{
	sys_emsg = NULL; //force to use sys_emsg_list
	if(nvm_is_null()) {
		plc_slot_nvm = 0;
	}

	memset(&plc_txmsg, 0x00, sizeof(plc_txmsg));
	plc_id_sql = 0;
	memset(&plc_status, 0x00, sizeof(plc_status));
	plc_status.test_end = 1;
	plc_status.new_frame_can = 1;
	plc_on_test_status_change();

	/*test by cmd 'plc_GPIO LIST': when buf@plc_data_fm_can=512,
	overflow occurs! changed it to 1024, problem solved
	*/
	buf_init(&plc_data_fm_can, 1024);

	//cnsl init
	cmd_opt_prefix("plc_");
	bsp_can->ioctl(CAN_IOCTL_ISR_RX0, plc_on_can_rx_isr);

	cmd_forward("aux_", plc_forward_cmd_to_aux);
	cmd_forward("sig_", plc_forward_cmd_to_sig);
	cmd_forward("iox_", plc_forward_cmd_to_iox);

	cmd_forward("@trp1_", plc_forward_cmd_to_trap1);
	cmd_forward("@trp2_", plc_forward_cmd_to_trap2);
	cmd_forward("@trp3_", plc_forward_cmd_to_trap3);

	//memset(plc_rxmsg_ack_ping, 0x00, sizeof(plc_rxmsg_ack_ping));
	memset(plc_timers, 0x00, sizeof(plc_timers));
	sys_alarm(CAN_PING_MS, plc_on_tick);

	plc_can_cnsl = console_register_can(plc_can_cnsl_on_tx, "CAN");
	shell_register_can(plc_can_cnsl);
#if WITH_INSTR_FOWARDING_SOCKETS == 1
	plc_sig_cnsl = console_register_can(plc_sig_cnsl_on_tx, "CAN_SIG");
	plc_net_cnsl = console_register_net(TCP_PORT_SIG, "TCP_SIG");
	console_bridge(plc_sig_cnsl->console, plc_net_cnsl->console);
#endif

	turn_off_all();
}

static int plc_sig_cnsl_rx_frame_timeout(void)
{
	plc_status.new_frame_can = 1;
	return 0;
}

static void dump_can_data(void)
{
	int bytes;
	char *buffer = NULL;

	sys_irq_state_t irq_state2 = sys_irq_save();
	bytes = buf_size(&plc_data_fm_can);
	sys_irq_restore(irq_state2);
	sys_verify(bytes > 0);
	sys_alarm(100, plc_sig_cnsl_rx_frame_timeout);
	if(!shell_is_muted(NULL)) {
		if(plc_status.new_frame_can) {
			plc_status.new_frame_can = 0;
			printf("\n$");
		}
	}

	sys_irq_state_t irq_state3 = sys_irq_save();
	bytes = buf_pop(&plc_data_fm_can, sys_line, sizeof(sys_line));
	sys_irq_restore(irq_state3);

	for(int i = 0; i < bytes; i ++) {
		console_putchar(sys_line[i]);
		if(buffer[i] == '\n') {
			if(!shell_is_muted(NULL)) {
				printf("$");
			}
		}
	}

error:
	if(buffer) sys_free(buffer);
	return;
}

static int plc_scan_cards_status(int *active_card_mask)
{
	int mask = 0;
	int nr_of_active_cards = 0;
	for(int i = 0; i < NR_OF_CARDS; i ++) {
		if(card_is_active(i)) {
			mask |= 1 << i;
			nr_of_active_cards ++;
		}
	}

	*active_card_mask = mask;
	return nr_of_active_cards;
}

static int plc_error_clear(void)
{
	sys_ecode = 0;
	led_off(LED_ERR);
	return 0;
}

/*yes = 0 is used to clear the error*/
static int plc_error(int ecode, int yes)
{
	if(yes) {
		if(ecode > sys_ecode) {
			sys_ecode = ecode;
			led_on(LED_ERR);
		}
		sys_alarm(1000, plc_error_clear);
	}
	else {
		if(sys_ecode == ecode) {
			sys_ecode = 0;
			led_off(LED_ERR);
		}
	}

	return 0;
}

static void plc_update(void)
{
	//plc_key_update();
	uint32_t cards;
	plc_scan_cards_status(&cards);
	plc_status.cards = cards;
	if(!(cards & (1 << CAN_IDX_SIG))) {
		plc_status.jig_is_ready = 0;
	}

	plc_error(PDERR_AUX, !(cards & (1 << CAN_IDX_AUX)));
	plc_error(PDERR_SLAVE, plc_eslave);

	//forwarding data from cards(can bus) to console
	dump_can_data();
}

int main(void)
{
	sys_init();
	bsp_init();
	plc_init();
	pwr_init();
	__enable_interrupt();
	printf(ANSI_FONT_MAGENTA);
	printf("note: pls use prefix 'aux/iox/trp[n]_' to access slave boards ..\n");
	printf("booted in %d mS\n", time_get(0));
	printf(ANSI_FONT_DEF);
	while(1) {
		sys_update();
		bsp_update();
		plc_update();
		pwr_update();
	}
}

#include "shell/cmd.h"
static int cmd_plc_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"plc list             list all cards is active or not\n"
		"plc poll             query the tester status(=udp report)\n"
		"plc gpio [xx yes]    change gpio dummy#xx status\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_LIST,
		CMD_POLL,
		CMD_GPIO,
	};

	const char *cmd_list[] = {"list", "poll", "gpio"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_LIST:
		{
			int cards, total = plc_scan_cards_status(&cards);
			printf("<+0, {'cards': '0x%04x', 'ecard':'0x%04x', 'total': %d, 'sig':%d, 'iox': %d, 'aux':%d}\n",
				cards,
				plc_eslave,
				total,
				cards & (1 << CAN_IDX_SIG) ? 1 : 0,
				cards & (1 << CAN_IDX_IOX) ? 1 : 0,
				cards & (1 << CAN_IDX_AUX) ? 1 : 0
			);
		}
		return 0;
	case CMD_POLL:
		{
			plc_dump_status(sys_line, sizeof(sys_line), "<+0, ");
			puts(sys_line);
			return 0;
		}
		break;
	case CMD_GPIO:
		if(argc > 3) {
			int idx, yes;
			sys_verify(!xtoi(argv[2], &idx));
			sys_verify((idx >= 0) && (idx < IOX_GPIO_NR));
			sys_verify(!xtoi(argv[3], &yes));
			emsg = CMD_ERR_EXEC;
			sys_verify(!pdiox_on_set(idx, yes));
		}
		else {
			shell_execute(NULL, "GPIO LIST DUMMY*");
			return 0;
		}
		break;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_plc = {"plc", cmd_plc_func, "plc debug cmds"};
DECLARE_SHELL_CMD(cmd_plc)

static int cmd_fdplc_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"FDPLC ID? [slt]        get/set slot(1-16) or 0 if not assigned\n"
		"FDPLC READY?           get mysql record id or -1\n"
		"FDPLC PASS             test passed\n"
		"FDPLC FAIL             test failed\n"
		"FDPLC TEST sql_id      change to rdy4test status\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_SLOT,
		CMD_RDY,
		CMD_PASS,
		CMD_FAIL,
		CMD_TEST, //set sql_id, to emulate can cmd
	};

	const char *cmd_list[] = {
		"ID?",
		"READY?",
		"PASS",
		"FAIL",
		"TEST", //to be called by pdhost
	};

	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_SLOT:
		//note: traditional slot are 0-15!!! now are 1-16
		if(argc > 2) {
			int slot;
			sys_verify(!xtoi(argv[2], &slot));
			sys_verify((slot >= 0) && (slot <= 16));
			plc_slot_nvm = slot;
			nvm_save();
			plc_update_slot();
			break;
		}
		else {
			plc_update_slot();
			int ridx = bsp_ridx;
			char unit = 'R';
			if(ridx > 1000) {ridx /= 1000; unit = 'K';}
			if(ridx > 1000) {ridx /= 1000; unit = 'M';}
			if(ridx > 1000) {ridx /= 1000; unit = 'G';}
			printf("<+0, {'slot':%d, 'ridx':'%d%c', 'failsafe':%d}\n",
				plc_slot,
				ridx,
				unit,
				plc_slot_nvm
			);
		}
		return 0;
	case CMD_RDY:
		{
			int sql_id = (plc_status.test_end) ? -1 : plc_id_sql;
			printf("<%+d, id_sql\n", sql_id);
			return 0;
		}
	case CMD_PASS:
		plc_status.test_ng  = 0;
		plc_status.test_end = 1;
		plc_on_test_status_change();
		break;
	case CMD_FAIL:
		plc_status.test_ng  = 1;
		plc_status.test_end = 1;
		plc_on_test_status_change();
		break;
	case CMD_TEST:
		{
			int sql_id = 0;
			sys_verify(argc >= 3);
			sys_verify(!xtoi(argv[2], &sql_id));

			//ensure not testing
			emsg = CMD_ERR_CNDS;
			sys_verify(plc_status.test_end);

			plc_id_sql = sql_id;
			plc_status.test_end = 0;
			plc_on_test_status_change();
		}
		break;
	default:
		sys_verify(1 == 0);
		break;
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
	return 0;
}

cmd_t cmd_fdplc = {"FDPLC", cmd_fdplc_func, "fdplc i/f commands"};
DECLARE_SHELL_CMD(cmd_fdplc)
