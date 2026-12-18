/*
 *	miaofng@2022-12-11 ucpd debug cmds
 *
 */

#include "ulp/sys.h"
#include "ulp/ucpd.h"
#include "shell/cmd.h"
#include <string.h>
#include <stdint.h>

const char *ucpd_voltage_status_list[] = ucpd_voltage_status_name_list;
const char *ucpd_pull_list[] = {
	"RA",
	"RP",
	"RD",
	"OPEN",
	"RA_RD",

	"RP_0A5", //USB default
	"RP_1A5",
	"RP_3A0",
};

const char *ucpd_polarity_list[] = {
	"CC1",
	"CC2",
	"CC1_DTS",
	"CC2_DTS",
};

#if CONFIG_DRIVER_UCPD2 == 1
__weak const ucpd_bus_t *ucpd_cmd = &ucpd2;
#else
__weak const ucpd_bus_t *ucpd_cmd = &ucpd1;
#endif

#define UCPD_CMD_BUF_SIZE 256
#define UCPD_CMD_MAX_PACKET_SZ 64

static uint8_t *ucpd_cmd_buf = NULL;
static uint8_t *ucpd_cmd_msg;
static int ucpd_cmd_msg_sz;

static int ucpd_cmd_on_rx(void)
{
	printf("----%08d----\n", time_get(0));
	hexdump("ucpd", ucpd_cmd_msg, ucpd_cmd_msg_sz);
	return 0;
}

void ucpd_cmd_isr_on_rx(const ucpd_bus_t *ucpdx, enum ucpd_msg_type type,
	const void *payload, int size)
{
	int total = ucpd_cmd_msg - ucpd_cmd_buf + ucpd_cmd_msg_sz;
	total = total > (UCPD_CMD_BUF_SIZE - UCPD_CMD_MAX_PACKET_SZ) ?
		0 : total;

	ucpd_cmd_msg = &ucpd_cmd_buf[total];
	memcpy(ucpd_cmd_msg, payload, size);
	ucpd_cmd_msg_sz = size;
	sys_alarm(0, ucpd_cmd_on_rx);
}

static int cmd_ucpd_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"ucpd init              ucpd hw init\n"
		"ucpd ccget             get cc voltage status\n"
		"ucpd ccset [RD]        set cc pull to RD/RP, default=OPEN\n"
		"ucpd polar [CC1/2]     set cc line for tx/rx(default=CC1)\n"
		"ucpd recv              dump pd msg\n"
		"ucpd SOP hdr D0 D1 ..  tx pd msg(SOP/1/2/HRST/CRST/BIST)\n"
	};

	enum {
		CMD_SOP,
		CMD_SOP1,
		CMD_SOP2,
		CMD_SOP1_DEBUG,
		CMD_SOP2_DEBUG,
		CMD_CRST,
		CMD_SOP1_EXT,
		CMD_SOP2_EXT,
		CMD_HRST,
		CMD_BIST,

		CMD_INIT,
		CMD_SEND, //auto identify SID or EID
		CMD_RECV,
		CMD_CCGET,
		CMD_CCSET,
		CMD_POLAR,
	};

	static const char *cmd_list[] = {
		/*sub cmds for ucpd send*/
		"SOP",
		"SOP1",
		"SOP2",
		"SOP1_DEBUG",
		"SOP2_DEBUG",
		"CRST",
		"SOP1_EXT",
		"SOP2_EXT",
		"HRST",
		"BIST",

		"init",
		"send",
		"recv",
		"ccget",
		"ccset",
		"polar",
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_CNDS;
	int val;

	sys_verify(ucpd_cmd != NULL);
	emsg = CMD_ERR_PARA;
	switch(cmd) {
	case CMD_SOP:
	case CMD_SOP1:
	case CMD_SOP2:
		ucpd_cmd_msg_sz = 0;
		for(int i = 2; i < argc; i ++) {
			int data;
			sys_verify(!xtoi(argv[i], &data));
			if(i == 2) {
				memcpy(ucpd_cmd_buf + ucpd_cmd_msg_sz, &data, 2);
				ucpd_cmd_msg_sz += 2;
			}
			else {
				memcpy(ucpd_cmd_buf + ucpd_cmd_msg_sz, &data, 4);
				ucpd_cmd_msg_sz += 4;
			}
		}

		emsg = CMD_ERR_EXEC;
		sys_verify(!ucpd_cmd->send((enum ucpd_msg_type)cmd,
			ucpd_cmd_buf,
			ucpd_cmd_msg_sz
		));
		break;
	case CMD_HRST:
		ucpd_cmd->send(UCPD_MSG_HARD_RESET, NULL, 0);
		break;
	case CMD_CRST:
		ucpd_cmd->send(UCPD_MSG_CABLE_RESET, NULL, 0);
		break;
	case CMD_BIST:
		ucpd_cmd->send(UCPD_MSG_BIST_MODE_2, NULL, 0);
		break;

	case CMD_INIT:
		ucpd_cmd->init(NULL);
		ucpd_cmd->set_polarity(UCPD_POLARITY_CC1);
		break;
	case CMD_CCGET:
		{
			enum ucpd_voltage_status cc1, cc2;
			ucpd_cmd->get_cc(&cc1, &cc2);
			printf("<+0, {'cc1':'%s', 'cc2':'%s'}\n",
				ucpd_voltage_status_list[cc1],
				ucpd_voltage_status_list[cc2]
			);
			return 0;
		}
		break;
	case CMD_CCSET:
		{
			enum ucpd_pull cc_pull = UCPD_PULL_OPEN;
			if(argc > 2) {
				int pull = in_list_str(argv[2], ucpd_pull_list,
					sizeof(ucpd_pull_list) / sizeof(ucpd_pull_list[0])
				);
				sys_verify(pull >= 0);
				cc_pull = (enum ucpd_pull) pull;
			}
			emsg = CMD_ERR_EXEC;
			sys_verify(!ucpd_cmd->set_cc(cc_pull));
		}
		break;
	case CMD_POLAR:
		{
			int ccx = UCPD_POLARITY_CC1;
			if(argc > 2) {
				ccx = in_list_str(argv[2], ucpd_polarity_list,
					sizeof(ucpd_polarity_list) / sizeof(ucpd_polarity_list[0]));
				sys_verify(ccx >= 0);
			}
			ucpd_cmd->set_polarity((enum ucpd_polarity) ccx);
		}
		break;
	case CMD_RECV:
		{
			emsg = CMD_ERR_EXEC;
			if(ucpd_cmd_buf == NULL) {
				ucpd_cmd_buf = sys_malloc(UCPD_CMD_BUF_SIZE);
				sys_verify(ucpd_cmd_buf != NULL);
			}

			ucpd_cmd_msg = ucpd_cmd_buf;
			ucpd_cmd_msg_sz = 0;
			ucpd_cmd->ioctl(UCPD_IOCTL_ISR_RX, ucpd_cmd_isr_on_rx);
			ucpd_cmd->set_rx_enable(1);
		}
		break;
	default:
		sys_verify(1 == 0);
		break;
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_ucpd = {"ucpd", cmd_ucpd_func, "ucpd debug cmds"};
DECLARE_SHELL_CMD(cmd_ucpd)
