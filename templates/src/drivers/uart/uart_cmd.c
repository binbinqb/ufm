/*
 *	miaofng@2019-11-29 uart debug cmds
 *  miaofng@2020-03-29 add lin bus support
 *  - note: pls use cmd 'uds xx' for lin auto mode communication
 *  the lin routines here only for manual debug purpose
 *
 */

#include "ulp/sys.h"
#include "ulp/uart.h"
#include "shell/cmd.h"
#include "cJSON.h"
#include "ulp/console.h"
#include <stdint.h>
#include <string.h>
#include <stdint.h>

__weak uart_bus_t *uart_cmd = NULL;
static uart_cfg_t uart_cfg = {.baud = 115200};

#if CONFIG_UART_CMD_WITH_LIN == 1
__weak uint8_t lin_txpid = 0x3C;
__weak uint8_t lin_rxpid = 0x3D;
#endif

#define uart_rx_wait_ms_def 500
static void uart_hexdump(int wait_ms)
{
	int bytes = 0;
	time_t deadline = time_get(wait_ms);
	memset(sys_line, 0x00, sizeof(sys_line));
	while(time_left(deadline) > 0) {
		while(uart_cmd->poll()) {
			int c = uart_cmd->recv();
			if(bytes < sizeof(sys_line))
				sys_line[bytes ++] = (char) c;
			deadline = time_get(10);
		}
	}

	hexdump("RX", sys_line, bytes);
}

static int uart_send_dat(const char *argv)
{
	int ecode = -1;
	int bytes = strlen(argv);
	char *pmem, *data = NULL;
	sys_verify(data = sys_malloc(bytes + 1));
	strcpy(data, argv);
	pmem = data;

	while(1) {
		char *data_next = strchr(data, ',');
		if(data_next != NULL) {
			*data_next = '\0';
			data_next ++;
		}

		int value = 0;
		if(strstr(data, "0x") != NULL) {
			sys_verify(sscanf(data, "%x", &value));
		}
		else sys_verify(sscanf(data, "%d", &value));
		uart_cmd->send((int) value);

		if(data_next && (*data_next != '\0')) data = data_next;
		else break;
	}

	ecode = 0;

error:
	if(pmem) sys_free(pmem);
	return ecode;
}

static int uart_send_hex(const char *argv)
{
	int ecode = -1;
	int bytes = strlen(argv);
	int value;
	char *pmem, *data = NULL;
	sys_verify(data = sys_malloc(bytes + 1));
	strcpy(data, argv);
	pmem = data;

	while(1) {
		//remove prefix space
		while(*data == ' ') data ++;
		if(*data != '\0') {
			sys_verify(sscanf(data, "%x", &value));
			uart_cmd->send((int) value);
		}
		else break;
		data = strchr(data, ' ');
		if(data == NULL) break;
	}
	ecode = 0;

error:
	if(pmem) sys_free(pmem);
	return ecode;
}

#if CONFIG_COMMON_CJSON == 1
static int uart_recv_json(void)
{
	int ecode = -1;
	int items = 0;
	int *data = sys_line;
	char *json = NULL;
	cJSON *root = NULL;
	cJSON *jdat = NULL;

	if(uart_cmd->poll()) {
		while(uart_cmd->poll()) {
			data[items ++] = uart_cmd->recv();
			if(items >= sizeof(sys_line)) break;
		}
	}

	sys_verify(root = cJSON_CreateObject());
	sys_verify(jdat = cJSON_CreateIntArray(data, items));
	cJSON_AddItemToObject(root, "data", jdat);
	json = cJSON_PrintUnformatted(root);
	cJSON_Delete(root);
	root = NULL;
	//cmd_echo(items, json);
	printf("<%+d, ", items);
	puts(json);

	ecode = 0;
error:
	if(root) cJSON_Delete(root);
	if(json) cJSON_free(json);
	return ecode;
}

static int uart_send_json(const char *json)
{
	int ecode = -1;
	cJSON *jcmd = NULL;
	cJSON *jdat = NULL;
	cJSON *node = NULL;

#if CONFIG_UART_CMD_WITH_LIN == 1
	cJSON *jopts_lin = NULL;
	cJSON *jopts_lin_wait = NULL;
	cJSON *jopts_lin_xxx = NULL;
	uint8_t frame[8];
	int bytes = 0;
	int lin_yes = 0;
	int lin_wait_ms = 0;
	memset(frame, 0x00, sizeof(frame));
#endif

	sys_verify(jcmd = cJSON_Parse(json));
#if CONFIG_UART_CMD_WITH_LIN == 1
	lin_yes = cJSON_HasObjectItem(jcmd, "lin");
	if(lin_yes) {
		sys_verify(jopts_lin = cJSON_GetObjectItem(jcmd, "lin"));
		sys_verify(jopts_lin_wait = cJSON_GetObjectItem(jopts_lin, "wait_ms"));
		sys_verify(cJSON_IsNumber(jopts_lin_wait));
		lin_wait_ms = (int) jopts_lin_wait->valuedouble;

		int yes = cJSON_HasObjectItem(jopts_lin, "txpid");
		if(yes) {
			sys_verify(jopts_lin_xxx = cJSON_GetObjectItem(jopts_lin, "txpid"));
			lin_txpid = (uint8_t) jopts_lin_xxx->valuedouble;
			lin_rxpid = lin_txpid + 1;
		}

		yes = cJSON_HasObjectItem(jopts_lin, "rxpid");
		if(yes) {
			sys_verify(jopts_lin_xxx = cJSON_GetObjectItem(jopts_lin, "rxpid"));
			lin_rxpid = (uint8_t) jopts_lin_xxx->valuedouble;
		}
	}
#endif

	sys_verify(jdat = cJSON_GetObjectItemCaseSensitive(jcmd, "data"));
	cJSON_ArrayForEach(node, jdat) {
#if CONFIG_UART_CMD_WITH_LIN == 1
		if(lin_yes) {
			if(bytes < sizeof(frame)) frame[bytes ++] = (uint8_t) node->valuedouble;
			else break;
		}
		else
#endif
		uart_cmd->send((int) node->valuedouble);
	}

#if CONFIG_UART_CMD_WITH_LIN == 1
	if(lin_yes) {
		if(bytes > 0) {
			lin_bus_sync(uart_cmd, lin_txpid);
			lin_bus_send(uart_cmd, frame, bytes);
			if(lin_wait_ms > 0) sys_mdelay(lin_wait_ms);
		}
		lin_bus_sync(uart_cmd, lin_rxpid);
	}
#endif
	ecode = 0;

error:
	if(jcmd) cJSON_Delete(jcmd);
	return ecode;
}
#endif

#if CONFIG_UART_CMD_WITH_LIN == 1
static int uart_send_lin(const char *argv)
{
	int ecode = -1;
	int bytes = strlen(argv);
	int value;
	char *pmem, *data = NULL;
	uint8_t frame[8];

	sys_verify(data = sys_malloc(bytes + 1));
	strcpy(data, argv);
	pmem = data;

	bytes = 0;
	memset(frame, 0x00, sizeof(frame));
	for(int i = 0; i < 8; i ++) {
		//remove prefix space
		while(*data == ' ') data ++;
		if(*data != '\0') {
			sys_verify(sscanf(data, "%x", &value));
			frame[i] = (uint8_t) value;
			bytes ++;
		}
		else break;
		data = strchr(data, ' ');
		if(data == NULL) break;
	}

	lin_bus_sync(uart_cmd, lin_txpid);
	lin_bus_send(uart_cmd, frame, bytes);
	ecode = 0;

error:
	if(pmem) sys_free(pmem);
	return ecode;
}
#endif

static int uart_send_txt(const char *argv)
{
	uart_puts(uart_cmd, argv);
	return 0;
}

static int uart_send_txt_with_crln(const char *argv)
{
	uart_puts(uart_cmd, argv);
	uart_puts(uart_cmd, "\n");
	return 0;
}

static const char *uart_sender_names = "tTdhlj";
typedef int (*uart_sender_t)(const char *argv);
static const uart_sender_t uart_sender_list[] = {
	uart_send_txt_with_crln,
	uart_send_txt,
	uart_send_dat,
	uart_send_hex,
#if CONFIG_UART_CMD_WITH_LIN == 1
	uart_send_lin,
#else
	NULL,
#endif

#if CONFIG_COMMON_CJSON == 1
	uart_send_json,
#else
	NULL,
#endif
};

static uart_sender_t uart_sender_parse(const char *sender_name)
{
	uart_sender_t sender = NULL;
	char *searched = strchr(uart_sender_names, sender_name[0]);
	sys_verify(searched != NULL);
	sender = uart_sender_list[searched - uart_sender_names];

error:
	return sender;
}

static int cmd_uart_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"uart init [baud]               default to 115200bps\n"
#if CONFIG_UART_CMD_WITH_LIN == 1
		"uart init [baud] 0x3C [0x3D]   0x3C=txpid, 0x3D=rxpid\n"
		"uart send -l 'data'            data:='5E A0 28 7F', lin bus send\n"
#endif
		"uart send -t [-0] 'text'       send text+CRLR then dump(use -0 to avoid rx)\n"
		"uart send -T 'text'            send text then dump data received\n"
		"uart send -d 'data'            data:='0x5e,160,0x28,0x7f...'\n"
		"uart send -h 'data'            data:='5E A0 28 7F'\n"
#if CONFIG_COMMON_CJSON == 1
		"uart send -j 'json'            json:={\"data\":[]}\n"
#endif
		"uart recv                      dump data from uart\n"
#if CONFIG_UART_CMD_WITH_LIN == 1
		"uart recv -l                   lin mode recv\n"
#endif
#if CONFIG_COMMON_CJSON == 1
		"uart recv -j                   json mode recv\n"
		"such as:\n"
		"--- cpd-BMW enter into diag mode ---\n"
		"# uart init 19200\n"
		"# uart send -j '{\"data\": [94, 160, 40, 127]}' &50\n"
		"# uart recv -j\n"
		"<+8, {\"data\":[94,160,40,127,94,192,243,127]}\n"
		"# uart recv -j\n"
		"<+0, {\"data\":[]}\n"
#endif
#if CONFIG_UART_CMD_WITH_LIN == 1
		"--- cpd-FCA enter into diag mode ---\n"
		"# uart init 9600\n"
		"# uart send -l '04 02 27 01 00 00 00 00\n"
		"RX: 3C 04 02 27 01 00 00 00 00 D1 ... lookback data\n"
		"# uart recv -l\n"
		"RX: 7D 04 04 67 01 16 24 00 00 55\n"
#endif
	};

	const char *emsg = CMD_ERR_PARA;

	if(argc == 1) {
		printf(usage);
		return 0;
	}

	switch(argv[1][0]) {
	case 'i':
		uart_cfg.baud = 115200;
		if(argc > 2) {
			int baud;
			sys_verify(!xtoi(argv[2], &baud));
			sys_verify(baud > 0);
			uart_cfg.baud = baud;
		}

#if CONFIG_UART_CMD_WITH_LIN == 1
		uart_cfg.lin = 0;
		//uart init [baud] 0x3C [0x3D]
		if(argc > 3) {
			int pid = 0;
			uart_cfg.lin = 1;
			sys_verify(!xtoi(argv[3], &pid));
			lin_txpid = (uint8_t) pid;
			lin_rxpid = (uint8_t)(pid + 1);
			if(argc > 4) {
				sys_verify(!xtoi(argv[4], &pid));
				lin_rxpid = (uint8_t) pid;
			}
		}
#endif

		emsg = CMD_ERR_EXEC;
		sys_verify(!uart_cmd->init(&uart_cfg));
		break;

	case 's':
		//uart send -t/-T/-d/-h/-j [-x/-500] data
		sys_verify(argc >= 4);
		{
			uart_sender_t uart_send_xxx;
			int wait_ms = uart_rx_wait_ms_def;
			char *data = argv[3];
			if(argc > 4) {
				data = argv[4];
				sys_verify(argv[3][0] == '-');
				sys_verify(!xtoi(&argv[3][1], &wait_ms));
				sys_verify(wait_ms >= 0);
			}

			sys_verify(argv[2][0] == '-');
			uart_send_xxx = uart_sender_parse(&argv[2][1]);
			sys_verify(uart_send_xxx != NULL);

			emsg = CMD_ERR_EXEC;
			uart_flush(uart_cmd);
			sys_verify(!uart_send_xxx(data));

			//rx or not?
			if(wait_ms && (argv[2][1] != 'j')) {
				uart_hexdump(wait_ms);
			}
		}
		break;

	case 'r': {
			char rx_mode = '*';
			if(argc > 2) {
				sys_verify(argv[2][0] == '-');
				rx_mode = argv[2][1];
			}

			switch(rx_mode) {
#if CONFIG_UART_CMD_WITH_LIN == 1
			case 'l':
				lin_bus_sync(uart_cmd, lin_rxpid);
				uart_hexdump(0);
				return 0;
#endif

#if CONFIG_COMMON_CJSON == 1
			case 'j':
				emsg = CMD_ERR_EMEM;
				sys_verify(!uart_recv_json());
				return 0;
#endif
			default:
				uart_hexdump(0);
			}
		}
		break;

	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_uart = {"uart", cmd_uart_func, "uart debug cmds"};
DECLARE_SHELL_CMD(cmd_uart)
