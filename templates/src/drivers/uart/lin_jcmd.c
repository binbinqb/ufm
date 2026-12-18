/*
 *	miaofng@2021-11-25 lin cmd i/f with json support
 */

#include "ulp/sys.h"
#include "shell/cmd.h"
#include <stdint.h>
#include <string.h>
#include <stdint.h>

#include "ulp/lin.h"
#include "cJSON.h"
#include "common/bitops.h"

typedef struct {
	uint8_t type : 3;
	uint8_t ch  : 2;
	uint8_t flush_tx: 1;
	uint8_t flush_rx: 1;
	uint8_t sync : 1; //used by master mode

	uint8_t with_filter: 1;
	uint8_t with_msg : 1;

	uint8_t pid_tx; //used by flush_tx/sync
	uint8_t pid_rx; //used by flush_rx

	//optional for init
	uint16_t baud; //max 19200bps
	uint8_t filter[8]; //rx id filter, 1->allow, range: 0-63

	//optional for send/recv
	lin_msg_t msg;
} jlin_cmd_t;

enum {
	CMD_INVALID,
	CMD_INIT,
	CMD_SEND,
	CMD_RECV,
};

static jlin_cmd_t jlin_cmd;

uart_bus_t *jlin_uart_list[] = {
#if CONFIG_DRIVER_UART0 == 1
	&uart0,
#endif
#if CONFIG_DRIVER_UART1 == 1
	&uart1,
#endif
#if CONFIG_DRIVER_UART2 == 1
	&uart2,
#endif
#if CONFIG_DRIVER_UART3 == 1
	&uart3,
#endif
#if CONFIG_DRIVER_UART4 == 1
	&uart4,
#endif
};

#define MAX_CH_NR (sizeof(jlin_uart_list) / sizeof(jlin_uart_list[0]))
static lin_bus_t *jlin_list[4] = {
	NULL,
	NULL,
	NULL,
	NULL,
};

static int jlin_parse_cmd_type(const char *name, int *type)
{
	int ecode = -1;
	const char *cmd_list[] = {
		"INVALID",
		"INIT",
		"SEND",
		"RECV",
		"SYNC",
	};

	int cmd = in_list_str(name, cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	sys_verify(cmd > 0);
	*type = cmd;

	ecode = 0;
error:
	return ecode;
}

static int jlin_parse_cmd(const char *json)
{
	/*
	{
		"cmd"      : "INIT",
		"ch"       : ch,
		"baud"     : baud,
		"sync"     : True or pid; //master only
		"flush_tx" : True or pid, //optional
		"flush_rx" : True or pid, //optional

		//optional, id in list will be received
		"filter" : [id0, id1, id2, ...]

		//optional, for send only
		"msg" : {
			"pid"   : lin_pid, //range: 0-63
			"data" : txdata,
			"cst"  : 1->enhanced cksum, //optional
			"ovw"  : 1->send = over-write mode, //optional
		}
	}
	*/

	int ecode = -1;
	int cmd_type = 0;
	cJSON *jcmd = NULL;
	cJSON *node = NULL;
	sys_verify(jcmd = cJSON_Parse(json));

	//parse cmd_type
	sys_verify(node = cJSON_GetObjectItem(jcmd, "cmd"));
	sys_verify(cJSON_IsString(node));
	sys_verify(!jlin_parse_cmd_type(node->valuestring, &cmd_type));
	jlin_cmd.type = (uint8_t) cmd_type;

	//parse ch
	sys_verify(node = cJSON_GetObjectItem(jcmd, "ch"));
	sys_verify(cJSON_IsNumber(node));
	jlin_cmd.ch = (uint8_t) node->valuedouble;
	sys_verify(jlin_cmd.ch < MAX_CH_NR);

	//parse baud
	if(cmd_type == CMD_INIT) {
		sys_verify(node = cJSON_GetObjectItem(jcmd, "baud"));
		sys_verify(cJSON_IsNumber(node));
		jlin_cmd.baud = (unsigned) node->valuedouble;
	}

	//parse optional filt
	jlin_cmd.with_filter = 0;
	if(cJSON_HasObjectItem(jcmd, "filter")) {
		jlin_cmd.with_filter = 1;
		memset(jlin_cmd.filter, 0x00, sizeof(jlin_cmd.filter));

		cJSON *jfilter = NULL;
		sys_verify(jfilter = cJSON_GetObjectItem(jcmd, "filter"));
		sys_verify(cJSON_IsArray(jfilter));
		cJSON_ArrayForEach(node, jfilter) {
			sys_verify(cJSON_IsNumber(node));
			uint8_t pid = (uint8_t) node->valuedouble;
			sys_verify(LIN_PID_IS_VALID(pid));
			bit_set(pid, jlin_cmd.filter);
		}
	}

	//parse optional msg
	jlin_cmd.with_msg = 0;
	if(cJSON_HasObjectItem(jcmd, "msg")) {
		jlin_cmd.with_msg = 1;
		memset(&jlin_cmd.msg, 0x00, sizeof(jlin_cmd.msg));

		cJSON *jmsg = NULL;
		cJSON *jdat = NULL;
		sys_verify(jmsg = cJSON_GetObjectItem(jcmd, "msg"));
		sys_verify(cJSON_IsObject(jmsg));

		//parse id
		sys_verify(node = cJSON_GetObjectItem(jmsg, "pid"));
		sys_verify(cJSON_IsNumber(node));
		jlin_cmd.msg.pid = (unsigned) node->valuedouble;

		//parse optional ext
		jlin_cmd.msg.cst = 0;
		if(cJSON_HasObjectItem(jmsg, "cst")) {
			sys_verify(node = cJSON_GetObjectItem(jmsg, "cst"));
			sys_verify(cJSON_IsBool(node));
			if(cJSON_IsTrue(node)) {
				jlin_cmd.msg.cst = 1;
			}
		}

		jlin_cmd.msg.ovw = 0;
		if(cJSON_HasObjectItem(jmsg, "ovw")) {
			sys_verify(node = cJSON_GetObjectItem(jmsg, "ovw"));
			sys_verify(cJSON_IsBool(node));
			if(cJSON_IsTrue(node)) {
				jlin_cmd.msg.ovw = 1;
			}
		}

		//parse data
		jlin_cmd.msg.dlc = 0;
		sys_verify(jdat = cJSON_GetObjectItem(jmsg, "data"));
		sys_verify(cJSON_IsArray(jdat));
		cJSON_ArrayForEach(node, jdat) {
			sys_verify(cJSON_IsNumber(node));
			jlin_cmd.msg.data[jlin_cmd.msg.dlc ++] = (uint8_t) node->valuedouble;
		}
	}

	//parse optional flush_tx
	jlin_cmd.flush_tx = 0;
	if(cJSON_HasObjectItem(jcmd, "flush_tx")) {
		sys_verify(node = cJSON_GetObjectItem(jcmd, "flush_tx"));
		if(cJSON_IsBool(node)) {
			jlin_cmd.flush_tx = cJSON_IsTrue(node);
			jlin_cmd.pid_tx = LIN_PID_ANY;
			if(jlin_cmd.with_msg) {
				jlin_cmd.pid_tx = jlin_cmd.msg.pid;
			}
		}
		else {
			sys_verify(cJSON_IsNumber(node));
			jlin_cmd.flush_tx = 1;
			jlin_cmd.pid_tx = (uint8_t) node->valuedouble;
		}
	}

	//parse optional flush_rx
	jlin_cmd.flush_rx = 0;
	if(cJSON_HasObjectItem(jcmd, "flush_rx")) {
		sys_verify(node = cJSON_GetObjectItem(jcmd, "flush_rx"));
		if(cJSON_IsBool(node)) {
			jlin_cmd.flush_rx = cJSON_IsTrue(node);
			jlin_cmd.pid_rx = LIN_PID_ANY;
		}
		else {
			sys_verify(cJSON_IsNumber(node));
			jlin_cmd.flush_rx = 1;
			jlin_cmd.pid_rx = (uint8_t) node->valuedouble;
		}
	}

	//parse optional sync
	jlin_cmd.sync = 0;
	if(cJSON_HasObjectItem(jcmd, "sync")) {
		sys_verify(node = cJSON_GetObjectItem(jcmd, "sync"));
		if(cJSON_IsBool(node)) {
			if(cJSON_IsTrue(node)) {
				jlin_cmd.sync = 1;
				sys_verify(jlin_cmd.with_msg);
				jlin_cmd.pid_tx = jlin_cmd.msg.pid;
			}
		}
		else {
			sys_verify(cJSON_IsNumber(node));
			jlin_cmd.sync = 1;
			jlin_cmd.pid_tx = (uint8_t) node->valuedouble;
		}
	}

	ecode = 0;
error:
	if(jcmd) cJSON_Delete(jcmd);
	return ecode;
}

static char* jlin_encode_msg(const lin_msg_t *msg)
{
	/*
	msg = {
		"pid"  : id_msg_rx,
		"cst"  : False,
		"err"  : False,
		"data" : [],
		"cksum": cksum,
	}
	*/
	char *result = NULL;
	cJSON *jmsg = NULL;
	cJSON *jdat = NULL;
	cJSON *node = NULL;
	sys_verify(jmsg = cJSON_CreateObject());
	sys_verify(node = cJSON_AddNumberToObject(jmsg, "pid", msg->pid));
	sys_verify(node = cJSON_AddNumberToObject(jmsg, "cksum", msg->cksum));
	sys_verify(node = cJSON_AddBoolToObject(jmsg, "cst", (msg->cst) ? 1 : 0));
	sys_verify(node = cJSON_AddBoolToObject(jmsg, "err", (msg->err) ? 1 : 0));
	sys_verify(jdat = cJSON_AddArrayToObject(jmsg, "data"));
	for(int i = 0; i < msg->dlc; i ++) {
		sys_verify(node = cJSON_CreateNumber(msg->data[i]));
		cJSON_AddItemToArray(jdat, node);
	}
	result = cJSON_PrintUnformatted(jmsg);

error:
	if(jmsg) cJSON_Delete(jmsg);
	return result;
}

int jlin_init(void)
{
	int ecode = -1;
	uart_bus_t *uart = jlin_uart_list[jlin_cmd.ch];
	lin_bus_t *lin = jlin_list[jlin_cmd.ch];
	if(lin == NULL) {
		lin = sys_malloc(sizeof(lin_bus_t));
		sys_verify(lin != NULL);
		memset(lin, 0x00, sizeof(lin_bus_t));
		jlin_list[jlin_cmd.ch] = lin;
	}

	sys_verify(!lin_init(lin, uart, jlin_cmd.baud));
	if(jlin_cmd.with_filter) {
		sys_verify(!lin_filt(lin, jlin_cmd.filter));
	}

	if(jlin_cmd.flush_tx) lin_flush_tx(lin, jlin_cmd.pid_tx);
	if(jlin_cmd.flush_rx) lin_flush_rx(lin, jlin_cmd.pid_rx);

	ecode = 0;
error:
	return ecode;
}

int jlin_send(void)
{
	int ecode = -1;
	lin_bus_t *lin = jlin_list[jlin_cmd.ch];
	sys_verify(lin != NULL);

	if(jlin_cmd.flush_tx) lin_flush_tx(lin, jlin_cmd.pid_tx);
	if(jlin_cmd.flush_rx) lin_flush_rx(lin, jlin_cmd.pid_rx);
	if(jlin_cmd.with_msg) sys_verify(!lin_send(lin, &jlin_cmd.msg));
	if(jlin_cmd.sync) sys_verify(!lin_sync(lin, jlin_cmd.pid_tx));

	ecode = 0;
error:
	return ecode;
}

int jlin_recv(lin_msg_t *msg)
{
	int ecode = -1;
	lin_bus_t *lin = jlin_list[jlin_cmd.ch];
	sys_verify(lin != NULL);

	if(jlin_cmd.flush_tx) lin_flush_tx(lin, jlin_cmd.pid_tx);
	if(jlin_cmd.flush_rx) lin_flush_rx(lin, jlin_cmd.pid_rx);
	if(jlin_cmd.sync) sys_verify(!lin_sync(lin, jlin_cmd.pid_tx));
	sys_verify(!lin_recv(lin, msg));

	ecode = 0;
error:
	return ecode;
}

static int cmd_jlin_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"jlin para			para is in json mode\n"
	};

	if(argc == 1) {
		printf(usage);
		return 0;
	}

	const char *emsg = CMD_ERR_PARA;
	if(argc > 1) {
		sys_verify(!jlin_parse_cmd(argv[1]));
		sys_verify(jlin_cmd.ch < sizeof(jlin_list)/sizeof(jlin_list[0]));
		//if(jlin_cmd.type == CMD_SEND) sys_verify(jlin_cmd.with_msg);

		emsg = CMD_ERR_EXEC;
		switch(jlin_cmd.type) {
		case CMD_INIT:
			sys_verify(!jlin_init());
			break;
		case CMD_SEND:
			sys_verify(!jlin_send());
			break;
		case CMD_RECV:
			if(!jlin_recv(&jlin_cmd.msg)) {
				char *json = jlin_encode_msg(&jlin_cmd.msg);
				sys_verify(json != NULL);
				printf("<+0, %s\n", json);
				sys_free(json);
			}
			else {
				printf("<+0, []\n");
			}
			return 0;
		default:
			sys_verify(1 == 0);
		}
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

const cmd_t cmd_jlin = {"jlin", cmd_jlin_func, "lin cmd i/f for python"};
DECLARE_SHELL_CMD(cmd_jlin)
