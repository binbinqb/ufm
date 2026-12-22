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
#include "pdsig.h"
#include "ulp/eeprom.h"

#define WITH_UDP 1

sig_status_t sig_status;
int can_idx = CAN_IDX_SIG;
static cnsl_can_t *sig_cnsl_can = NULL;
static cnsl_can_t *sig_cnsl_aux = NULL;

static circbuf_t sig_data_fm_can;

static can_msg_t sig_txmsg;
static can_msg_t sig_rxmsg;
static can_cmd_gpio_t sig_req_gpio_para;

const sys_emsg_t sys_emsg_list[] = {
	{PDERR_LOST,    "LOST"},
	{PDERR_ESTP,    "ESTOP"},
	{PDERR_EEDAT,   "EEDAT"},

	//end of list
	{PDERR_OK,      "OK"},
};

void sig_on_can_rx_isr(const can_bus_t *canx, can_msg_t *msg);

#if WITH_UDP == 1
static int sig_dump_status(void *str, int sz, const char *prefix)
{
	char *line = str;
	return sprintf(line, "%s{'type':'%s', 'imag':'0x%08X', 'pcnt':%d, 'ccnt':%d, 'warn':%d, 'uuid':'0x%08X'}",
		prefix ? prefix : "",
		sig_status.iox_is_rdy ? iox_eedat.name : "LOST", /*fixture name*/

		/*note: python support long int, but js do not support
		but it could process it 1st 32bit then 2nd 32bit*/
		0,

		sig_status.pcnt,   /*fixture press count*/
		sig_status.ccnt,   /*fixture press count*/
		cmd_wdt_is_timeout(), /*wdt timeout, py died?*/
		sys_uuid()
	);
}

//report status to udp
static int sig_report_to_udp(void)
{
	int bytes = sig_dump_status(sys_line, sizeof(sys_line), NULL);
	net_broadcast(sys_line, bytes);
	return 0;
}
#endif

int pdiox_on_set(int idx, int yes)
{
#if 0
	pdiox_imag_t *imag = NULL;
	int gpio_nr_cmiox = sizeof(imag->iox) << 3;
	int slt = (idx < gpio_nr_cmiox) ? CAN_IDX_IOX : CAN_IDX_AUX;
	idx -= (slt == CAN_IDX_AUX) ? gpio_nr_cmiox : 0;

	#define req_gpio ((can_cmd_gpio_t *)(sig_txmsg.data))
	sig_txmsg.id  = CAN_ID_CMD(CAN_REQ_GPIO, slt);
	sig_txmsg.dlc = sizeof(can_cmd_gpio_t);
	req_gpio->idx = idx;
	req_gpio->yes = yes;
	return sig_can_send();
#else
	return 0;
#endif
}

static int sig_can_send(void)
{
	int ecode = -1;
	time_t deadline = time_get(10);

	sys_verify(!sig_status.lost);
	ecode = 0;
	while(time_left(deadline) > 0) {
		sys_verify(bsp_can->send(&sig_txmsg));
		//sys_update();
	}

	ecode = 0;
error:
	if(ecode) sig_status.lost = 1;
	return ecode;
}

static void sig_ping(void)
{
	sig_txmsg.id  = CAN_CMD_PING;
	sig_txmsg.dlc = 0;
	//sig_can_send();
	bsp_can->send(&sig_txmsg);
}

int sig_can_request(int req, ...)
{
	int ecode = -1;
	va_list args;
	va_start(args, req);

	sig_txmsg.id  = CAN_ID_CMD(req, CAN_IDX_ALL);
	sig_txmsg.dlc = 0;

	switch(req) {
	case CAN_REQ_MODE:
		{
			#define req_mode ((can_cmd_mode_t *)(sig_txmsg.data))
			req_mode->pmod = (uint8_t) va_arg(args, int);
			req_mode->vlly = sig_status.uut_has_vlly;

			const char *inpt = va_arg(args, const char *);
			req_mode->inpt[0] = inpt[0];
			req_mode->inpt[1] = inpt[1];
			req_mode->inpt[2] = inpt[2];
			sig_txmsg.dlc = sizeof(can_cmd_mode_t);
		}
		break;
	default:
		sys_verify(1 == 0);
	}

	ecode = sig_can_send();
error:
	va_end(args);
	return ecode;
}

//note: may send fail in case tx fifo empty
static void sig_report_status(void)
{
	sig_txmsg.id  = CAN_ID_ACK(CAN_REQ_PING, can_idx);
	sig_txmsg.dlc = sizeof(can_ack_ping_t);
	#define ack_ping ((can_ack_ping_t *)(sig_txmsg.data))
	ack_ping->ecode = sys_ecode;
	sig_can_send();

	sig_txmsg.id  = CAN_ID_ACK(CAN_REQ_PCNT, can_idx);
	sig_txmsg.dlc = sizeof(can_ack_pcnt_t);
	#define ack_pcnt ((can_ack_pcnt_t *)(sig_txmsg.data))
	ack_pcnt->pcnt = iox_eedat.pcnt;
	ack_pcnt->ccnt = iox_eedat.ccnt;
	sig_can_send();

	if(sig_status.iox_is_spi) {
		sig_txmsg.id  = CAN_ID_ACK(CAN_REQ_GPIO, can_idx);
		sig_txmsg.dlc = sizeof(can_ack_gpio_t);

		//fill the report contents
		#define sig_rpt ((can_ack_gpio_t *)(sig_txmsg.data))
		sig_rpt->gpio  = iox_get_gpio_all();
		sig_can_send();
	}
}

static int sig_on_ping_timeout(void)
{
	sig_status.lost = 1;
	led_on(LED_ERR);
	sys_irq_state_t irq_state1 = sys_irq_save();
	bsp_init_can();
	bsp_can->ioctl(CAN_IOCTL_ISR_RX0, sig_on_can_rx_isr);
	sys_irq_restore(irq_state1);
	return 0;
}

static int sig_on_ping(void)
{
	if(sig_status.lost) {
		led_off(LED_ERR);
		sig_status.lost = 0;
	}

	sig_report_status();
	sys_alarm(PING_TIMEOUT_MS, sig_on_ping_timeout);
	return 0;
}

static int sig_on_xall(void)
{
	//turn_off_all();
	return 0;
}

static int sig_on_req_name(void)
{
	/*note: jig_name is located in iox card eeprom*/
	const char *name = "LOST";
	if(sig_status.iox_is_rdy) name = iox_eedat.name;

	sig_txmsg.id  = CAN_ID_ACK(CAN_REQ_NAME, can_idx);
	sig_txmsg.dlc = strlen(name);
	memcpy(sig_txmsg.data, name, sig_txmsg.dlc);
	sig_can_send();
	return 0;
}

static int sig_on_req_uuid(void)
{
	int uuid;
	sys_verify(sig_status.iox_is_rdy);

	uuid = iox_eedat.sn;
	memcpy(sig_txmsg.data, &uuid, sizeof(uuid));
	sig_txmsg.id  = CAN_ID_ACK(CAN_REQ_UUID, can_idx);
	sig_txmsg.dlc = sizeof(uuid);
	sig_can_send();

error:
	return 0;
}

int sig_on_eedat_change(void)
{
	sig_status.iox_is_rdy = EEDAT_IS_VALID(iox_eedat) ? 1 : 0;
	sig_on_req_name();
	sig_on_req_uuid();
	sig_report_status();
}

static int sig_on_req_gpio(void)
{
	int ecode = -1;

	sys_irq_state_t irq_state2 = sys_irq_save();
	int idx = sig_req_gpio_para.idx;
	int yes = sig_req_gpio_para.yes;
	sys_irq_restore(irq_state2);

	//process virtual gpio
	if(yes) {
		switch(idx) {
		case BSP_GPO_CF:
			iox_eedat_inc_push_count();
			break;
		case BSP_GPO_PCLR:
			iox_eedat_rst_pcnt();
			break;
		case BSP_GPO_CCLR:
			iox_eedat_rst_ccnt();
			break;
		default:
			break;
		}
	}

	//process spi base gpio
	sys_verify(CH_IS_IOX(idx));
	sys_verify(sig_status.iox_is_rdy);
	sys_verify(sig_status.iox_is_spi);
	iox_set_gpio(idx, yes);
	sig_report_status();

	ecode = 0;
error:
	return ecode;
}

static int sig_can_cnsl_on_rx(can_msg_t *msg)
{
	return sig_cnsl_can ? console_fifo_fill(
		&sig_cnsl_can->fifo,
		msg->data,
		msg->dlc
	) : -1;
}

static int sig_can_cnsl_on_tx(const void *data, int bytes)
{
	sig_txmsg.id  = CAN_ID_ACK(CAN_REQ_CNSL, can_idx);
	sig_txmsg.dlc = bytes;
	memcpy(sig_txmsg.data, data, bytes);
	sig_can_send();
	return 0;
}

static int sig_aux_cnsl_on_rx(can_msg_t *msg)
{
	return sig_cnsl_aux ? console_fifo_fill(
		&sig_cnsl_aux->fifo,
		msg->data,
		msg->dlc
	) : -1;
}

static int sig_aux_cnsl_on_tx(const void *data, int bytes)
{
	sig_txmsg.id  = CAN_ID_ACK(CAN_REQ_CNSL2, can_idx);
	sig_txmsg.dlc = bytes;
	memcpy(sig_txmsg.data, data, bytes);
	sig_can_send();
	return 0;
}

void sig_on_can_rx_isr(const can_bus_t *canx, can_msg_t *msg)
{
	int cmd = CAN_CMD(msg->id);
	int slt = CAN_IDX(msg->id);
	switch(cmd) {
	case CAN_CMD_PING:
		sys_alarm(0, sig_on_ping);
		break;
	case CAN_CMD_GPIO:
		sys_verify(msg->dlc == sizeof(can_cmd_gpio_t));
		memcpy(&sig_req_gpio_para, msg->data, sizeof(can_cmd_gpio_t));
		sys_alarm(0, sig_on_req_gpio);
		break;
	case CAN_CMD_ESTP:
	case CAN_CMD_XALL:
		sig_on_xall();
		break;
	case CAN_CMD_NAME:
		sys_alarm(0, sig_on_req_name);
		break;
	case CAN_CMD_UUID:
		sys_alarm(0, sig_on_req_uuid);
		break;
	case CAN_CMD_CNSL:
		sys_verify(slt == can_idx);
		sig_can_cnsl_on_rx(msg);
		break;
	case CAN_CMD_CNSL2:
		sys_verify(slt == can_idx);
		sig_aux_cnsl_on_rx(msg);
		break;
	case CAN_ACK_CNSL:
		{
			circbuf_t *data_fm_xxx = &sig_data_fm_can;
			//sys_verify(slt == CAN_IDX_PLC);
			buf_push(data_fm_xxx, msg->data, msg->dlc);
		}
		break;
	default:
		sys_verify(1 == 0);
	}

error:
	return;
}

static int sig_on_tick(void)
{
	if(sig_status.as_ping_host) {
		sig_ping();
		sig_report_to_udp();
	}

	return CAN_PING_MS;
}

static int sig_forward_cmd_to_plc(const char *cmdline, int bytes)
{
	int left = bytes;
	int sent = 0;

	while(left > 0) {
		sig_txmsg.dlc = (left > 8) ? 8 : left;
		sig_txmsg.id = CAN_ID_CMD(CAN_REQ_CNSL, CAN_IDX_PLC);
		memcpy(sig_txmsg.data, &cmdline[sent], sig_txmsg.dlc);
		sig_can_send();

		left -= sig_txmsg.dlc;
		sent += sig_txmsg.dlc;
	}
	return 0;
}

static int sig_forward_cmd_to_iox(const char *cmdline, int bytes)
{
	int left = bytes;
	int sent = 0;

	while(left > 0) {
		sig_txmsg.dlc = (left > 8) ? 8 : left;
		sig_txmsg.id = CAN_ID_CMD(CAN_REQ_CNSL, CAN_IDX_IOX);
		memcpy(sig_txmsg.data, &cmdline[sent], sig_txmsg.dlc);
		sig_can_send();

		left -= sig_txmsg.dlc;
		sent += sig_txmsg.dlc;
	}
	return 0;
}

static void sig_init(void)
{
	//default uut para
	sig_status.uut_has_buck = 1;
	sig_status.uut_has_vlly = 0;
	sig_status.iox_is_spi = iox_eedat.with_can ? 0 : 1;

	memset(&sig_txmsg, 0x00, sizeof(sig_txmsg));
	memset(&sig_status, 0x00, sizeof(sig_status));

	/*test by cmd 'plc_GPIO LIST': when buf@plc_data_fm_can=512,
	overflow occurs! changed it to 1024, problem solved
	*/
	buf_init(&sig_data_fm_can, 1024);

	//cnsl init
	cmd_opt_prefix("sig_");
	bsp_can->ioctl(CAN_IOCTL_ISR_RX0, sig_on_can_rx_isr);

	sys_alarm(CAN_PING_MS, sig_on_tick);
	sig_cnsl_can = console_register_can(sig_can_cnsl_on_tx, "CAN");
	shell_register_can(sig_cnsl_can);
	sig_cnsl_aux = console_register_can(sig_aux_cnsl_on_tx, "AUX");
	shell_register_can(sig_cnsl_aux);

	cmd_forward("plc_", sig_forward_cmd_to_plc);
	cmd_forward("iox_", sig_forward_cmd_to_iox);

	sys_emsg = NULL; //force to use sys_emsg_list
	sys_alarm(PING_TIMEOUT_MS, sig_on_ping_timeout);
}

static int sig_cnsl_can_rx_frame_timeout(void)
{
	sig_status.new_frame_can = 1;
	return 0;
}

static void dump_can_data(void)
{
	int bytes;
	char *buffer = NULL;

	sys_irq_state_t irq_state3 = sys_irq_save();
	bytes = buf_size(&sig_data_fm_can);
	sys_irq_restore(irq_state3);
	sys_verify(bytes > 0);
	sys_alarm(100, sig_cnsl_can_rx_frame_timeout);
	if(!shell_is_muted(NULL)) {
		if(sig_status.new_frame_can) {
			sig_status.new_frame_can = 0;
			//printf("\n$");
		}
	}

	sys_irq_state_t irq_state4 = sys_irq_save();
	bytes = buf_pop(&sig_data_fm_can, sys_line, sizeof(sys_line));
	sys_irq_restore(irq_state4);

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

static int sig_error_clear(void)
{
	sys_ecode = 0;
	return 0;
}

/*yes = 0 is used to clear the error*/
static int sig_error(int ecode, int yes)
{
	if(yes) {
		if(ecode > sys_ecode) {
			sys_ecode = ecode;
		}
		sys_alarm(1000, sig_error_clear);
	}
	else {
		if(sys_ecode == ecode) {
			sys_ecode = 0;
		}
	}

	return 0;
}

static void sig_update(void)
{
	sig_error(PDERR_LOST, sig_status.lost);
	sig_error(PDERR_EEDAT, !sig_status.iox_is_rdy);

	//forwarding data from cards(can bus) to console
	dump_can_data();
}

int main(void)
{
	sys_init();
	bsp_init();
	sig_init();
	uut_init();
	__enable_interrupt();
	printf(ANSI_FONT_MAGENTA);
	printf("note: pls use prefix 'plc_' to access plc board ..\n");
	printf("booted in %d mS\n", time_get(0));
	printf(ANSI_FONT_DEF);
	while(1) {
		sys_update();
		bsp_update();
		sig_update();
		uut_update();
	}
}

#include "shell/cmd.h"
static int cmd_sig_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"sig list             list all cards is active or not\n"
		"sig gpio [xx yes]    change gpio dummy#xx status\n"
		"sig poll             query the tester status(=udp report)\n"
		"sig ping [1/0]       send ping req to can bus periodly\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_LIST,
		CMD_POLL,
		CMD_GPIO,
		CMD_PING,
	};

	const char *cmd_list[] = {"list", "poll", "gpio", "ping"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
#if 0
	case CMD_LIST:
		{
			int cards, total = sig_scan_cards_status(&cards);
			printf("<+0, {'cards': '0x%04x', 'total': %d, 'sig':%d, 'iox': %d, 'aux':%d}\n",
				cards,
				total,
				cards & (1 << CAN_IDX_SIG) ? 1 : 0,
				cards & (1 << CAN_IDX_IOX) ? 1 : 0,
				cards & (1 << CAN_IDX_AUX) ? 1 : 0
			);
		}
		return 0;
	case CMD_POLL:
		{
			sig_dump_status(sys_line, sizeof(sys_line), "<+0, ");
			puts(sys_line);
			return 0;
		}
		break;
	case CMD_GPIO:
		if(argc > 3) {
			int idx, yes;
			sys_verify(!xtoi(argv[2], &idx));
			sys_verify((idx >= 0) && (idx < PDIOX_NR_OF_GPIO));
			sys_verify(!xtoi(argv[3], &yes));
			emsg = CMD_ERR_EXEC;
			sys_verify(!pdiox_on_set(idx, yes));
		}
		else {
			shell_execute(NULL, "GPIO LIST DUMMY*");
			return 0;
		}
		break;
#endif

	case CMD_PING:
		if(argc > 2) {
			int yes;
			sys_verify(!xtoi(argv[2], &yes));
			sig_status.as_ping_host = yes ? 1 : 0;
		}
		else {
			cmd_return(
				"{'as_ping_host': %d}",
				sig_status.as_ping_host
			);
		}
		break;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_sig = {"sig", cmd_sig_func, "pdsig debug cmds"};
DECLARE_SHELL_CMD(cmd_sig)

static int cmd_uut_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:(takes effect during 'mode' command)\n"
		"uut info       query uut para info\n"
		"uut buck 1/0   uut=VBAT_+13V5/USB_+5V\n"
		"uut vll  1/0   utt has secondary vbat output\n"
	};

	enum {
		CMD_INFO,
		CMD_BUCK,
		CMD_VLL,
	};

	const char *cmd_list[] = {"info", "buck", "vll"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	switch(cmd) {
	case CMD_INFO:
		printf("<+0, {'buck':%d, 'vlly':%d}\n",
			sig_status.uut_has_buck,
			sig_status.uut_has_vlly
		);
		return 0;

	case CMD_BUCK:
		sys_verify(argc > 2);
		sig_status.uut_has_buck = (argv[2][0] == '1') ? 1 : 0;
		break;
	case CMD_VLL:
		sys_verify(argc > 2);
		sig_status.uut_has_vlly = (argv[2][0] == '1') ? 1 : 0;
		break;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_uut = {"uut", cmd_uut_func, "uut para config cmds"};
DECLARE_SHELL_CMD(cmd_uut)
