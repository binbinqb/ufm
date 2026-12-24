/**
 * @file can_cmd.c
 * @brief Inspect and exercise configured CAN controllers from the shell.
 * @author miaofng
 * @date 2021-07-02
 */

#include "ulp/sys.h"
#include "shell/cmd.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ulp/can.h"
#if CONFIG_CANIF == 1
#include "canif.h"
#endif

/**
 * @brief Format one Classic CAN frame, or print it with a timestamp.
 * @param[out] dst A 64-byte destination, or NULL to print to the console.
 * @param[in]  msg Classic frame; invalid input leaves an empty destination.
 */
void can_msg_print(char *dst, const can_msg_t *msg)
{
	char local[64];
	char asc[9] = {0};
	char *line = dst;
	char ide = 'S';
	char rtr = ' ';

	if (dst == NULL)
		line = local;
	line[0] = '\0';
	if (msg == NULL || msg->dlc > 8U)
		return;

	if (msg->ide)
		ide = 'X';
	if (msg->rtr)
		rtr = 'R';
	int offset = sprintf(line, "0x%08X %c%c", msg->id, ide, rtr);
	/* Preserve the existing nine-column display, including the separator. */
	for (unsigned i = 0; i < 9U; ++i) {
		if (i < msg->dlc) {
			unsigned ch = msg->data[i];
			offset += sprintf(line + offset, " %02X", ch);
			asc[i] = '.';
			if (ch > 0x1FU && ch < 0x7FU)
				asc[i] = (char)ch;
		} else {
			offset += sprintf(line + offset, "   ");
		}
	}
	sprintf(line + offset, "%s", asc);
	if (dst == NULL) {
#if CONFIG_CPU_CVM0146 == 1
		const uint32_t printed_ms = time_now_ms();
#else
		const time_t printed_ms = time_get(0);
#endif
		printf("%08.3f: %s\n", printed_ms / 1000.0, line);
	}
}

#if CONFIG_CPU_CVM0146 == 1
/* CVM0146 has CAN0..CAN3: use the first enabled instance as the command bus */
__weak const can_bus_t *can_cmd =
#if CONFIG_DRIVER_CAN0 == 1
	&can0;
#elif CONFIG_DRIVER_CAN1 == 1
	&can1;
#elif CONFIG_DRIVER_CAN2 == 1
	&can2;
#elif CONFIG_DRIVER_CAN3 == 1
	&can3;
#else
	NULL;
#endif
#else
__weak const can_bus_t *can_cmd = &can1;
#endif

#if CONFIG_CPU_CVM0146 == 1
static const can_bus_t *const buses[4] = {
#if CONFIG_DRIVER_CAN0 == 1
	[0] = &can0,
#endif
#if CONFIG_DRIVER_CAN1 == 1
	[1] = &can1,
#endif
#if CONFIG_DRIVER_CAN2 == 1
	[2] = &can2,
#endif
#if CONFIG_DRIVER_CAN3 == 1
	[3] = &can3,
#endif
};
static volatile struct {
	unsigned count;
	can_msg_t last;
} monitor[4];

/* Debug-only raw register view. This command never writes a CAN register. */
static void can_dump_regs(unsigned channel, const FlexCanRegType *reg)
{
	const uint32_t mcr = reg->MCR;

	printf("CAN%u MCR=%08lX CTRL1=%08lX CTRL2=%08lX CBT=%08lX\n",
		channel,
		(unsigned long)mcr, (unsigned long)reg->CTRL1,
		(unsigned long)reg->CTRL2, (unsigned long)reg->CBT);
	printf("  MDIS=%u FRZ=%u HALT=%u FRZACK=%u NOTRDY=%u LPMACK=%u\n",
		(unsigned)((mcr & FLEXCAN_MCR_MDIS_MASK) != 0),
		(unsigned)((mcr & FLEXCAN_MCR_FRZ_MASK) != 0),
		(unsigned)((mcr & FLEXCAN_MCR_HALT_MASK) != 0),
		(unsigned)((mcr & FLEXCAN_MCR_FRZACK_MASK) != 0),
		(unsigned)((mcr & FLEXCAN_MCR_NOTRDY_MASK) != 0),
		(unsigned)((mcr & FLEXCAN_MCR_LPMACK_MASK) != 0));
	printf("  IMASK1=%08lX IFLAG1=%08lX\n",
		(unsigned long)reg->IMASK1, (unsigned long)reg->IFLAG1);
	/* CAN2/CAN3 have only one RAM block (32 mailboxes); their IMASK2 and
	 * IFLAG2 register space is absent and a read faults on the device. */
	if (channel < 2) {
		printf("  IMASK2=%08lX IFLAG2=%08lX\n",
			(unsigned long)reg->IMASK2, (unsigned long)reg->IFLAG2);
	}
	printf("  ESR1=%08lX ESR2=%08lX ECR=%08lX\n",
		(unsigned long)reg->ESR1, (unsigned long)reg->ESR2,
		(unsigned long)reg->ECR);
}

static void monitor_rx(const can_bus_t *bus, can_msg_t *msg)
{
	for (int i = 0; i < 4; ++i) {
		if (bus == buses[i]) {
			monitor[i].last = *msg;
			monitor[i].count++;
			break;
		}
	}
}
#endif

static int cmd_can_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"can init [baud [silent]]     can init(default = 500K,0)\n"
#if CONFIG_CPU_CVM0146 == 1
		"can bus 0..3                 select CVM0146 controller\n"
		"can irq [on|off]             monitor RX interrupts and last frame\n"
		"can status                   read state, TEC, REC and events\n"
		"can regs                     debug: dump CVM0146 registers (may consume ESR1 flags)\n"
		"can init baud silent loopback  set internal loopback (0 or 1)\n"
#endif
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
#if CONFIG_CANIF == 1
	canif_channel_t *port = canif_find(can_cmd);
	if (port && (cmd == CMD_INIT || cmd == CMD_RECV || cmd == CMD_REXT ||
	             cmd == CMD_FILT || cmd == CMD_FEXT))
		cmd_return_e_cnds("CanIf owns RX and configuration, use can irq on");
#endif

#if CONFIG_CPU_CVM0146 == 1
	if (!strcmp(argv[1], "irq")) {
		int i = 0;
		while (i < 4 && buses[i] != can_cmd)
			++i;
		sys_verify(i < 4 && can_cmd);
		if (argc == 3) {
			int on = !strcmp(argv[2], "on");
			sys_verify(on || !strcmp(argv[2], "off"));
			can_rx_handler_t handler = NULL;
			if (on)
				handler = monitor_rx;
#if CONFIG_CANIF == 1
			if (port)
				port->observer = handler;
			else
#endif
				sys_verify(!can_cmd->ioctl(CAN_IOCTL_ISR_RX0, handler));
		} else
			sys_verify(argc == 2);
		uint32_t mask = __get_PRIMASK();
		__disable_irq();
		unsigned count = monitor[i].count;
		can_msg_t last = monitor[i].last;
		__set_PRIMASK(mask);
		char line[64] = {0};
		if (count)
			can_msg_print(line, &last);
		cmd_return("rx_irq=%u %s", count, line);
	}
	if (!strcmp(argv[1], "status")) {
		can_status_t status;
		sys_verify(can_cmd && can_cmd->status && !can_cmd->status(&status));
		cmd_return("state=%u TEC=%u REC=%u events=0x%04X",
			status.state, status.tec, status.rec, status.events);
	}
	if (!strcmp(argv[1], "regs")) {
		unsigned channel = 0;

		if (argc != 2 || !can_cmd || !can_cmd->regs) {
			emsg = CMD_ERR_PARA;
			goto error;
		}
		while (channel < 4 && buses[channel] != can_cmd)
			++channel;
		if (channel == 4) {
			emsg = CMD_ERR_EXEC;
			goto error;
		}
		can_dump_regs(channel, (const FlexCanRegType *)can_cmd->regs);
		return 0;
	}
	if (!strcmp(argv[1], "bus")) {
		emsg = CMD_ERR_PARA;
		sys_verify(argc == 3 && argv[2][0] >= '0' && argv[2][0] <= '3' && !argv[2][1]);
		int index = argv[2][0] - '0';
		sys_verify(buses[index] != NULL);
		can_cmd = buses[index];
		cmd_return("CAN%d", index);
	}
#endif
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
#if CONFIG_CPU_CVM0146 == 1
			sys_verify(baud > 0 && baud <= 1000000 && (silent == 0 || silent == 1));
			if (argc > 4) {
				sys_verify(argc == 5 && (!strcmp(argv[4], "0") || !strcmp(argv[4], "1")));
				cfg.loopback = argv[4][0] == '1';
			}
#endif
			if (baud < 999)
				baud *= 1000;

			cfg.baud = baud;
			cfg.silent = silent;
			can_cmd->init(&cfg);
#if CONFIG_CPU_CVM0146 == 1
			/* A returned void init is not evidence that the controller is ready. */
			can_status_t status;
			emsg = CMD_ERR_EXEC;
			sys_verify(can_cmd->status != NULL);
			sys_verify(can_cmd->status(&status) == 0);
#endif
		}
		break;
	case CMD_SEND:
	case CMD_SEXT:
		{
			can_msg_t msg = {.rtr = 0};
			if (cmd == CMD_SEXT)
				msg.ide = 1;
			sys_verify(argc > 2);
			sys_verify(sscanf(argv[2], "%x", &msg.id) == 1);
			sys_verify(argc <= 11);
			msg.dlc = argc - 3;
			for(int i = 0; i < msg.dlc; i ++) {
				sys_verify(sscanf(argv[3 + i], "%x", &val) == 1);
				sys_verify((unsigned)val <= 0xff);
				msg.data[i] = (uint8_t) val;
			}

			//send it ...
			emsg = CMD_ERR_EXEC;
#if CONFIG_CANIF == 1
			if (port) {
				sys_verify(!canif_send(port->channel, &msg));
			} else
#endif
			{
				sys_verify(!can_cmd->send(&msg));
			}
		}
		break;
	case CMD_RECV:
	case CMD_REXT:
		{
			if(!cmd_is_repeated()) {
				if(argc > 2) {
					can_filter_t filter = {.msk = CAN_MSK_SID};
					sys_verify(sscanf(argv[2], "%x", &filter.cid) == 1);
					if(argc > 3) sys_verify(sscanf(argv[3], "%x", &filter.msk) == 1);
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

			sys_verify((argc & 0x01) == 0 && nfilter <= 4);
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

DECLARE_CMD(cmd_can) = {"can", cmd_can_func, "can cmds"};
