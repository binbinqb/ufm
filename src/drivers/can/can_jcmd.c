/*
 *	miaofng@2021-11-18 can cmd i/f with json support
 */

#include "ulp/sys.h"
#include "shell/cmd.h"
#include <stdint.h>
#include <string.h>
#include <stdint.h>

#include "ulp/can.h"
#include "cJSON.h"

enum {
	CMD_INVALID,
	CMD_INIT,
	CMD_SEND,
	CMD_RECV,
};

typedef struct {
	uint8_t type : 3;
	uint8_t ch  : 1;
	uint8_t flush_tx : 1;
	uint8_t flush_rx : 1;
	uint8_t with_msg : 1; //with jcan_msg
	uint8_t multi    : 1; //for rx only

	uint8_t nr_of_filter; //with jcan_cmd_filter
	unsigned baud;
} jcan_cmd_t;

static jcan_cmd_t jcan_cmd;
static can_msg_t jcan_msg;
static can_filter_t jcan_cmd_filter[8];
#if CONFIG_CPU_CVM0146 == 1
static const can_bus_t *jcan_bus_list[] = {
#if CONFIG_DRIVER_CAN0 == 1
	&can0,
#endif
#if CONFIG_DRIVER_CAN1 == 1
	&can1,
#endif
#if CONFIG_DRIVER_CAN2 == 1
	&can2,
#endif
#if CONFIG_DRIVER_CAN3 == 1
	&can3,
#endif
};
#else
static const can_bus_t *jcan_bus_list[] = {
	&can1,
#if CONFIG_DRIVER_CAN2 == 1
	&can2,
#endif
};
#endif

static int jcan_parse_cmd_type(const char *name, int *type)
{
	int ecode = -1;
	const char *cmd_list[] = {
		"INVALID",
		"INIT",
		"SEND",
		"RECV",
	};

	int cmd = in_list_str(name, cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	sys_verify(cmd > 0);
	*type = cmd;

	ecode = 0;
error:
	return ecode;
}

static int jcmd_parse(const char *json)
{
	/*
	{
		"cmd"      : "INIT",
		"ch"       : ch,
		"baud"     : baud,
		"flush_tx" : True, //optional
		"flush_rx" : True, //optional

		//optional for INIT
		"filter" : [
			{
				"id"  : id_to_rx,
				"msk" : id_mask,
				"ext" : True or False, //optional
			},
			...
		]

		//for send only
		"msg" : {
			"id"   : can_id_tx,
			"data" : txdata,
			"ext"  : extended_frame, //optional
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
	sys_verify(!jcan_parse_cmd_type(node->valuestring, &cmd_type));
	jcan_cmd.type = (uint8_t) cmd_type;

	//parse ch
	sys_verify(node = cJSON_GetObjectItem(jcmd, "ch"));
	sys_verify(cJSON_IsNumber(node));
	jcan_cmd.ch = (uint8_t) node->valuedouble;

	//parse baud
	if(cmd_type == CMD_INIT) {
		sys_verify(node = cJSON_GetObjectItem(jcmd, "baud"));
		sys_verify(cJSON_IsNumber(node));
		jcan_cmd.baud = (unsigned) node->valuedouble;
	}

	//parse optional flush_tx
	jcan_cmd.flush_tx = 0;
	if(cJSON_HasObjectItem(jcmd, "flush_tx")) {
		sys_verify(node = cJSON_GetObjectItem(jcmd, "flush_tx"));
		sys_verify(cJSON_IsBool(node));
		jcan_cmd.flush_tx = cJSON_IsTrue(node);
	}

	//parse optional flush_rx
	jcan_cmd.flush_rx = 0;
	if(cJSON_HasObjectItem(jcmd, "flush_rx")) {
		sys_verify(node = cJSON_GetObjectItem(jcmd, "flush_rx"));
		sys_verify(cJSON_IsBool(node));
		jcan_cmd.flush_rx = cJSON_IsTrue(node);
	}

	//parse optional filt
	jcan_cmd.nr_of_filter = 0;
	if(cJSON_HasObjectItem(jcmd, "filter")) {
		cJSON *jfilter_list = NULL;
		cJSON *jfilter = NULL;
		sys_verify(jfilter_list = cJSON_GetObjectItem(jcmd, "filter"));
		sys_verify(cJSON_IsArray(jfilter_list));

		cJSON_ArrayForEach(jfilter, jfilter_list) {
			sys_verify(cJSON_IsObject(jfilter));
			can_filter_t *filter = &jcan_cmd_filter[jcan_cmd.nr_of_filter];
			jcan_cmd.nr_of_filter ++;

			//parse id
			sys_verify(node = cJSON_GetObjectItem(jfilter, "id"));
			sys_verify(cJSON_IsNumber(node));
			filter->cid = (unsigned) node->valuedouble;

			//parse msk
			sys_verify(node = cJSON_GetObjectItem(jfilter, "msk"));
			sys_verify(cJSON_IsNumber(node));
			filter->msk = (unsigned) node->valuedouble;

			//parse ext
			if(cJSON_HasObjectItem(jfilter, "ext")) {
				sys_verify(node = cJSON_GetObjectItem(jfilter, "ext"));
				sys_verify(cJSON_IsBool(node));
				if(cJSON_IsTrue(node)) {
					filter->cid |= CAN_CID_IDE;
				}
			}
		}
	}

	//parse optional msg
	jcan_cmd.with_msg = 0;
	if(cJSON_HasObjectItem(jcmd, "msg")) {
		jcan_cmd.with_msg = 1;
		cJSON *jmsg = NULL;
		cJSON *jdat = NULL;
		sys_verify(jmsg = cJSON_GetObjectItem(jcmd, "msg"));
		sys_verify(cJSON_IsObject(jmsg));

		//parse id
		sys_verify(node = cJSON_GetObjectItem(jmsg, "id"));
		sys_verify(cJSON_IsNumber(node));
		jcan_msg.id = (unsigned) node->valuedouble;

		//parse optional ext
		jcan_msg.ide = 0;
		if(cJSON_HasObjectItem(jmsg, "ext")) {
			sys_verify(node = cJSON_GetObjectItem(jmsg, "ext"));
			sys_verify(cJSON_IsBool(node));
			if(cJSON_IsTrue(node)) {
				jcan_msg.ide = 1;
			}
		}

#if CONFIG_CAN_UDS_AA == 1 && CONFIG_CPU_CVM0146 != 1
		//parse option uds
		if(cJSON_HasObjectItem(jmsg, "uds")) {
			sys_verify(node = cJSON_GetObjectItem(jmsg, "uds"));
			sys_verify(cJSON_IsBool(node));
			if(cJSON_IsTrue(node)) {
				jcan_msg.uds = 1;
			}
		}
#endif

		//parse data
		jcan_msg.dlc = 0;
		sys_verify(jdat = cJSON_GetObjectItem(jmsg, "data"));
		sys_verify(cJSON_IsArray(jdat));
		cJSON_ArrayForEach(node, jdat) {
			sys_verify(cJSON_IsNumber(node));
			sys_verify(jcan_msg.dlc < sizeof(jcan_msg.data));
			jcan_msg.data[jcan_msg.dlc ++] = (uint8_t) node->valuedouble;
		}
	}

	//parse optional multi
	jcan_cmd.multi = 0;
	if(cJSON_HasObjectItem(jcmd, "multi")) {
		sys_verify(node = cJSON_GetObjectItem(jcmd, "multi"));
		sys_verify(cJSON_IsBool(node));
		jcan_cmd.multi = cJSON_IsTrue(node);
	}

	ecode = 0;
error:
	if(jcmd) cJSON_Delete(jcmd);
	return ecode;
}

static char* jcmd_encode_msg(const can_msg_t *msg)
{
	/*
	msg = {
		"id"  : id_msg_rx,
		"data": [],
		"ext" : False,
	}
	*/
	char *result = NULL;
	cJSON *jmsg = NULL;
	cJSON *jdat = NULL;
	cJSON *node = NULL;
	sys_verify(jmsg = cJSON_CreateObject());
	sys_verify(node = cJSON_AddNumberToObject(jmsg, "id", msg->id));
	sys_verify(node = cJSON_AddBoolToObject(jmsg, "ext", msg->ide));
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

int jcan_init(void)
{
	const can_bus_t *can_bus = jcan_bus_list[jcan_cmd.ch];
	can_cfg_t can_cfg = CAN_CFG_DEF;
	can_cfg.baud = jcan_cmd.baud;
	int result = can_bus->init(&can_cfg);
	if (result != CAN_INIT_OK)
		return result;
	can_status_t status;
	if (can_bus->status == NULL || can_bus->status(&status) != 0)
		return -1;
	if(jcan_cmd.nr_of_filter) {
		can_bus->filt(&jcan_cmd_filter[0], jcan_cmd.nr_of_filter);
	}

	if(jcan_cmd.flush_tx) can_bus->ioctl(CAN_IOCTL_FLUSH_TX);
	if(jcan_cmd.flush_rx) can_bus->ioctl(CAN_IOCTL_FLUSH_RX);
	return 0;
}

int jcan_send(void)
{
	const can_bus_t *can_bus = jcan_bus_list[jcan_cmd.ch];
	if(jcan_cmd.flush_tx) can_bus->ioctl(CAN_IOCTL_FLUSH_TX);
	if(jcan_cmd.flush_rx) can_bus->ioctl(CAN_IOCTL_FLUSH_RX);
	return can_bus->send(&jcan_msg);
}

int jcan_recv(can_msg_t *msg)
{
	int ecode = -1;
	const can_bus_t *can_bus = jcan_bus_list[jcan_cmd.ch];
	if(jcan_cmd.flush_tx) can_bus->ioctl(CAN_IOCTL_FLUSH_TX);
	if(jcan_cmd.flush_rx) can_bus->ioctl(CAN_IOCTL_FLUSH_RX);
	sys_verify(!can_bus->recv(msg));
	ecode = 0;

error:
	return ecode;
}

static int cmd_jcan_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"jcan para			para is in json mode\n"
	};

	if(argc == 1) {
		printf(usage);
		return 0;
	}

	const char *emsg = CMD_ERR_PARA;
	if(argc > 1) {
		sys_verify(!jcmd_parse(argv[1]));
		sys_verify(jcan_cmd.ch < sizeof(jcan_bus_list)/sizeof(jcan_bus_list[0]));
		if(jcan_cmd.type == CMD_SEND) sys_verify(jcan_cmd.with_msg);

		emsg = CMD_ERR_EXEC;
		switch(jcan_cmd.type) {
		case CMD_INIT:
			sys_verify(!jcan_init());
			break;
		case CMD_SEND:
			sys_verify(!jcan_send());
			break;
		case CMD_RECV:
			printf("<+0, [");
			{
				int loops = 0;
				do {
					if(!jcan_recv(&jcan_msg)) {
						char *json = jcmd_encode_msg(&jcan_msg);
						sys_verify(json != NULL);
						printf("%s,", json);
						sys_free(json);
						loops ++;
						if(loops > 20)
							break;
					}
					else break;
				} while(jcan_cmd.multi);
			}
			printf("]\n");
			return 0;
		default:
			sys_verify(1 == 0);
		}
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

DECLARE_CMD(cmd_jcan) = {"jcan", cmd_jcan_func, "json mode can cmd i/f for python"};
