/*
 * 	miaofng@2009 initial version
 */
#ifndef __SHELL_H_
#define __SHELL_H_

#include "ulp/sys.h"
#include "shell/ansi.h"
#include "linux/list.h"

#ifndef CONFIG_SHELL_PROMPT
#define CONFIG_SHELL_PROMPT "ulicar# "
#endif

#ifndef CONFIG_SHELL_BANNER
#define CONFIG_SHELL_BANNER "Welcome to Ulicar Console"
#endif

#ifndef CONFIG_SHELL_LEN_CMD_MAX
#define CONFIG_SHELL_LEN_CMD_MAX 32
#endif

#ifndef CONFIG_SHELL_NR_PARA_MAX
#define CONFIG_SHELL_NR_PARA_MAX 8
#endif

#ifndef CONFIG_SHELL_LEN_HIS_MAX
#define CONFIG_SHELL_LEN_HIS_MAX 64
#endif

struct cmd_context_s;

typedef struct shell_s {
	#define SHELL_STATUS_IDLE 1
	#define SHELL_STATUS_BUSY 2
	#define SHELL_STATUS_EXEC 3
	uint32_t status : 8;

#if CONFIG_CPU_CVM0146 == 1
	#define SHELL_CONFIG_DEF  0
#else
	#define SHELL_CONFIG_DEF  (SHELL_CONFIG_MUTE)
#endif
	#define SHELL_CONFIG_MUTE (1<<0)
	#define SHELL_CONFIG_LOCK (1<<1)
	#define SHELL_CONFIG_PAUS (1<<2)
	uint32_t config : 8;

#define SHELL_HISTORY_TAG '\n'

#if CONFIG_SHELL_LEN_HIS_MAX > 0
	uint32_t history_size : 16;

	struct list_head history;
	uint16_t history_bytes;
	int8_t history_items_max;
	int8_t history_items;
	int8_t history_item_ridx;
#endif

	/*cmd line*/
	char *linebuf;
	int linebuf_bytes;
	int caret; //new char insert position

	const char *prompt;

	//priv variable, used by cmd.c
	struct cmd_context_s *context; //current cmd context
#if CONFIG_CMD_REPEAT == 1
	struct cmd_context_s *bgcmds;
#endif

} shell_t;

void shell_Init(void);
void shell_Update(void);

//register a new shell based on console driver
//shell_t *shell_register(console_t *cnsl, int sz_linebuf, int sz_history);
shell_t *shell_register_ex(console_t *cnsl, int sz_linebuf, int sz_history, int config);
#define shell_register(cnsl, szl, szh) \
	shell_register_ex(cnsl, szl, szh, SHELL_CONFIG_DEF)
#define shell_register_fast(cnsl) \
	shell_register_ex(cnsl, \
		CONFIG_SHELL_LEN_CMD_MAX, \
		CONFIG_SHELL_LEN_HIS_MAX, \
		SHELL_CONFIG_DEF \
	)

#define shell_register_can(cnsl_can) \
	shell_register_ex( \
		cnsl_can->console, \
		CONFIG_SHELL_LEN_CMD_MAX, \
		CONFIG_SHELL_LEN_HIS_MAX, \
		SHELL_CONFIG_MUTE \
	)

#define shell_register_net(cnsl_net) \
	shell_register_ex( \
		cnsl_net->console, \
		CONFIG_SHELL_LEN_CMD_MAX, \
		CONFIG_SHELL_LEN_HIS_MAX, \
		SHELL_CONFIG_MUTE \
	)

/*to dynamic register a new shell console device with specified history buffer size*/
void shell_mute_set(const char *name, int y); //disable shell echo
#define shell_mute(name) shell_mute_set(name, 1)
#define shell_unmute(name) shell_mute_set(name, 0)
int shell_is_muted(const char *name);
int shell_is_paused(const char *name);

void shell_lock_set(const char *name, int y); //disable shell input
#define shell_lock(name) shell_lock_set(name, 1)
#define shell_unlock(name) shell_lock_set(name, 0)

//void shell_trap(const char *name, cmd_t *cmd);
void shell_prompt(const char *name, const char *prompt);
void shell_pause(const char *name, int y);

/*to execute a cmd in specified console*/
int shell_execute(const char *name, const char *cmdline);

/*read a line from current console, blocked until line input finished, note:
1, sys_update() is been called inside the wait loop
2, current console is used, but current console's shell will not been used
*/
char *shell_readline(const char *prompt);

//callback
int shell_on_exec(char *cmdline);

//low-level api
shell_t *shell_get(const char *name);
shell_t *shell_new(int sz_linebuf, int sz_history);
void shell_free(shell_t *);
int shell_readline_update(shell_t *shell);

#endif /*__SHELL_H_*/
