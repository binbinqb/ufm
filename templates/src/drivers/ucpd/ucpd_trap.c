/*
 *	miaofng@2022-12-11 ucpd trap cmds
 *
 */

#include "ulp/sys.h"
#include "shell/cmd.h"
#include <string.h>
#include <stdint.h>
#include "ulp/ucpd.h"
#include "ulp/usb_pd.h"
#include "ulp/nvm.h"

#define WITH_EMARK 1

static const ucpd_bus_t *trap_ucpd = NULL;
static usb_pd_header_t trap_header_def = {
	.data_role  = 0,
	.power_role = 0, //sink
};

static usb_pd_rdo_t trap_rdo_def = {
	.no_usb_suspend = 1,
	.communication_capable = 1,
	.capability_mismatch = 0,
	.giveback_flag = 0,

	//default to request 5V/500mA
	.object_position = 1,
	.i_10mA_max = 50,
	.i_10mA = 50,
};

//for pd rx & tx
static int trap_message_id;

//for pd rx use only
static usb_pd_header_t trap_header;
#define PDO_LIST_SZ 7
static usb_pd_pdo_t trap_pdo_list[PDO_LIST_SZ];
static int trap_pdo_list_used = 0;

//for pd tx use only
#define TX_BUF_SZ 64
static uint8_t trap_tx_buf[TX_BUF_SZ];
#define trap_tx_header ((usb_pd_header_t *) trap_tx_buf)
#define trap_tx_payload (&trap_tx_buf[sizeof(usb_pd_header_t)])
static usb_pd_rdo_t trap_rdo;

static int trap_on_send_rdo_pps(void);

#if WITH_EMARK == 1
#define CABLE_INFO_SZ 22
static uint8_t ucpd_trap_cable[CABLE_INFO_SZ] __nvm = {0};
static const uint8_t ucpd_trap_cable_def[] = { //default = usb3.1_5a_20v
	0x8f, 0x51,             //@usb_pd_header_cable_t
	0x41, 0xa0, 0x00, 0xff, //vdm header-discover_identity ack
	0x00, 0x00, 0x00, 0x18, //vdo0: id header vdo v3
	0x00, 0x00, 0x00, 0x00, //vdo1: cert stat vdo
	0x00, 0x00, 0x00, 0x00, //vdo2: product vdo
	0x42, 0x48, 0x08, 0x00, //vdo3: product type vdo - passive cable vdo - 5a@20v/20nS
};
#endif

int trap_ucpd_send(enum ucpd_msg_type type, const void *data, int size)
{
	trap_ucpd->send(type, data, size);
	return 0;
}

int trap_send_goodcrc(void)
{
	memcpy(trap_tx_header, &trap_header_def, sizeof(usb_pd_header_t));
	trap_tx_header->type = USB_PD_CTRL_GOOD_CRC;
	trap_tx_header->message_id = trap_header.message_id;
	trap_ucpd_send(UCPD_MSG_SOP, trap_tx_buf,
		sizeof(usb_pd_header_t)
	);
	return 0;
}

int trap_send_rdo(usb_pd_rdo_t *rdo)
{
	int ecode = -1;
	usb_pd_pdo_t *pdo;

	sys_verify((rdo->object_position >= 1) && (rdo->object_position <= trap_pdo_list_used));
	pdo = &trap_pdo_list[rdo->object_position - 1];
	if(rdo != &trap_rdo) {
		memcpy(&trap_rdo, rdo, sizeof(usb_pd_rdo_t));
	}

	if(pdo->power_type == USB_PD_PDO_TYPE_APDO) {
		sys_alarm(USB_PD_PPS_MS, trap_on_send_rdo_pps);
	}
	else {
		sys_alarm_cancel(trap_on_send_rdo_pps);
	}

	memcpy(trap_tx_header, &trap_header_def, sizeof(usb_pd_header_t));
	trap_tx_header->type = USB_PD_DATA_REQUEST;
	trap_tx_header->message_id = trap_message_id ++;
	trap_tx_header->version = 2;
	trap_tx_header->nr_of_data_objs = 1;

	memcpy(trap_tx_payload, rdo, sizeof(usb_pd_rdo_t));
	trap_ucpd_send(UCPD_MSG_SOP, trap_tx_buf,
		sizeof(usb_pd_header_t) + sizeof(usb_pd_rdo_t)
	);

	ecode = 0;
error:
	return ecode;
}

int trap_on_send_rdo_pps(void)
{
	trap_send_rdo(&trap_rdo);
	/*note: although pps should always broadcast rdo request, but
	this routine needs not to return USB_PD_PPS_MS dueto
	trap_send_rdo() will call this routine again*/
	return 0;
}

int trap_on_send_rdo_def(void)
{
	trap_send_rdo(&trap_rdo_def);
	return 0;
}

int trap_on_hrst(void)
{
	trap_message_id = 0;
	trap_pdo_list_used = 0;
	sys_alarm_cancel(trap_on_send_rdo_pps);
}

int trap_isr_on_ctrl(const usb_pd_header_t *header)
{
	return 0;
}

int trap_isr_on_data(const usb_pd_header_t *header, const void *data, int size)
{
	switch(header->type) { //data message
	case USB_PD_DATA_SRC_CAP:
		trap_pdo_list_used = header->nr_of_data_objs;
		trap_pdo_list_used = trap_pdo_list_used > PDO_LIST_SZ ? PDO_LIST_SZ : trap_pdo_list_used;
		memcpy(trap_pdo_list, data, trap_pdo_list_used * sizeof(usb_pd_pdo_t));
		sys_alarm(10, trap_on_send_rdo_def);
		break;
	default:
		break;
	}

	return 0;
}

void trap_isr_on_rx(const ucpd_bus_t *ucpdx, enum ucpd_msg_type type,
	const void *payload, int size)
{
	if(type == UCPD_MSG_HARD_RESET) {
		sys_alarm(0, trap_on_hrst);
		return;
	}

	if((type == UCPD_MSG_CC1EVT) || (type == UCPD_MSG_CC2EVT)) {
		enum ucpd_voltage_status cc1, cc2;
		ucpdx->get_cc(&cc1, &cc2);
		if(cc1 == UCPD_VOLT_OPEN) {
			sys_alarm(0, trap_on_hrst);
		}
		return;
	}

	if(payload) {
		if((type == UCPD_MSG_SOP1) || (type == UCPD_MSG_SOP2)) { //emark communication
#if WITH_EMARK == 1
			const usb_pd_header_t *header = payload;
			if(ucpd_trap_cable[0] == 0) return;
			if(header->nr_of_data_objs == 0) { //ctrl message, good_crc?
				//header->type == USB_PD_CTRL_GOOD_CRC;
			}
			else {
				//send good_crc
				memset(trap_tx_header, 0x00, sizeof(usb_pd_header_t));
				trap_tx_header->type = USB_PD_CTRL_GOOD_CRC;
				trap_tx_header->message_id = header->message_id;
				trap_tx_header->cable.cable_plug = 1;
				trap_ucpd->send(type, trap_tx_header, sizeof(usb_pd_header_t));

				//send cable info
				//memcpy(trap_tx_buf, ucpd_trap_cable, sizeof(ucpd_trap_cable));
				int sent_failed;
				while(trap_ucpd->ioctl(UCPD_IOCTL_TX_IS_BUSY, &sent_failed));
				trap_ucpd->send(
					type,
					ucpd_trap_cable,
					sizeof(ucpd_trap_cable)
				);
			}
#endif
			return;
		}
		else { //SOP
			const usb_pd_header_t *header = payload;
			int is_goodcrc = 0;
			memcpy(&trap_header, header, sizeof(usb_pd_header_t));

			if(header->extend) {
				//extend message
				return;
			}

			//normal pd communication
			if(header->nr_of_data_objs == 0) { //ctrl message
				is_goodcrc = header->type == USB_PD_CTRL_GOOD_CRC;
				trap_isr_on_ctrl(header);
			}
			else {
				trap_isr_on_data(header, &header[1],
					size - sizeof(usb_pd_header_t)
				);
			}

			if(!is_goodcrc) {
				trap_send_goodcrc();
			}
		}
	}
}

void cmd_pd_print_pdo(usb_pd_pdo_t *pdo, int index)
{
	float vmin = -1, vmax = -1, imax = -1;
	const char *type = "???";

	switch(pdo->power_type) {
	case USB_PD_PDO_TYPE_FIXED:
		{
			type = "FIX";
			vmin = (pdo->v_50mV * 50) / 1000.0;
			vmax = vmin;
			imax = (pdo->i_10mA * 10) / 1000.0;
		}
		break;
	case USB_PD_PDO_TYPE_APDO:
		{
			type = "PPS";
			vmin = (pdo->apdo.v_min_100mV * 100) / 1000.0;
			vmax = (pdo->apdo.v_max_100mV * 100) / 1000.0;
			imax = (pdo->apdo.i_50mA * 50) / 1000.0;
		}
		break;
	default:
		break;
	}

	printf("<+%d, {'type':'%s', 'vmin':%5.2f, 'vmax':%5.2f, 'imax':%.2f}\n",
		index, type, vmin, vmax, imax
	);
}

int ucpd_trap_init(const ucpd_bus_t *ucpdx)
{
	trap_message_id = 0;
	trap_ucpd = ucpdx;
	trap_ucpd->ioctl(UCPD_IOCTL_ISR_RX, trap_isr_on_rx);
	trap_ucpd->set_rx_enable(1);
	trap_ucpd->set_cc(UCPD_PULL_RD);
	trap_on_hrst();
	return 0;
}

static void usb_pd_print_cable(const uint8_t *cable)
{
	static const char *const imax_list[] = {"??", "3A", "5A", "??"};
	static const char *const vmax_list[] = {"20", "30", "40", "50"};
	static const char *const usb_speed_list[] = {
		"USB2.0",
		"USB3.2_Gen1",
		"USB3.2/USB4_Gen2",
		"USB4_Gen3",
		"USB??(04)",
		"USB??(05)",
		"USB??(06)",
		"USB??(07)"
	};

	/*pd_header + vdm_header + vdo * 4*/
	usb_pd_vdm_vdo_t vdo;
	memcpy(&vdo, &cable[2 + 4 + 4 * 3], sizeof(vdo));
	hexdump("emark 0000", ucpd_trap_cable, 2);
	hexdump("emark", ucpd_trap_cable + 2, sizeof(ucpd_trap_cable) - 2);

	printf("passive_cable: %s,%s@%sV,%dm(%d*10nS)\n",
		usb_speed_list[vdo.passive_cable.usb_speed],
		imax_list[vdo.passive_cable.imax],
		vmax_list[vdo.passive_cable.vmax],
		vdo.passive_cable.latency,
		vdo.passive_cable.latency
	);
}

static int cmd_pd_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"pd status              show cc line status\n"
		"pd list                list all supported pdo\n"
		"pd vreq 1-7 [[v] i]    request pdo(v for pps only)\n"
		"pd cabl [none|def|hex] config usb cable type\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_STATUS,
		CMD_LIST,
		CMD_VREQ,
		CMD_CABL,
	};

	const char *cmd_list[] = {"status", "list", "vreq", "cabl"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_STATUS:
		{
			enum ucpd_voltage_status cc1, cc2;
			const char *cc_state_names[] = ucpd_voltage_status_name_list;
			emsg = CMD_ERR_CNDS;
			sys_verify(trap_ucpd != NULL);
			trap_ucpd->get_cc(&cc1, &cc2);
			printf("<%+d, %s\n", cc1, cc_state_names[cc1]);
		}
		return 0;
	case CMD_LIST:
		for(int i = 0; i < trap_pdo_list_used; i ++) {
			cmd_pd_print_pdo(&trap_pdo_list[i], i + 1);
		}
		break;
	case CMD_CABL:
		if(argc < 3) {
			usb_pd_print_cable(ucpd_trap_cable);
			return 0;
		}
		{
			if(!strcmp(argv[2], "none")) {
				memset(ucpd_trap_cable, 0x00, sizeof(ucpd_trap_cable));
			}
			else if(!strcmp(argv[2], "def")) {
				memcpy(ucpd_trap_cable, ucpd_trap_cable_def, sizeof(ucpd_trap_cable));
			}
			else {
				int bytes = sizeof(ucpd_trap_cable);
				sys_verify(!hex2bin(argv[2], ucpd_trap_cable, &bytes));
			}
		}
		break;
	case CMD_VREQ:
		sys_verify(argc >= 3);
		{
			usb_pd_pdo_t *pdo = NULL;
			usb_pd_rdo_t rdo;
			int bank = 0;

			sys_verify(!xtoi(argv[2], &bank));
			sys_verify((bank >= 1) && (bank <= trap_pdo_list_used));
			pdo = &trap_pdo_list[bank - 1];
			memcpy(&rdo, &trap_rdo_def, sizeof(usb_pd_rdo_t));
			rdo.object_position = bank;
			switch(pdo->power_type) {
			case USB_PD_PDO_TYPE_FIXED:
				rdo.i_10mA = pdo->i_10mA;
				rdo.i_10mA_max = pdo->i_10mA;
				break;
			case USB_PD_PDO_TYPE_APDO: //pps
				{
					float pps_v = 0.0;
					sys_verify(argc > 3);
					sys_verify(sscanf(argv[3], "%f", &pps_v) == 1);
					sys_verify(pps_v >= pdo->apdo.v_min_100mV * 0.1);
					sys_verify(pps_v <= pdo->apdo.v_max_100mV * 0.1);

					rdo.apdo.i_50mA = pdo->apdo.i_50mA;
					rdo.apdo.v_20mV = (int)(pps_v * (1000 / 20));
				}
				break;
			default:
				emsg = CMD_ERR_EXEC;
				sys_verify(1 == 0);
			}

			emsg = CMD_ERR_EXEC;
			sys_verify(!trap_send_rdo(&rdo));
		}
		break;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_pd = {"pd", cmd_pd_func, "pd cmd i/f"};
DECLARE_SHELL_CMD(cmd_pd)
