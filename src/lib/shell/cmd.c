/*
 * 	miaofng@2009 initial version
 *  miaofng@2019 port to ulp8 platform(almost rewrite the whole codes)
 */

#include "ulp/sys.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shell/cmd.h"
#include "shell/shell.h"
#include <limits.h>
#include "common/bitops.h"
#include "version.h"
#include "linux/list.h"

#if CONFIG_CMD_WDT_MS > 0
static time_t cmd_wdt_timer;
#endif

static const char *cmd_prefix;
static time_t cmd_update_timer;
static int cmd_update_loops;
static int cmd_update_uS;

const cmd_t cmd_xxx;
const cmd_t cmd_na;

static LIST_HEAD(cmd_forwarders);
typedef struct {
	uint32_t dest : 8; //range: 0 - 99
	uint32_t prefix_bytes: 4;
	uint32_t skip_prefix : 1; //skip prefix during forwarding
	uint32_t flag_extend : 1; //prefix with %d
	const char *prefix;
	void *handle;
	struct list_head list;
} cmd_forwarder_t;

static void cmd_context_exec(shell_t *shell, cmd_context_t *context);
static void cmd_queue_add(shell_t *shell, cmd_context_t *context);

void cmd_opt_prefix(const char *prefix)
{
	cmd_prefix = prefix;
}

void cmd_Init(void)
{
	cmd_update_timer = time_get(1000);
	cmd_update_loops = 0;
#if CONFIG_CMD_WDT_MS > 0
	cmd_wdt_timer = time_get(CONFIG_CMD_WDT_MS);
#endif
	cmd_prefix = NULL;
}

void cmd_Update(void)
{
	cmd_update_loops ++;
	if(time_left(cmd_update_timer) < 0) {
		cmd_update_timer = time_get(1000);
		cmd_update_uS = 1000000 / cmd_update_loops;
		cmd_update_loops = 0;
	}
}

#if CONFIG_CMD_FORWARD == 1
static cmd_forwarder_t* cmd_forward_search(const char *cmdline)
{
	cmd_forwarder_t *result = NULL;
	int bytes = strlen(cmdline);

	struct list_head *pos;
	list_for_each(pos, &cmd_forwarders) {
		cmd_forwarder_t *forwarder = list_entry(pos, cmd_forwarder_t, list);
		if(bytes >= forwarder->prefix_bytes) {
			if(forwarder->flag_extend) {
				int dest = 0;
				if(sscanf(cmdline, forwarder->prefix, &dest) == 1) {
					forwarder->dest = dest;
					result = forwarder;
					break;
				}
			}
			else {
				if(!strncmp(cmdline, forwarder->prefix, forwarder->prefix_bytes)) {
					result = forwarder;
					break;
				}
			}
		}
	}

	return result;
}

int cmd_forward(const char *prefix, void *func)
{
	int ecode = -1;
	struct list_head *pos;
	list_for_each(pos, &cmd_forwarders) {
		cmd_forwarder_t *forwarder = list_entry(pos, cmd_forwarder_t, list);
		if(!strcmp(prefix, forwarder->prefix)) {
			if(func) forwarder->handle = func;
			else {
				//remove from list
				list_del(&forwarder->list);
				sys_free(forwarder);
			}
			ecode = 0;
			break;
		}
	}

	if(ecode && func) { //create new
		cmd_forwarder_t *forwarder = sys_malloc(sizeof(cmd_forwarder_t));
		sys_assert(forwarder != NULL);
		memset(forwarder, 0x00, sizeof(cmd_forwarder_t));
		if(prefix[0] == '@') {
			forwarder->skip_prefix = 1;
			prefix ++;
		}

		if(strstr(prefix, "%d")) {
			forwarder->flag_extend = 1;
		}

		forwarder->handle = func;
		forwarder->prefix = prefix;
		forwarder->prefix_bytes = strlen(prefix);
		list_add(&forwarder->list, &cmd_forwarders);
		ecode = 0;
	}

	return ecode;
}

static int cmd_do_forward(cmd_context_t *context)
{
	int ecode = -1;
	char *cmdline = context->argv[0];
	int prefix_bytes = 0;

	cmd_forwarder_t *forwarder = cmd_forward_search(cmdline);
	sys_verify(forwarder != NULL);

	if(forwarder->skip_prefix) {
		prefix_bytes = forwarder->prefix_bytes;
		if(forwarder->flag_extend) {
			//note: '%d' is 2 bytes long, so slot0_ should - 1
			prefix_bytes -= (forwarder->dest < 10) ? 1 : 0;
		}

		cmdline += prefix_bytes;
	}

	if(forwarder->flag_extend) {
		int (*forward)(int dest, const char *cmdline, int bytes);
		forward = (int (*)(int, const char*, int)) forwarder->handle;

		ecode = forward(
			forwarder->dest,
			cmdline,
			context->fwbytes - prefix_bytes
		);
	}
	else {
		int (*forward)(const char *cmdline, int bytes);
		forward = (int (*)(const char*, int)) forwarder->handle;

		ecode = forward(
			cmdline,
			context->fwbytes - prefix_bytes
		);
	}

error:
	return ecode;
}
#endif

//"cmd p'ara'1 para2" => "cmd p'ara 1 para2"
static int cmd_str_split(char *cmdline, char *argv[])
{
	int argc = 0, exit = 0;
	char in_quote = 0;
	char in_space = 1;
	for(int i = 0; exit == 0; i ++) {
		char c = cmdline[i];
		if(c == '\0') break;

		switch(c) {
		case ' ':
		case '\t':
			if(!in_quote) {
				in_space = 1;
				cmdline[i] = 0;
			}
			break;
		case '\'':
		case '"':
			if(in_quote) {
				if(c == in_quote) {
					in_quote = 0;
					in_space = 1;
					cmdline[i] = 0;
				}
			}
			else in_quote = c;
			break;
		default:
			if(in_space) {
				in_space = 0;
				argv[argc] = cmdline + i;
				argc ++;
				if(argc >= CONFIG_SHELL_NR_PARA_MAX) {
					//too many command paras
					exit = 1;
				}
			}
		}
	}

	//for(int i = 0; i < argc; i ++) printf("argv[%d]: '%s'\n", i, argv[i]);
	return argc;
}

#ifdef CONFIG_CMD_PATTERN
/*get pattern from a string, such as: 0,2-5,8*/
int cmd_pattern_get_ex(const char *str, void *pattern, int bits)
{
	char *p;
	int n, start, stop, tmp, inverse = 0;
	int nr_of_err = 0;
	int bytes = ((bits + 7) >> 3);

	for(;(str != NULL) && (*str != 0); str = p) {
		/*pre-process*/
		for(;*str == ','; str ++); /*ignore ',' on head*/
		p = strchr(str, ','); /*record  next segment position*/
		if(!strncmp(str, "all", 3)) {
			memset(pattern, 0xff, bytes); //pt = -1;
			inverse = 1; /*inverse selection*/
			continue;
		}
		else if(!strncmp(str, "none", 4)) {
			memset(pattern, 0x00, bytes); //pt = -1;
			inverse = 0; /*inverse selection*/
			continue;
		}

		#define BIT_POS_MAX bits//(bytes << 3)

		/*process current segment*/
		n = sscanf(str, "%d-%d,", &start, &stop);
		if(n > 0) {
			stop = (n == 1) ? (start + 1) : stop;
			//start = (start > BIT_POS_MAX) ? BIT_POS_MAX : start;
			//start = (start < 0) ? 0 : start;
			//stop = (stop > BIT_POS_MAX) ? BIT_POS_MAX : stop;
			//stop = (stop < 0) ? 0 : stop;
			if(start > stop) { /*swap*/
				tmp = start;
				start = stop;
				stop = tmp;
			}

			if((start < 0) || (stop > BIT_POS_MAX)) {
				nr_of_err ++;
			}
			else {
				for(;start < stop; start ++) {
					//pt = (inverse == 0) ? (pt | (1 << start)) : (pt & (~(1 << start)));
					if(inverse) bit_clr(start, pattern);
					else bit_set(start, pattern);
				}
			}
		}
		else nr_of_err ++;
	}
	return nr_of_err;
}

int cmd_pattern_get(const char *str)
{
	char *p;
	int n, pt = 0, start, stop, tmp, inverse = 0;

	for(;(str != NULL) && (*str != 0); str = p) {
		/*pre-process*/
		for(;*str == ','; str ++); /*ignore ',' on head*/
		p = strchr(str, ','); /*record  next segment position*/
		if(!strncmp(str, "all", 3)) {
			pt = -1;
			inverse = 1; /*inverse selection*/
			continue;
		}
		else if(!strncmp(str, "none", 4)) {
			pt = 0;
			inverse = 0;
			continue;
		}

		/*process current segment*/
		n = sscanf(str, "%d-%d,", &start, &stop);
		if(n > 0) {
			stop = (n == 1) ? start : stop;
			start = (start > 31) ? 31 : start;
			start = (start < 0) ? 0 : start;
			stop = (stop > 31) ? 31 : stop;
			stop = (stop < 0) ? 0 : stop;
			if(start > stop) { /*swap*/
				tmp = start;
				start = stop;
				stop = tmp;
			}

			for(;start <= stop; start ++) {
				pt = (inverse == 0) ? (pt | (1 << start)) : (pt & (~(1 << start)));
			}
		}
	}
	return pt;
}
#endif

/*save a copy of the cmdline to argv[0]*/
static cmd_context_t *cmd_context_new(const char *cmdline)
{
	//'+4' to reserve some space after cmdline for cmd forwarding
	int bytes = strlen(cmdline) + 4 + sizeof(cmd_context_t);
	cmd_context_t *context = sys_malloc(bytes);
	sys_assert(context != NULL);
	memset(context, 0x00, bytes);
	context->argc = 1;
	context->argv[0] = (char *) (context + 1);
	strcpy(context->argv[0], cmdline);
#if CONFIG_CMD_REPEAT == 1
	context->timer = time_get(-10);
#endif
	return context;
}

static void cmd_context_free(cmd_context_t *context)
{
	if(context != NULL) {
#if CONFIG_CMD_REPEAT == 1
		sys_assert(context->next == NULL);
#endif
		/*
		if(context->priv != NULL)
			sys_free(context->priv);
		*/
		sys_free(context);
	}
}

int cmd_has_prefix(const char *cmd_name)
{
	int yes = 0;
	if(cmd_prefix) {
		int n = strlen(cmd_prefix);
		yes = !strncmp(cmd_name, cmd_prefix, n);
	}
	return yes;
}

const char *cmd_skip_prefix(const char *cmd_name)
{
	if(cmd_has_prefix(cmd_name)) {
		int n = strlen(cmd_prefix);
		//cmd_name is start with cmd_prefix
		if(cmd_name[n] != '\0') { //to avoid cmd name is prefix
			cmd_name += n; //remove name's prefix
		}
	}

	return cmd_name;
}

static cmd_t *cmd_search(const char *name)
{
	sys_assert(name != NULL);
	const cmd_t *cmd = &cmd_xxx;
	name = cmd_skip_prefix(name);

#if __ICCARM__ == 1 || __ICCSTM8__ == 1
	const cmd_t *entry = __section_begin(".shell.cmd");
	const cmd_t *end = __section_end(".shell.cmd");
#endif
#if __CC_ARM == 1 || defined(__ARMCC_VERSION)
	extern const int __shell_cmd$$Base;
	extern const int __shell_cmd$$Limit;
	const cmd_t *entry = (const cmd_t *) &__shell_cmd$$Base;
	const cmd_t *end = (const cmd_t *) &__shell_cmd$$Limit;
#endif

	while(entry < end) {
		if(!strcmp(name, entry->name)) {
			cmd = entry;
			break;
		}
		entry ++;
	}

	return cmd;
}

const char *cmd_lstrip(const char *s)
{
	while(s && *s) {
		if((*s != ' ') && (*s != '\t'))
			break;

		s ++;
	}

	return s;
}

void cmd_rstrip(char *s)
{
	int bytes = strlen(s);
	for(int i = bytes; i >= 0; i --) {
		if((s[i] != ' ') && (s[i] != '\t'))
			break;

		s[i] = 0;
	}
}

/*to handle cmd like: help& or help&100 or help&100, 10*/
cmd_context_t* cmd_preprocess(const char *cmdline)
{
	int ecode = -1;
	const char *suffix = NULL;
	cmd_context_t *context = NULL;
	int random = 0;
	int loop_y = 0;
	int period = 1000;
	int nloops = 65535;

	sys_verify(cmdline);
	cmdline = cmd_lstrip(cmdline);
	sys_verify(cmdline[0]);

#if CONFIG_CMD_REPEAT == 1
	suffix = strrchr(cmdline, '&');
	sys_verify(suffix != cmdline);

	if(suffix) {
		loop_y = 1;
		if(strchr(suffix, '~')) {
			random = 1;
			/*random period mode, format = &min~max
			such as: &100~500*/
			int min, max;
			sys_verify(sscanf(suffix, "&%d~%d", &min, &max) == 2);
			period = min < max ? min : max;
			nloops = min < max ? max : min;
		}
		else {
			/*fixed period mode
			format := help& or help&100 or help&100, 10*/
			sscanf(suffix, "&%d, %d", &period, &nloops);
		}

		//*suffix = 0;
	}
#endif

	context = cmd_context_new(cmdline);
	sys_verify(context != NULL);
#if CONFIG_CMD_REPEAT == 1
	context->loop_y = loop_y;
	context->random = random;
	context->period = period;
	context->nloops = nloops;

	if(suffix) { //remove suffix
		int offset = suffix - cmdline;
		context->argv[0][offset] = 0;
	}
#endif

	cmd_rstrip(context->argv[0]);
	ecode = 0;
error:
	if(ecode && context) {
		cmd_context_free(context);
		context = NULL;
	}

	return context;
}

static int cmd_parse(cmd_context_t *context)
{
	int ecode = -1;
	char **argv = context->argv;

#if CONFIG_CMD_FORWARD == 1
	cmd_forwarder_t *forwarder = cmd_forward_search(argv[0]);
	if(forwarder) {
		//pls do not split the cmdline to *argv[]!!!
		context->forward = 1;
		char *cmdline = context->argv[0];

		//add "\r\n" at tail
		int bytes = strlen(cmdline);
		cmdline[bytes ++] = '\r';
		//cmdline[bytes ++] = '\n';
		cmdline[bytes] = '\0';

		context->argv[0] = cmdline;
		context->fwbytes = bytes;
	}
	else
#endif
	{
		context->argc = cmd_str_split(argv[0], argv);
		sys_verify(context->argc > 0);

		context->cmd = cmd_search(argv[0]);
		sys_verify(context->cmd != NULL);
	}

	ecode = 0;
error:
	return ecode;
}

int cmd_exec(shell_t *shell, const char *cmdline)
{
	int ecode = -1;
	int context_ref = 0;

	cmd_context_t *context = cmd_preprocess(cmdline);
	sys_verify(context != NULL);
	sys_verify(!cmd_parse(context));
	if(!context->loop_y) cmd_context_exec(shell, context);
#if CONFIG_CMD_REPEAT == 1
	else {
		cmd_queue_add(shell, context);
		context_ref ++;
	}
#endif

	ecode = 0;
error:
	if(!context_ref) cmd_context_free(context);
	return ecode;
}

static void cmd_context_exec(shell_t *shell, cmd_context_t *context)
{
	sys_assert(shell != NULL);
	if(!context->forward) sys_assert(context->cmd != NULL);

	//to avoid command re-entrant
	sys_verify(!context->isbusy);
	context->isbusy = 1;

#if CONFIG_CMD_REPEAT == 1
	if(context->loop_y) {
		int period = context->period;
		if(period) sys_verify(time_left(context->timer) <= 0);
	}
#endif

	//execute the command now!
	{
		const cmd_t *cmd = context->cmd;
		shell->context = context;
#if CONFIG_CMD_FORWARD == 1
		if(context->forward) cmd_do_forward(context);
		else
#endif
		{
			cmd->func(context->argc, context->argv);
		}
		shell->context = NULL;

		//context->loop_y = ecode ? 0 : 1;
	}

#if CONFIG_CMD_REPEAT == 1
	if(context->loop_y) {
		//handle loop counter
		context->lopcnt ++;
		if(context->nloops != 65535) {
			context->loop_y = (context->lopcnt < context->nloops) ? 1 : 0;
		}

		//handle timer
		if(context->period) {
			int ms = context->period;
			if(context->random) {
				//random period mode
				int min = context->period;
				int max = context->nloops;
				ms = min + (rand() % (max - min));
			}
			context->timer = time_get(ms);
		}
	}
#endif

error:
	context->isbusy = 0;
}

int cmd_is_repeated(void)
{
	int yes = 0;
#if CONFIG_CMD_REPEAT == 1
	shell_t *shell = shell_get(NULL);
	cmd_context_t *context = shell->context;
	if(context->loop_y) {
		yes = context->lopcnt ? 1 : 0;
	}
#endif
	return yes;
}

#if CONFIG_CMD_REPEAT == 1
static void cmd_queue_add(shell_t *shell, cmd_context_t *context)
{
	cmd_context_t *next = shell->bgcmds;
	context->next = next;
	shell->bgcmds = context;
	context->yqueue = 1;
}

static void cmd_queue_del(shell_t *shell, cmd_context_t *context_to_del)
{
	cmd_context_t *context = shell->bgcmds;
	while(context != NULL) {
		cmd_context_t *next = context->next;
		if(context == context_to_del) {
			context->next = NULL;
			context->yqueue = 0;
			cmd_context_free(context);
		}

		if(shell->bgcmds == context)
			shell->bgcmds = next;
		context = next;
	}
}

void cmd_queue_exec(shell_t *shell)
{
	cmd_context_t *next, *context = shell->bgcmds;
	while(context != NULL) {
		next = context->next;
		cmd_context_exec(shell, context);
		if(context->yqueue && !context->loop_y) {
			cmd_queue_del(shell, context);
		}
		context = next;
	}
}

void cmd_queue_free(shell_t *shell)
{
	cmd_context_t *next, *context = shell->bgcmds;
	while(context != NULL) {
		next = context->next;
		cmd_queue_del(shell, context);
		context = next;
	}
}
#endif

__weak int sys_uuid(void)
{
	return 0;
}

#if CONFIG_CMD_WDT_MS > 0
int cmd_wdt_is_timeout(void)
{
	return time_left(cmd_wdt_timer) > 0 ? 0 : 1;
}

int cmd_wdt_trig(void)
{
	int ms = time_left(cmd_wdt_timer);
	cmd_wdt_timer = time_get(CONFIG_CMD_WDT_MS);
	return ms;
}
#endif

int cmd_default_func(int argc, char *argv[])
{
	const char *usage = {
		"*IDN?           query board info[board/name/soft/build/app]\n"
		"*RST            reset MCU\n"
#if CONFIG_CMD_SHELL ==1
		"*ERR?           query system error info\n"
		"*UUID?          query the MCU uuid\n"
		"*SYST?          query sys_update period in uS\n"
#if CONFIG_CMD_WDT_MS > 0
		"*WDT?           sw watchdog reset\n"
#endif
		"echo            for debug use\n"
		"fault           for debug use\n"
		"TSTP [p]        deadloop in priority [2], range:0-3\n"
#endif
	};

	enum {
		CMD_HELP,
		CMD_IDN,
		CMD_ERR,
		CMD_WDT,
		CMD_UUID,
		CMD_SYST,
		CMD_RST,
		CMD_RST_UPPER,
		CMD_ECHO,
		CMD_FAULT,
		CMD_TEST_PROTECT,
	};

	const char *cmd_name = cmd_skip_prefix(argv[0]);
	const char *cmd_list[] = { "*?", "*IDN?", "*ERR?", "*WDT?", "*UUID?",
		"*SYST?", "*rst", "*RST", "echo", "fault", "TSTP"
	};
	int cmd = in_list_str(cmd_name, cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_HELP:
		printf("%s", usage);
		return 0;
	case CMD_IDN:
		if(argc == 1) {
			printf("<+0, '%d,%s,%s,%s'\n",
				CONFIG_BOARD_ERP,
				CONFIG_BOARD_NAME,
				cmd_prefix ? cmd_prefix : "",
				CONFIG_VERSION
			);
		}
#if CONFIG_CMD_SHELL ==1
		else {
			enum {
				IDN_BOARD,
				IDN_NAME,
				IDN_SOFT,
				IDN_BUILD,
				IDN_APP,
			};
			const char *idn_type = argv[1];
			const char *idn_list[] = { "board", "name", "soft", "build", "app"};
			int type = in_list_str(idn_type, idn_list, sizeof(idn_list) / sizeof(idn_list[0]));
			switch(type) {
			case IDN_BOARD:
				printf("<+0, %d\n", CONFIG_BOARD_ERP);
				break;
			case IDN_NAME:
				printf("<+0, '%s'\n", CONFIG_BOARD_NAME);
				break;
			case IDN_BUILD:
				printf("<+0, '%s'\n", CONFIG_VERSION);
				break;
			case IDN_SOFT:
				printf("<+0, '%X'\n", CONFIG_VERSION_INT);
				break;
			case IDN_APP:
				printf("<+0, '%s'\n", cmd_prefix ? cmd_prefix : "");
				break;
			default:
				printf("<-1, IDN type error\n");
			}
		}
#endif
		return 0;
	case CMD_RST:
	case CMD_RST_UPPER:
		sys_reset();
		break;
#if CONFIG_CMD_SHELL ==1
	case CMD_ERR:
		if(sys_emsg) printf("<%+d, %s!\n", sys_ecode, sys_emsg);
		else {
			const char *emsg = sys_translate(sys_ecode);
			printf("<%+d, E_%s(0x%04X)!\n", -sys_ecode, emsg, sys_ecode);
		}
		return 0;
	case CMD_SYST:
		printf("<%+d, uS@sys_update()\n", cmd_update_uS);
		return 0;
	case CMD_UUID:
		{
			int uuid = sys_uuid();
			printf("<%+d, UUID=0x%08X\n", uuid, uuid);
			return 0;
		}
#if CONFIG_CMD_WDT_MS > 0
	case CMD_WDT:
		{
			int ms = cmd_wdt_trig();
			printf("<%+d, will timeout after %d mS\n", ms, ms);
		}
		return 0;
#endif
	case CMD_ECHO:
		for(int i = 0; i < argc; i ++) {
			printf("argv[%d] = %s\n", i, argv[i]);
		}
		break;
	case CMD_FAULT:
		{
			typedef void (*pfunc_t)(void);
			int bad_instr = 0xFFFFFFFF;
			pfunc_t pfunc = (pfunc_t) &bad_instr;
			pfunc();
		}
		break;
	case CMD_TEST_PROTECT:
		{
			int prio = SYS_PRIORITY_CRITICAL;
			if(argc > 1) sys_verify(!xtoi(argv[1], &prio));
			sys_verify(prio < NR_OF_SYS_PRIORITY);
			printf("__set_BASEPRI(%d << 6); while(1) ... \n", prio);
			sys_protect_ex(prio);
			while(1);
		}
		break;
#endif
	default:
		return cmd_na_func(argc, argv);
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

__weak int cmd_xxx_func(int argc, char *argv[])
{
	return cmd_default_func(argc, argv);
}

DECLARE_CMD(cmd_xxx) = {"xxx", cmd_xxx_func, "default cmdline handler"};

__weak int cmd_na_func(int argc, char *argv[])
{
	cmd_error(CMD_ERR_NCMD);
}

DECLARE_CMD(cmd_na) = {".NA", cmd_na_func, "default handler when cmd not exist"};

static int cmd_help_func(int argc, char *argv[])
{
	const cmd_t *entry, *end, *cmd;
#if __ICCARM__ == 1
	entry = __section_begin(".shell.cmd");
	end = __section_end(".shell.cmd");
#endif
#if __CC_ARM == 1 || defined(__ARMCC_VERSION)
	extern const int __shell_cmd$$Base;
	extern const int __shell_cmd$$Limit;
	entry = (const cmd_t *) &__shell_cmd$$Base;
	end = (const cmd_t *) &__shell_cmd$$Limit;
#endif

	shell_execute(NULL, "*?");
	while(entry < end) {
		cmd = entry;
		printf("%-15s %s\n", cmd->name, cmd->help);
		entry ++;
	}
	return 0;
}

#if 0
const cmd_t cmd_help = {"help", cmd_help_func, "list all commands"};
DECLARE_SHELL_CMD(cmd_help)
#else
DECLARE_CMD(cmd_help) = {"help", cmd_help_func, "list all commands"};
#endif

#if CONFIG_CMD_REPEAT == 1
static int cmd_ListBgTasks(void)
{
	int i = 0;
	shell_t *shell = shell_get(NULL);
	cmd_context_t *context = shell->bgcmds;

	/*print bg task list*/
	printf("bg tasks:\n");
	for(i = 0; context != NULL; i ++) {
		printf("%02d: %04dmS %04d %04d %s\n",
			i,
			context->period,
			context->nloops,
			context->lopcnt,
			context->argv[0]
		);
		context = context->next;
	}
	return i;
}

static int cmd_pause_func(int argc, char *argv[])
{
	shell_t *shell = shell_get(NULL);
	if(shell->bgcmds) {
		int pause = (shell->config & SHELL_CONFIG_PAUS) ? 1 : 0;
		pause = (argc == 1) ? !pause : pause;
		shell_pause(NULL, pause);
		if(pause) {
			printf("note: bg task is paused!!!\n");
			cmd_ListBgTasks();
		}
		else printf("bg task continues ...\n");
	}
	return 0;
}

DECLARE_CMD(cmd_pause) = {"pause", cmd_pause_func, "pause all background task, hotkey: ctrl-c"};

static int cmd_kill_func(int argc, char *argv[])
{
	shell_t *shell = shell_get(NULL);
	cmd_queue_free(shell);
	return 0;
}

DECLARE_CMD(cmd_kill) = {"kill", cmd_kill_func, "kill a background task"};
#endif

static int cmd_shell_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"shell -m[/a]		switch shell to manual[/auto] mode\n"
	};

	int e = (argc > 1) ? 0 : -1;
	for(int i = 1; i < argc; i ++) {
		e = (argv[i][0] != '-');
		if(e) break;

		switch(argv[i][1]) {
		case 'a':
			shell_mute(NULL);
			printf("<+0, No Error\n\r");
			break;
		case 'm':
			shell_unmute(NULL);
			printf("<+0, No Error\n\r");
			break;

		case 'x':
			shell_mute_set(NULL, -1);
			printf("<+0, mode switched\n\r");
			break;

		default:
			e ++;
		}
	}

	if(e)
		printf("%s", usage);
	return 0;
}

DECLARE_CMD(cmd_shell) = {"shell", cmd_shell_func, "shell management commands"};

#if CONFIG_CMD_VRAM == 1
#include "linux/list.h"

typedef struct {
	struct list_head list;
	char *data;
} vram_t;

static LIST_HEAD(vram);

static vram_t *vram_get(const char *name)
{
	vram_t *result = NULL;
	struct list_head *pos;
	list_for_each(pos, &vram) {
		vram_t *v = list_entry(pos, vram_t, list);
		char *tag = (char *)&v[1];
		if(!strcmp(tag, name)) {
			result = v;
			break;
		}
	}
	return result;
}

static int vram_set(const char *name, const char *value)
{
	int ecode = -1;
	vram_t *v = vram_get(name);
	if(v != NULL) {
		list_del(&v->list);
		sys_free(v);
	}

	int len_name = strlen(name) + 1;
	int len_data = strlen(value) + 1;
	v = sys_malloc(len_name + len_data + sizeof(vram_t));
	sys_verify(v != NULL);
	list_add_tail(&v->list, &vram);
	v->data = (char *)&v[1] + len_name;
	memcpy(&v[1], name, len_name);
	memcpy(v->data, value, len_data);

	ecode = 0;
error:
	return ecode;
}

static int cmd_vram_func(int argc, char *argv[])
{
	const char *emsg = CMD_ERR_EXEC;
	switch(argc) {
	case 3:
		sys_verify(!vram_set(argv[1], argv[2]));
		break;
	case 2: {
			emsg = CMD_ERR_PARA;
			vram_t *v = vram_get(argv[1]);
			sys_verify(v != NULL);
			printf("<+0, {'%s':'%s'}\n", argv[1], v->data);
			return 0;
		}
		break;
	default: {
			struct list_head *pos;
			int n = 0;
			n += sprintf(sys_line + n, "<+0, {");
			list_for_each(pos, &vram) {
				vram_t *v = list_entry(pos, vram_t, list);
				char *tag = (char *)&v[1];
				n += sprintf(sys_line + n, "'%s':'%s', ",
					tag, v->data
				);
			}
			n += sprintf(sys_line + n, "}");
			puts(sys_line);
			return 0;
		}
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

DECLARE_CMD(cmd_vram) = {"vram", cmd_vram_func, "virtual ram functions"};
#endif
