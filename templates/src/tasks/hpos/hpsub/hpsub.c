/**
 *  hpsub.c
 *  miaofng@2020-10-13 initial version
 *  note:
 *  1, fifo@ch340e = 64bytes!!!
 *
 *  principal:
 *  1, sent sub broadcast frame every 100mS(to sync mulitiple base/TDMA)
 *  2, recv card status
 *
 *  miaofng@2021-09-16 change policy to ack only when requested
 *  each hpbase will request before sending
 *  then hpsub tells the time delta between this request and expection
 *  led policy:
 *  1, ry = lost link with server
 *  2, gy = processing base reports
 *
 */

#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include <string.h>
#include "shell/shell.h"
#include "shell/cmd.h"
#include "hpsub.h"
#include "hp433.h"
#include "ulp/nvm.h"

/*when list_bid = ALL, only show base events
else only show card events*/
hpsub_debug_t hpsub_debug;
uint8_t hpsub_stop;
uint32_t hpsub_timestamp = 0;

hpsub_config_t hpsub_config __nvm;
const hpsub_config_t hpsub_config_def = {
	.sid = 1,
	.kbps = HPOS_433_KBPS,
	.pdbm = HPOS_433_PDBM,
	.txch = HPOS_433_CH_BROADCAST_DEF,
};

GPIO_DECLARE(GPIO_PP0, PB03, LED_G) //led
GPIO_DECLARE(GPIO_PP0, PA15, LED_R)
GPIO_DECLARE(GPIO_PP0, PA01, ALARM)
GPIO_DECLARE_AF7(GPIO_AFPP, PA09, CNSL_TXD)
GPIO_DECLARE_AF7(GPIO_AFIN, PA10, CNSL_RXD)

GPIO_DECLARE(GPIO_PP0, PB00, 485_SEL)
GPIO_DECLARE(GPIO_PP0, PA03, 485_NEN)

void hpsub_print_config(void)
{
	printf("<+0, {'ssid':%d, 'hwid':%d, 'dbm':%d, 'kbps':%d, 'freq':%.3f}\n",
		SID2SSID(hpsub_config.sid),
		hpsub_config.sid,
		hpsub_config.pdbm,
		hpsub_config.kbps,
		HPOS_433_FREQ(hpsub_config.sid)
	);
}

static int hpsub_on_bell_timeout(void)
{
	gpio_set("ALARM", 0);
	return 0;
}

int hpsub_warn_sub(uint16_t sid)
{
	int ecode = -1;
	sys_verify((sid == 0) || (sid == hpsub_config.sid));
	sys_verify(!sys_alarm(HPSUB_BELL, hpsub_on_bell_timeout));
	gpio_set("ALARM", 1);
	ecode = 0;
error:
	return ecode;
}

static int hpsub_on_host_lost(void)
{
	led_on(LED_ERR);
	hpsub_stop = 1;
	return 0;
}

/*
encryption algo:
1, rasp send (tick, stop_req)
2, stop_req = month_y | stop(month_y.current_month must be 1, or host_lost error)

def __init__(self, **args):
	self.soft = self.cmd_idn("soft")
	rasp = int(self.soft, 16)
	self.rasp = self.cmd_rasp(rasp)

def cmd_tick(self, tick = 0, ncids = None, **args):
	key = settings.key
	if "key" in args: key = args["key"]
	key = (settings.key >> 1) ^ 0x755e61d <-- note: value of key here is month_y in fact!!!
	key = key ^ self.rasp //only for puzzle purpose
	stop_req = (key << 1) | stop_req

such as: if key == 0x0EABD3C4, then
In [4]: hex((0x0EABD3C4 >> 1) ^ 0x755E61D)
Out[4]: '0xfff'
month_y = 11~0 (1 yr start from '2022-01-01')

to generate key:
key = (month_y ^ 0x755E61D) << 1
such as when month_y = 0xfff, then:
In [1]: hex((0xfff ^ 0x755E61D) << 1)
Out[1]: '0xeabd3c4'
*/

typedef union {
	struct {
		uint32_t stop : 1;
		uint32_t month_y : 31; //month [2022/01 ~ 2024/06, > 2024/06]
	};
	uint32_t word;
} hpsub_stop_req_t;

static int hpsub_on_host_tick(uint32_t timestamp, uint32_t stop_req)
{
	int ecode = -1;
	hpsub_stop_req_t req = {.word = stop_req};

	if(shell_is_muted(NULL)) {
		/*
		In [24]: hex(int(time.mktime(time.strptime("2022-01-01", "%Y-%m-%d"))))
		Out[24]: '0x61cf2900'
		In [25]: hex(int(time.mktime(time.strptime("2022-01-02", "%Y-%m-%d"))))
		Out[25]: '0x61d07a80'
		In [26]: (0x61d07a80 - 0x61cf2900) / 3600
		Out[26]: 24.0
		*/
		sys_verify(timestamp > hpsub_timestamp); //check timestamp always inc
		hpsub_timestamp = timestamp;
		sys_verify(timestamp > 0x61cf2900); //check timestamp > 2022-01-01
		{
			uint32_t delta_month = timestamp - 0x61cf2900; //unit: S
			delta_month /= (3600 * 24 * 30);
			delta_month = (delta_month > 30) ? 30 : delta_month;

			req.month_y ^= hpsub_config.rasp;
			sys_verify(req.month_y & (1 << delta_month)); //check month allow
		}
	}

	sys_verify(!sys_alarm(HPSUB_LOST, hpsub_on_host_lost));
	led_off(LED_ERR);
	hpsub_stop = req.stop;
	ecode = 0;
error:
	if(ecode) hpsub_on_host_lost();
	return ecode;
}

static void hpsub_init(int verify_config)
{
	hpsub_stop = 0;
	memset(&hpsub_debug, 0x00, sizeof(hpsub_debug));
	led_on(LED_SYS);
	led_on(LED_ERR);
	if(verify_config) {
		if(nvm_is_null() || (hpsub_config.magic != HPSUB_CONFIG_MAGIC)) {
			sys_error("hpsub_config is corrupt, using default ...\n");
			memcpy(&hpsub_config, &hpsub_config_def, sizeof(hpsub_config));
		}

		#if 1
		//hpsub_print_config();
		printf(" SSID = %10d (%d@hwid)\n", SID2SSID(hpsub_config.sid), hpsub_config.sid);
		printf(" PDBM = %10d dbm\n", hpsub_config.pdbm);
		printf(" KBPS = %10d kbps\n", hpsub_config.kbps);
		printf(" F433 = %10.6f MHz\n", HPOS_433_FREQ(hpsub_config.sid));
		printf(" ADDR = 0x%08X\n", HPOS_433_ACMD(hpsub_config.sid));
		printf(" TXCH = %10d\n", hpsub_config.txch);
		#endif
	}

	hpsub_bases_init();
	hp433_init();
	led_off(LED_ERR);
	led_flash(LED_SYS);
	hpsub_on_host_tick(0, 0);
}

int main(void)
{
	sys_init();
	shell_mute(NULL);
	hpsub_init(1);
	while(1) {
		sys_update();
	}
}

//to avoid card keep warning state in case rasp run error
int hpsub_on_warn_cards_timeout(void)
{
	hpsub_warn_card_empty_all();
	return 0;
}

static int cmd_warn_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"warn sub sid [sid1] ...         bell subs\n"
		"warn base bid [bid1] ...        warn bases\n"
		"warn card [cid0] [cid1] ...     warn cards(empty all 1st)\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		WARN_SID,
		WARN_BID,
		WARN_CID,
	};

	const char *cmd_list[] = {"sub", "base", "card"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	int xid;
	if(cmd == WARN_CID) {
		sys_alarm(HPSUB_WMS, hpsub_on_warn_cards_timeout);
		hpsub_warn_card_empty_all();
	}
	else sys_verify(argc > 2);

	for(int i = 2; i < argc; i ++) {
		emsg = CMD_ERR_PARA;
		sys_verify(!xtoi(argv[i], &xid));

		switch(cmd) {
		case WARN_SID:
			if(xid) sys_verify(HPOS_SID_IS_VALID(xid));
			emsg = CMD_ERR_EXEC;
			sys_verify(!hpsub_warn_sub(xid));
			break;
		case WARN_BID:
			if(xid) sys_verify(HPOS_BID_IS_VALID(xid));
			emsg = CMD_ERR_EXEC;
			sys_verify(!hpsub_warn_base(xid));
			break;
		case WARN_CID:
			sys_verify(HPOS_CID_IS_VALID(xid));
			emsg = CMD_ERR_EXEC;
			sys_verify(!hpsub_warn_card(xid));
			break;
		default:
			emsg = CMD_ERR_PARA;
			sys_verify(1 == 0);
		}
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

const cmd_t cmd_warn = {"warn", cmd_warn_func, "cmds for warn sub/base/card"};
DECLARE_SHELL_CMD(cmd_warn)

static int cmd_list_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"list base [bid]                 show every base rpts received\n"
		"list card [cid] [bid]           show every card rpts received\n"
		"list stat [bid]                 show base only when its status changed\n"
		"list echo [bid]                 show echo info to specified base\n"
		"list read [cid]                 emulate cmd 'hpsub read'\n"
	};

	memset(&hpsub_debug, 0x00, sizeof(hpsub_debug));
	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_LIST_BASE,
		CMD_LIST_CARD,
		CMD_LIST_STAT,
		CMD_LIST_ECHO,
		CMD_LIST_READ,
	};

	const char *cmd_list[] = {"base", "card", "stat", "echo", "read"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;
	int xid1 = 0, xid2 = 0;
	if(argc > 2) sys_verify(!xtoi(argv[2], &xid1));
	if(argc > 3) sys_verify(!xtoi(argv[3], &xid2));

	switch(cmd) {
	case CMD_LIST_BASE:
	case CMD_LIST_STAT:
		hpsub_debug.bid = xid1;
		hpsub_debug.bid_y = argc > 2;
		hpsub_debug.y = 1;
		if(cmd == CMD_LIST_BASE) hpsub_debug.list_base = 1;
		else hpsub_debug.list_stat = 1;
		break;
	case CMD_LIST_CARD:
		hpsub_debug.bid = xid2;
		hpsub_debug.cid = xid1;
		hpsub_debug.bid_y = argc > 3;
		hpsub_debug.cid_y = argc > 2;
		hpsub_debug.y = 1;
		hpsub_debug.list_card = 1;
		break;
	case CMD_LIST_ECHO:
		hpsub_debug.bid = xid1;
		hpsub_debug.bid_y = argc > 2;
		hpsub_debug.bid = xid1;
		hpsub_debug.y = 1;
		hpsub_debug.list_echo = 1;
		break;
	case CMD_LIST_READ:
		{
			hpsub_base_t *base;
			hp433_rpt_card_t card;
			base = hpsub_bases_search_not_empty();
			if(base) {
				while(1) {
					if(hpsub_pop_card(base, &card))
						break;

					if((xid1 == 0) || (card.cid == xid1)) {
						hpsub_print_card(&card, base->info.bid);
					}
				}
			}
		}
		return 0;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
	shell_pause(NULL, 0);

error:
	cmd_error(emsg);
}

const cmd_t cmd_list = {"list", cmd_list_func, "various debug info display"};
DECLARE_SHELL_CMD(cmd_list)

static void cmd_hpsub_read(hpsub_base_t *base, int max_to_read)
{
	hp433_rpt_card_t card;
	if(shell_is_muted(NULL)) {
		//auto mode, note [X,Y,] issue for json
		printf("<+0, {'bid': %d, 'rpts':[", base->info.bid);
		if((hpsub_stop == 0) || (hpsub_config.rasp == 0)) {
			for(int i = 0; i < max_to_read; i ++) {
				if(hpsub_pop_card(base, &card))
					break;
				printf("%u,", card.word);
			}
		}
		printf("]}\n");
	}
	else {
		//manual mode
		printf("================base #%d================\n", base->info.bid);
		for(int i = 0; i < max_to_read; i ++) {
			if(hpsub_pop_card(base, &card))
				break;
			hpsub_print_card(&card, base->info.bid);
		}
		printf("\n");
	}
}

static int cmd_hpsub_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"hpsub ssid [xxx [pdbm [kbps]]   xxx=1~1023,pdbm=0/5/10/15/20,kbps=1-100\n"
		"hpsub pdbm 0-20                 0-20db\n"
		"hpsub kbps 2-100                datarate=2-100kbps\n"
		"hpsub txch 0-63                 to change broadcast ch\n"
		"hpsub tick [stop [stamp]]       refresh red led\n"
		"hpsub show [bid]                read/show all base info\n"
		"hpsub soft [bid]                show base soft version info\n"
		"hpsub read [5]                  read/show card info\n"
		"hpsub wait 50                   set max allowed wait_ms without resync\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_HWID,  //=code_transform(ssid) linear with freq
		CMD_SSID,
		CMD_PDBM,
		CMD_KBPS,
		CMD_TXCH,
		CMD_SHOW,
		CMD_SOFT,
		CMD_TICK,
		CMD_READ,
		CMD_WAIT,
		CMD_RASP, /*get/set rasp variable*/
	};

	const char *cmd_list[] = {"hwid", "ssid", "pdbm", "kbps", "txch", "show", "soft", "tick", "read", "wait", "rasp"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;
	int ival;

	switch(cmd) {
	case CMD_SSID:
		if(argc > 2) {
			sys_verify(!xtoi(argv[2], &ival));
			sys_verify(HPOS_SID_IS_VALID(ival));
			hpsub_config.sid = SSID2SID(ival);
			hpsub_config.magic = HPSUB_CONFIG_MAGIC;
			if(argc > 3) {
				sys_verify(!xtoi(argv[3], &ival));
				hpsub_config.pdbm = ival;
				if(argc > 4) {
					sys_verify(!xtoi(argv[4], &ival));
					hpsub_config.kbps = ival;
				}
			}
		}
		printf("<+0, {'ssid':%d, 'pdbm':%d, 'kbps':%d}\n",
			SID2SSID(hpsub_config.sid),
			hpsub_config.pdbm,
			hpsub_config.kbps
		);
		return 0;
	case CMD_PDBM:
		sys_verify(argc >= 2);
		sys_verify(!xtoi(argv[2], &ival));
		hpsub_config.pdbm = ival;
		break;
	case CMD_KBPS:
		sys_verify(argc >= 2);
		sys_verify(!xtoi(argv[2], &ival));
		hpsub_config.kbps = ival;
		break;
	case CMD_TXCH:
		sys_verify(argc >= 2);
		sys_verify(!xtoi(argv[2], &ival));
		sys_verify(ival <= 63);
		hpsub_config.txch = ival;
		break;
	case CMD_TICK:
		{
			int stop_req = 0, timestamp = 0;
			if(argc > 2) sys_verify(!xtoi(argv[2], &stop_req));
			if(argc > 3) sys_verify(!xtoi(argv[3], &timestamp));
			int ecode = hpsub_on_host_tick(timestamp, stop_req);
			emsg = CMD_ERR_CNDS;
			sys_verify(!ecode);
		}
		break;

	case CMD_SHOW:
		if(shell_is_muted(NULL)) { //called by rasp
			printf("<+0, [");
			for(int i = 0; i < HPSUB_NBASE; i ++) {
				printf("%u,", hpsub_bases[i].info.word);
			}
			printf("]\n");
		}
		else {
			printf("================base_list================\n");
			for(int i = 0; i < HPSUB_NBASE; i ++) {
				hpsub_base_t *base = &hpsub_bases[i];
				if(base->info.bid) hpsub_print_base(base);
			}
			printf("\n");
		}
		return 0;

	case CMD_SOFT:
		sys_verify(argc > 2);
		{
			hpsub_base_t *base;
			int bid;
			sys_verify(!xtoi(argv[2], &bid));
			base = hpsub_base_search(bid);
			sys_verify(base != NULL);
			printf("<+0, %08x\n", base->version);
		}
		return 0;

	case CMD_READ:
		{
			hpsub_base_t *base;
			int max_to_read = 5;
			if(argc > 2) sys_verify(!xtoi(argv[2], &max_to_read));
			emsg = CMD_ERR_CNDS;
			base = hpsub_bases_search_not_empty();
			if(base == NULL) printf("<+0, {}\n");
			else cmd_hpsub_read(base, max_to_read);
		}
		return 0;

	case CMD_RASP:
		if(argc > 2) {
			sys_verify(!xtoi(argv[2], &ival));
			hpsub_config.rasp = ival;
		}
		printf("<+0, 0x%08X\n", hpsub_config.rasp);
		return 0;
	default:
		sys_verify(1 == 0);
		break;
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

const cmd_t cmd_hpsub = {"hpsub", cmd_hpsub_func, "hpsub cmds"};
DECLARE_SHELL_CMD(cmd_hpsub)
