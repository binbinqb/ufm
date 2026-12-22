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
#include "lwip/udp.h"
#include "bcmctrl.h"
#include "bcm_instr.h"

#define WITH_INSTR_FOWARDING_SOCKETS 1

static console_t *bcm_cnsl_list[NR_OF_INSTR];
static circbuf_t bcm_data_fm_iox; //shared by iox/mxc/plc
static circbuf_t bcm_data_to_iox; //shared by iox/mxc/plc
static struct {
	uint32_t new_frame_aux : 1;
	uint32_t new_frame_iox : 1;
	uint32_t plc_is_ready  : 1;
	uint32_t mode_probe    : 1;
} bcm_flags;

static can_msg_t bcm_msg_cmd;
static can_msg_t bcm_rpts[NR_OF_CARDS];
static time_t bcm_timers[NR_OF_CARDS]; //for card lost detection
#define bcmplc_rpt ((bcmplc_rpt_t *)(bcm_rpts[BCM_IDX_PLC].data))
#define bcm_card_is_active(idx) \
	(bcm_timers[idx] && (time_left(bcm_timers[idx]) > 0))

static char bcm_jig_name[9] = ""; //bcmctrl fetched it from jig
static struct udp_pcb *bcm_pcb_udp = NULL;

typedef enum {
	BCM_STATE_INVALID,
	BCM_STATE_NORMAL,
	BCM_STATE_DEBUG,
	BCM_STATE_PROG_AUX1,
	BCM_STATE_PROG_AUX2,
	BCM_STATE_PROG_AUX3,
} bcm_state_t;

static const char *const bcm_state_names[] = {
	"INVALID",
	"NORMAL",
	"DEBUG",
	"PROG_AUX1",
	"PROG_AUX2",
	"PROG_AUX3",
};

static bcm_state_t bcm_state = BCM_STATE_INVALID; //exclude tempstate like KEY_PRESSED
static uint8_t bcm_slot __nvm;
#if 0
static char bcm_ip_addr_debug[] __nvm = "192.168.10.10";
#endif

static int bcm_set_ip_addr(int slot)
{
	int ecode = -1;
	ip_addr_t ip_addr;
	uint8_t *p = &ip_addr;

	net_set_ip_addr(NULL);
	struct netif *netif = netif_find(NETIF_NAME_DEFAULT);
	sys_verify(netif != NULL);
	ip_addr_copy(ip_addr, netif->ip_addr);
	p[3] += slot;
	netif_set_ipaddr(netif, &ip_addr);
error:
	return ecode;
}

static void bcm_mcux_boot_to_isp(const char *MCUx_BOOT)
{
	if(MCUx_BOOT) gpio_set(MCUx_BOOT, 1);
	gpio_set("MCUX_NRST", 1);
	mdelay(5);
	gpio_set("MCUX_NRST", 0);
	if(MCUx_BOOT) {
		mdelay(5);
		gpio_set(MCUx_BOOT, 0);
	}
}

static void bcm_state_switch(int key_pressed_ms)
{
	static int key_pressed_ms_last = 0;
	#define KEY_DBUG_MS 1000  //hold the boot key > 1s
	#define KEY_PROG_MS 4000  //hold the boot key > 4s

	#define KEY_EVENT_PRES ((key_pressed_ms_last <= 0          ) && (key_pressed_ms > 0          ))
	#define KEY_EVENT_DBUG ((key_pressed_ms_last <= KEY_DBUG_MS) && (key_pressed_ms > KEY_DBUG_MS))
	#define KEY_EVENT_PROG ((key_pressed_ms_last <= KEY_PROG_MS) && (key_pressed_ms > KEY_PROG_MS))
	#define KEY_EVENT_RELS ((key_pressed_ms_last >  0          ) && (key_pressed_ms <=          0))

	//do state tranfer
	bcm_state_t new_state = bcm_state;
	switch(bcm_state) {
	case BCM_STATE_NORMAL:
		if(KEY_EVENT_DBUG) new_state = BCM_STATE_DEBUG;
		break;
	case BCM_STATE_DEBUG:
		if(KEY_EVENT_PRES) new_state = BCM_STATE_NORMAL;
		if(KEY_EVENT_PROG) new_state = BCM_STATE_PROG_AUX1;
		break;
	case BCM_STATE_PROG_AUX1:
		if(KEY_EVENT_PRES) bcm_mcux_boot_to_isp("MCU1_BOOT");
		if(KEY_EVENT_DBUG) new_state = BCM_STATE_PROG_AUX2;
		if(KEY_EVENT_PROG) new_state = BCM_STATE_NORMAL;
		break;
	case BCM_STATE_PROG_AUX2:
		if(KEY_EVENT_PRES) bcm_mcux_boot_to_isp("MCU2_BOOT");
		if(KEY_EVENT_DBUG) new_state = BCM_STATE_PROG_AUX3;
		if(KEY_EVENT_PROG) new_state = BCM_STATE_NORMAL;
		break;
	case BCM_STATE_PROG_AUX3:
		if(KEY_EVENT_PRES) bcm_mcux_boot_to_isp("MCU3_BOOT");
		if(KEY_EVENT_DBUG) new_state = BCM_STATE_PROG_AUX1;
		if(KEY_EVENT_PROG) new_state = BCM_STATE_NORMAL;
		break;
	default:
		new_state = BCM_STATE_NORMAL;
		break;
	}

	//do state change now!
	sys_verify(new_state != bcm_state);
	switch(new_state) {
	case BCM_STATE_NORMAL:
		led_f(LED_EXT_G);
		led_n(LED_EXT_R);
		if((bcm_state >= BCM_STATE_PROG_AUX1) && (bcm_state <= BCM_STATE_PROG_AUX3))
			bcm_mcux_boot_to_isp(NULL);
		#if 0
		net_set_ip_addr(NULL); //restore
		#endif
		bcm_set_ip_addr(bcm_slot);
		break;
	case BCM_STATE_DEBUG:
		led_y(LED_EXT_G);
		led_n(LED_EXT_R);
		bcm_turn_off_all();
		#if 0
		net_set_ip_addr(bcm_ip_addr_debug);
		#endif
		bcm_set_ip_addr(0);
		break;
	case BCM_STATE_PROG_AUX1:
		led_y(LED_EXT_R);
		led_n(LED_EXT_G);
		bcm_mcux_boot_to_isp("MCU1_BOOT");
		break;
	case BCM_STATE_PROG_AUX2:
		led_y(LED_EXT_R);
		led_y(LED_EXT_G);
		bcm_mcux_boot_to_isp("MCU2_BOOT");
		break;
	case BCM_STATE_PROG_AUX3:
		led_y(LED_EXT_R);
		led_f(LED_EXT_G);
		bcm_mcux_boot_to_isp("MCU3_BOOT");
		break;
	default:
		sys_assert(1 == 0);
	}

	bcm_state = new_state;
error:
	key_pressed_ms_last = key_pressed_ms;
	return;
}

static void bcm_key_update(void)
{
	int pressed_ms = bsp_key_is_pressed();
	bcm_state_switch(pressed_ms);
}

int bcm_on_set_gpio_PROBEx(int gpio, int yes)
{
	int ecode = 0;
	if(!bcm_flags.mode_probe) {
		ecode = GPIO_ECND;
	}
	return ecode;
}

static void bcm_dump_iox_rpt(void *str, bcmiox_rpt_t *rpt)
{
	char *line = str;
	sys_irq_state_t irq_state1 = sys_irq_save();
	sprintf(line, "{'uuid': '0x%08x', 'n_ch': %d, 'n_ch_probe': %d}",
		rpt->uuid,
		rpt->nr_of_ch,
		rpt->nr_of_probe
	);
	sys_irq_restore(irq_state1);
}

static void bcm_dump_plc_rpt(void *str, bcmplc_rpt_t *rpt)
{
	char *line = str;
	sys_irq_state_t irq_state2 = sys_irq_save();
	sprintf(line, "{'type':'%s', 'slot':%d, 'imag':'0x%08X', 'push':%d, 'warn':%d, 'estop':%d, 'end':%d, 'ng':%d, 'state':'%s', 'uuid':'0x%08X'}",
		bcm_flags.plc_is_ready ? bcm_jig_name : "LOST",
		bcm_slot, //rpt->slot,
		rpt->image,
		rpt->pressed,
		rpt->has_warn,
		rpt->estop,
		rpt->test_end,
		rpt->test_ng,
		bcm_state_names[bcm_state],
		sys_uuid()
	);
	sys_irq_restore(irq_state2);
}

static void bcm_ping(void)
{
	bcm_msg_cmd.id  = CAN_ID_PING;
	bcm_msg_cmd.dlc = 0;
	bsp_can->send(&bcm_msg_cmd);
}

/*cmdline := X;A0;+K1;P0-40...*/
static int bcm_exec(const char *cmdline)
{
	int ecode = -1;

	const char *next = cmdline;
	bcm_instr_t *instr = (bcm_instr_t *) bcm_msg_cmd.data;
	bcm_msg_cmd.id  = CAN_ID_EXEC;
	bcm_msg_cmd.dlc = 0;

	sys_verify(cmdline != NULL);
	while(*next != '\0') {
		next = bcm_instr_parse(next,
			(bcm_msg_cmd.dlc == 0) ? instr : (instr + 1)
		);
		sys_verify(next != NULL);
		bcm_msg_cmd.dlc += sizeof(bcm_instr_t);

		if((bcm_msg_cmd.dlc == 8) || (*next == '\0')) {
			while(bsp_can->send(&bcm_msg_cmd));
			bcm_msg_cmd.dlc = 0;
		}
	}

	ecode = 0;
error:
	return ecode;
}

static void bcm_request(int req, ...)
{
	#define req_gpio ((bcm_req_gpio_t *)(bcm_msg_cmd.data))
	#define req_test ((bcm_req_test_t *)(bcm_msg_cmd.data))
	va_list args;
	va_start(args, req);

	bcm_msg_cmd.id  = BCM_CAN_ID_REQ(req);
	bcm_msg_cmd.dlc = 0;

	switch(req) {
	case BCM_REQ_NAME:
	case BCM_REQ_UUID:
		break;
	case BCM_REQ_GPIO:
		req_gpio->idx = va_arg(args, int);
		req_gpio->yes = va_arg(args, int);
		bcm_msg_cmd.dlc = sizeof(bcm_req_gpio_t);
		break;
	case BCM_REQ_TEST:
		req_test->sql_id = va_arg(args, int);
		bcm_msg_cmd.dlc = sizeof(bcm_req_test_t);
		break;
	default:
		sys_assert(1 == 0);
	}

	/*note: we can not ensure plc card has recv the request!!!
	requester should poll the plc status report*/
	while(bsp_can->send(&bcm_msg_cmd));
error:
	va_end(args);
}

//report status to udp
static void bcm_report(void)
{
	int bytes = 150; //real used 86bytes
	struct pbuf *p_out = pbuf_alloc(PBUF_TRANSPORT, bytes, PBUF_RAM);
	sys_verify(p_out != NULL);

	memset(p_out->payload, 0x00, bytes);
	bcm_dump_plc_rpt(p_out->payload, bcmplc_rpt);
	udp_sendto(bcm_pcb_udp, p_out, IP_ADDR_BROADCAST, BCM_PORT_UDP_RPT);

error:
	if(p_out) pbuf_free(p_out);
}

static int bcm_on_estop(void)
{
	bcm_turn_off_all();
	return 0;
}

void bcm_on_can_rx_isr(const can_bus_t *canx, can_msg_t *can_msg)
{
	switch(can_msg->id) {
	case CAN_ID_ESTOP:
		sys_alarm(0, bcm_on_estop);
		break;
	case CAN_ID_NAME:
		memset(bcm_jig_name, 0x00, sizeof(bcm_jig_name));
		memcpy(bcm_jig_name, can_msg->data, can_msg->dlc);
		bcm_flags.plc_is_ready = 1;
		break;
	default:
		{
			int iox = can_msg->id & 0x00F;
			int msg = can_msg->id & 0x7F0;
			if(msg == CAN_ID_xRPT) {
				if(iox == BCM_IDX_PLC) sys_verify(can_msg->dlc == sizeof(bcmplc_rpt_t));
				else sys_verify(can_msg->dlc == sizeof(bcmiox_rpt_t));

				if((iox >= 0) && (iox < NR_OF_CARDS)) {
					memcpy(&bcm_rpts[iox], can_msg, sizeof(can_msg_t));
					bcm_timers[iox] = time_get(BCM_RPT_TIMEOUT_MS);
				}
			}

			if(msg == CAN_ID_xACK) {
				buf_push(&bcm_data_fm_iox, can_msg->data, can_msg->dlc);
			}
		}
		break;
	}

error:
	return;
}

static int bcm_on_tick(void)
{
	if(bcm_card_is_active(BCM_IDX_PLC)) {
		if(!bcm_flags.plc_is_ready)
			bcm_request(BCM_REQ_NAME);
	}

	bcm_ping();
	bcm_report();
	return BCM_PING_MS;
}

void bcm_turn_off_all(void)
{
	uart_puts(bsp_dps, "SYST:REM\n");
	uart_puts(bsp_dps, "OUTP OFF\n");
	uart_puts(bsp_aux, "aux3_bcm poweroff -\r\n"); //add '-' for "nak" purpose
	gpio_set_multi("EN_*", 0);
	gpio_set_multi("PROBE_*", 0);

	//send estop to switch off all iox(include mxc)
	bcm_msg_cmd.id  = BCM_CAN_ID_XALL;
	bcm_msg_cmd.dlc = 0;
	while(bsp_can->send(&bcm_msg_cmd));
}

static void bcm_init(void)
{
	if(!nvm_is_null()) {
		if((bcm_slot >= 1) && (bcm_slot <= 8)) {
			bcm_set_ip_addr(bcm_slot);
		}
	}

	memset(&bcm_msg_cmd, 0x00, sizeof(bcm_msg_cmd));

	/*test by cmd 'plc_GPIO LIST': when buf@bcm_data_fm_iox=512,
	overflow occurs! changed it to 1024, problem solved
	*/
	buf_init(&bcm_data_fm_iox, 1024);
	buf_init(&bcm_data_to_iox, 256);

	memset(bcm_rpts, 0x00, sizeof(bcm_rpts));
	memset(bcm_timers, 0x00, sizeof(bcm_timers));
	sys_alarm(BCM_PING_MS, bcm_on_tick);

	bcm_pcb_udp = udp_new();
	sys_assert(bcm_pcb_udp != NULL);
	ip_set_option(bcm_pcb_udp, SOF_BROADCAST);
	udp_bind(bcm_pcb_udp, IP_ADDR_ANY, BCM_PORT_UDP_RPT);

	bsp_can->ioctl(CAN_IOCTL_ISR_RX0, bcm_on_can_rx_isr);

#if WITH_INSTR_FOWARDING_SOCKETS == 1
	for(int instr = 0; instr < NR_OF_INSTR; instr ++) {
		bcm_cnsl_list[instr] = console_register_net(
			BCM_PORT_TCP_FWD(instr),
			bsp_instr_names[instr]
		);
	}
#endif
	bcm_turn_off_all();
}

static int bcm_cnsl_aux_rx_frame_timeout(void)
{
	bcm_flags.new_frame_iox = 1;
	return 0;
}

static int bcm_cnsl_iox_rx_frame_timeout(void)
{
	bcm_flags.new_frame_iox = 1;
	return 0;
}

static void bcm_dump_aux_data(void)
{
	int bytes = bsp_aux->poll();
	sys_verify(bytes > 0);
	sys_alarm(100, bcm_cnsl_aux_rx_frame_timeout);
	if(!shell_is_muted(NULL)) {
		if(bcm_flags.new_frame_aux) {
			bcm_flags.new_frame_aux = 0;
			printf("\n$");
		}
	}

	while(bsp_aux->poll() > 0) {
		int c = bsp_aux->recv();
		console_putchar(c);
		if(c == '\n') {
			if(!shell_is_muted(NULL)) {
				printf("$");
			}
		}
	}

error:
	return;
}

static void bcm_dump_iox_data(void)
{
	int bytes;
	char *buffer = NULL;

	sys_irq_state_t irq_state3 = sys_irq_save();
	bytes = buf_size(&bcm_data_fm_iox);
	sys_irq_restore(irq_state3);
	sys_verify(bytes > 0);
	sys_alarm(100, bcm_cnsl_iox_rx_frame_timeout);
	if(!shell_is_muted(NULL)) {
		if(bcm_flags.new_frame_iox) {
			bcm_flags.new_frame_iox = 0;
			printf("\n$");
		}
	}

	/*allocate a fixed small buffer each time*/
	buffer = sys_malloc(128);
	sys_verify(buffer != NULL);
	bytes = bytes > 128 ? 128 : bytes;

	sys_irq_state_t irq_state4 = sys_irq_save();
	buf_pop(&bcm_data_fm_iox, buffer, bytes);
	sys_irq_restore(irq_state4);

	for(int i = 0; i < bytes; i ++) {
		console_putchar(buffer[i]);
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

static void bcm_update(void)
{
	bcm_key_update();
	if(!bcm_card_is_active(BCM_IDX_PLC)) {
		bcm_flags.plc_is_ready = 0;
	}

#if WITH_INSTR_FOWARDING_SOCKETS == 1
	//data forwarding between socket and dmm/dps/eld
	for(int instr = 0; instr < NR_OF_INSTR; instr ++) {
		const uart_bus_t *uart_xxx = bsp_instr_list[instr];
		const console_t  *cnsl_xxx = bcm_cnsl_list[instr];

		while(uart_xxx->poll()) {
			char c = (char) uart_xxx->recv();
			cnsl_xxx->send(cnsl_xxx, c);
		}

		while(cnsl_xxx->poll(cnsl_xxx)) {
			char c = (char) cnsl_xxx->recv(cnsl_xxx);
			uart_xxx->send(c);
		}
	}
#endif

	//forwarding data from aux mcu to console
	bcm_dump_aux_data();
	//forwarding data from cards(can bus) to console
	bcm_dump_iox_data();
}

enum {
	CMD_DST_AUX,
	CMD_DST_IOX,
	CMD_DST_MXC,
	CMD_DST_PLC,
};

static const char *const cmd_dst_list[] = {
	"aux",
	"iox",
	"mxc",
	"plc",
};

static int cmd_parse_prefix(const char *cmd, int *pdst, int *pidx)
{
	int ecode = -1;
	char prefix[] = {cmd[0], cmd[1], cmd[2], '\0'};
	int idx, dst;

	dst = in_list_str(prefix, cmd_dst_list, sizeof(cmd_dst_list) / sizeof(cmd_dst_list[0]));
	sys_verify(dst >= 0);
	*pdst = dst;

	if(cmd[3] != '_') {
		idx = cmd[3] - '0';
		sys_verify(cmd[4] == '_');
		*pidx = idx;
	}

	ecode = 0;
error:
	return ecode;
}

static void forward_cmd_to_aux(int argc, char *argv[])
{
	for(int i = 0; i < argc; i ++) {
		bsp_aux->send('\'');
		uart_puts(bsp_aux, argv[i]);
		bsp_aux->send('\'');
		bsp_aux->send(' ');
	}

	bsp_aux->send('\r');
	bsp_aux->send('\n');
}

static void forward_cmd_to_iox(int argc, char *argv[], int can_id, int skip)
{
	for(int i = 0; i < argc; i ++) {
		buf_push(&bcm_data_to_iox, "'", 1);
		char *p = (i != 0) ? argv[i] : (argv[i] + skip);
		buf_push(&bcm_data_to_iox, p, strlen(p));
		buf_push(&bcm_data_to_iox, "' ", 2);
	}
	buf_push(&bcm_data_to_iox, "\r\n", 1);

	bcm_msg_cmd.id = can_id;
	while(buf_size(&bcm_data_to_iox) > 0) {
		bcm_msg_cmd.dlc = buf_pop(&bcm_data_to_iox, bcm_msg_cmd.data, 8);
		while(bsp_can->send(&bcm_msg_cmd));
	}
}

/*@callback@cmd_not_available
unsupported cmd? redirect to aux mcu or can bus
prefix list:
aux - mcu on board
plc - bcmplc board
iox - bcmiox board
mxc - the iox board inside ctrl box
*/
int cmd_na_func(int argc, char *argv[])
{
	int ecode = -1;
	int dst, skip, idx = -1, can_id = 0;
	sys_verify(!cmd_parse_prefix(argv[0], &dst, &idx));

	switch(dst) {
	case CMD_DST_AUX: //aux1/2/3_
		sys_verify((idx >= 1) && (idx <= 3));
		break;
	case CMD_DST_PLC:
		sys_verify(idx < 0);
		can_id = BCM_CAN_ID_CMD(BCM_IDX_PLC);
		skip = 4;
		break;
	case CMD_DST_MXC:
		sys_verify(idx < 0);
		can_id = BCM_CAN_ID_CMD(BCM_IDX_MXC);
		skip = 4;
		break;
	case CMD_DST_IOX: //IOX0-8
		sys_verify((idx >= 0) && (idx < NR_OF_CARDS));
		can_id = BCM_CAN_ID_CMD(idx);
		skip = 5;
		break;
	default:
		sys_verify(1 == 0);
	}

	//forwarding cmd to iox
	if(can_id > 0) forward_cmd_to_iox(argc, argv, can_id, skip);
	else forward_cmd_to_aux(argc, argv);

	ecode = 0;
error:
	if(ecode) cmd_error(CMD_ERR_NCMD);
	return 0;
}

int main(void)
{
	sys_init();
	bsp_init();
	bcm_init();
	__enable_interrupt();
	while(1) {
		sys_update();
		bsp_update();
		bcm_update();
	}
}

static int bcm_scan_cards_status(int *active_card_mask)
{
	int mask = 0;
	int nr_of_active_cards = 0;
	for(int i = 0; i < NR_OF_CARDS; i ++) {
		if(bcm_card_is_active(i)) {
			mask |= 1 << i;
			nr_of_active_cards ++;
		}
	}

	*active_card_mask = mask;
	return nr_of_active_cards;
}

#include "shell/cmd.h"
static int cmd_bcm_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"bcm list             list the idx of active cards\n"
		"bcm poll [idx]       read card reports(default=plc)\n"
		"bcm test sql_id      request plc start test\n"
		"bcm gpio idx yes     request plc change io status\n"
		"bcm exec A0;+K1;P..  exec iox(exclude mxc) instr\n"
		"bcm mode [work]      to poll/switch work/probe mode\n"
		"bcm slot [1-8]       to config slot nr\n"
#if 0
		"bcm addr 192.168.X   to config ip_addr of debug mode\n"
#endif
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_LIST,
		CMD_POLL,
		CMD_TEST,
		CMD_GPIO,
		CMD_EXEC,
		CMD_MODE,
		CMD_ADDR,
		CMD_SLOT,
	};

	const char *cmd_list[] = {"list", "poll", "test", "gpio", "exec", "mode", "addr", "slot"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_LIST:
		{
			int cards, total = bcm_scan_cards_status(&cards);
			printf("<+0, {'cards': '0x%04x', 'total': %d, 'plc': %d, 'mxc': %d}\n",
				cards,
				total,
				cards & (1 << BCM_IDX_PLC) ? 1 : 0,
				cards & (1 << BCM_IDX_MXC) ? 1 : 0
			);
			return 0;
		}
		break;
	case CMD_POLL:
		{
			int idx = BCM_IDX_PLC;
			if(argc > 2) {
				if(xtoi(argv[2], &idx)) {
					if(!strcmp(argv[2], "plc")) idx = BCM_IDX_PLC;
					else if(!strcmp(argv[2], "mxc")) idx = BCM_IDX_MXC;
					else sys_verify(1 == 0);
				}
				sys_verify((idx >= 0) && (idx < NR_OF_CARDS));
			}

			emsg = CMD_ERR_CNDS;
			sys_verify(bcm_card_is_active(idx));
			{
				char *line = sys_malloc(256);
				emsg = CMD_ERR_EMEM;
				sys_verify(line != NULL);
				can_msg_t *msg = &bcm_rpts[idx];
				if(idx == BCM_IDX_PLC) bcm_dump_plc_rpt(line, (bcmplc_rpt_t *) msg->data);
				else bcm_dump_iox_rpt(line, (bcmiox_rpt_t *) msg->data);
				printf("<+0, ");
				puts(line);
				sys_free(line);
			}
			return 0;
		}
		break;

	case CMD_TEST:
		sys_verify(argc > 2);
		{
			int sql_id;
			sys_verify(!xtoi(argv[2], &sql_id));
			emsg = CMD_ERR_CNDS;
			sys_verify(bcm_card_is_active(BCM_IDX_PLC));
			emsg = CMD_ERR_EXEC;
			bcm_request(BCM_REQ_TEST, sql_id);
		}
		break;
	case CMD_GPIO:
		sys_verify(argc > 3);
		{
			int idx, yes;
			sys_verify(!xtoi(argv[2], &idx));
			sys_verify((idx >= 0) && (idx < 32));
			sys_verify(!xtoi(argv[3], &yes));

			emsg = CMD_ERR_CNDS;
			sys_verify(bcm_card_is_active(BCM_IDX_PLC));
			emsg = CMD_ERR_EXEC;
			bcm_request(BCM_REQ_GPIO, idx, yes);
		}
		break;

	case CMD_EXEC:
		sys_verify(argc > 2);
		sys_verify(!bcm_exec(argv[2]));
		break;
	case CMD_MODE:
		{
			static const char *const mode_list[] = {"work", "probe"};
			if(argc > 2) {
				int probe_y = in_list_str(argv[2], mode_list,
					sizeof(mode_list) / sizeof(mode_list[0])
				);
				sys_verify(probe_y >= 0);
				bcm_turn_off_all();
				bcm_flags.mode_probe = probe_y;
			}
			else {
				printf("<+0, {'mode': '%s'}\n",
					mode_list[bcm_flags.mode_probe]
				);
				return 0;
			}
		}
		break;
	case CMD_SLOT:
		if(argc > 2) {
			int slot;
			sys_verify(!xtoi(argv[2], &slot));
			sys_verify((slot >= 1) && (slot <= 8));
			bcm_slot = slot;
			nvm_save();
			if(bcm_state == BCM_STATE_NORMAL) {
				bcm_set_ip_addr(bcm_slot);
			}
		}
		else {
			printf("<+%d, bcm_slot\n", bcm_slot);
			return 0;
		}
		break;
#if 0
	case CMD_ADDR:
		if(argc > 2) {
			ip4_addr_t ip_addr;
			sys_verify(ip4addr_aton(argv[2], &ip_addr));
			strcpy(bcm_ip_addr_debug, argv[2]);
			nvm_save();
		}
		else {
			printf("<+0, %s\n", bcm_ip_addr_debug);
			return 0;
		}
		break;
#endif
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_bcm = {"bcm", cmd_bcm_func, "bcm debug cmds"};
DECLARE_SHELL_CMD(cmd_bcm)
