/*
 *	miaofng@2021-07-02 'can' cmd initial version
 */

#include "ulp/sys.h"
#include "shell/cmd.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ulp/can.h"

//print to console if str is NULL
void can_msg_print(char *dst, const can_msg_t *msg)
{
	char asc[9];
	char *line = dst ? dst : sys_malloc(64);
	sys_assert(line != NULL);
	const char *s_ide = msg->ide ? "X" : "S";
	const char *s_rtr = msg->rtr ? "R" : " ";
	int ofs = sprintf(line, "0x%08X %s%s", msg->id, s_ide, s_rtr);
	for(int i = 0; i < 9; i ++) {
		if(i < msg->dlc) {
			int chr = msg->data[i];
			chr &= 0xFF;
			ofs += sprintf(line + ofs, " %02X", chr);
			asc[i] = (chr > 0x1f && chr < 0x7f)? chr : '.';
		}
		else {
			ofs += sprintf(line + ofs, "   ");
			asc[i] = 0;
		}
	}

	sprintf(line + ofs, "%s", asc);
	if(dst == NULL) {
		printf("%08.3f: %s\n", time_get(0)/1000.0, line);
		sys_free(line);
	}
}

__weak const can_bus_t *can_cmd = &can1;

static int cmd_can_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"can init [baud [silent]]     can init(default = 500K,0)\n"
		"can send id d0 d1 ...        id/d0/d1 are in hex format\n"
		"can sext id d0 d1 ...        send ext frame\n"
		"can recv [id [mask]]         can monitor(apply the filter if exist)\n"
		"can rext [id [mask]]         can monotor for ext frame only\n"
		"can filt [cid0 msk0 ...]     apply can filter(default = accept all)\n"
		"can fext [cid0 msk0 ...]     apply can filter(extend frame)\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_INIT,
		CMD_SEND, //auto identify SID or EID
		CMD_RECV,
		CMD_SEXT,
		CMD_REXT,
		CMD_FILT,
		CMD_FEXT,
	};

	const char *cmd_list[] = {
		"init",
		"send",
		"recv",
		"sext",
		"rext",
		"filt",
		"fext"
	};

	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_CNDS;
	int val;

	sys_verify(can_cmd != NULL);
	emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_INIT:
		{
			can_cfg_t cfg = CAN_CFG_DEF;
			int baud = 500000;
			int silent = 0;
			if(argc > 2) sys_verify(sscanf(argv[2], "%d", &baud) == 1);
			if(argc > 3) sys_verify(sscanf(argv[3], "%d", &silent) == 1);
			baud *= (baud < 999) ? 1000 : 1;

			cfg.baud = baud;
			cfg.silent = silent;
			can_cmd->init(&cfg);
		}
		break;
	case CMD_SEND:
	case CMD_SEXT:
		{
			can_msg_t msg = {.rtr = 0};
			msg.ide = cmd == CMD_SEXT ? 1 : 0;
			sys_verify(argc > 2);
			sys_verify(sscanf(argv[2], "%x", &msg.id) == 1);
			msg.dlc = argc - 3;
			sys_verify(msg.dlc <= 8);
			for(int i = 0; i < msg.dlc; i ++) {
				sys_verify(sscanf(argv[3 + i], "%x", &val) == 1);
				msg.data[i] = (uint8_t) val;
			}

			//send it ...
			emsg = CMD_ERR_EXEC;
			sys_verify(!can_cmd->send(&msg));
		}
		break;
	case CMD_RECV:
	case CMD_REXT:
		{
			if(!cmd_is_repeated()) {
				if(argc > 2) {
					can_filter_t filter = {.msk = CAN_MSK_SID};
					sys_verify(sscanf(argv[2], "%x", &filter.cid) == 1);
					if(argc > 3) sys_verify(sscanf(argv[2], "%x", &filter.msk) == 1);
					else {
						uint32_t cid = (uint32_t) filter.cid;
						if(cid > CAN_MSK_SID) {
							filter.msk = CAN_MSK_EID;
						}
					}

					if(cmd == CMD_REXT) {
						filter.cid |= CAN_MSK_IDE;
						filter.msk |= CAN_MSK_IDE;
					}

					emsg = CMD_ERR_EXEC;
					sys_verify(!can_cmd->filt(&filter, 1));
				}
			}

			can_msg_t msg;
			emsg = CMD_ERR_EXEC;
			if(!can_cmd->recv(&msg)) {
				can_msg_print(NULL, &msg);
			}
			return 0;
		}
		break;
	case CMD_FILT:
	case CMD_FEXT:
		{
			can_filter_t filter[4];
			uint32_t nfilter = (argc - 2) >> 1;
			argv = &argv[2]; //shift to cmd para

			sys_verify((argc & 0x01) == 0);
			memset(filter, 0x00, sizeof(filter));

			for(int i = 0; i < nfilter; i ++) {
				sys_verify(!xtoi(argv[(i << 1) + 0], (int *) &filter[i].cid));
				sys_verify(!xtoi(argv[(i << 1) + 1], (int *) &filter[i].msk));
				if(cmd == CMD_FEXT) filter[i].cid |= CAN_CID_IDE;
			}

			emsg = CMD_ERR_EXEC;
			sys_verify(!can_cmd->filt(filter, nfilter));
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

const cmd_t cmd_can = {"can", cmd_can_func, "can cmds"};
DECLARE_SHELL_CMD(cmd_can)
