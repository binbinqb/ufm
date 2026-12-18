/*
 * 	miaofng@2009 initial version
 */
#ifndef __CMD_H_
#define __CMD_H_

#include "ulp/sys.h"
#include <stdio.h>
#include "shell/shell.h"
#include "common/ulib.h"
#ifndef CONFIG_CMD_WDT_MS
#define CONFIG_CMD_WDT_MS 100
#endif
typedef const struct {
	char *name;
/*cmd_xxx_func(int argc, char *argv) note:
	1, return code: 0 -> finished success, <0 finished with err, >0 repeat exec needed
	2, in repeat exec mode, argc = 0;
*/
	int (*func)(int argc, char *argv[]);
	char *help;
} cmd_t;

typedef struct cmd_context_s {
	uint32_t argc : 8;

	//state flags
	uint32_t yqueue : 1; //in cmd queue
	uint32_t isbusy : 1; //cmd run in process
	uint32_t loop_y : 1; //nloops is effective
	uint32_t random : 1; //random period mode
	uint32_t forward : 1;
	uint32_t fwbytes : 10; //used by cmd forward

	char *argv[CONFIG_SHELL_NR_PARA_MAX];
	const cmd_t *cmd;
	//void *priv; //for cmd_func() itself usage

#if CONFIG_CMD_REPEAT == 1
	time_t timer;
	uint16_t period; //unit: mS, 0: execute in every shell_update
	uint16_t nloops; //0: do not loop, INT_MAX: loop forever
	uint16_t lopcnt;
	struct cmd_context_s *next;
#endif

} cmd_context_t;

#if __ICCARM__ == 1 || __ICCSTM8__ == 1
#pragma section = ".shell.cmd" 4
#define DECLARE_CMD(cmd) \
	const cmd_t cmd @".shell.cmd"
#endif

#if defined(__ARMCC_VERSION) && defined(__clang__)
#define DECLARE_CMD(cmd) const cmd_t cmd __attribute__((used, section("__shell_cmd")))
#elif __CC_ARM == 1
#define DECLARE_CMD(cmd) \
	static const cmd_t cmd __attribute__((used, section("__shell_cmd")))
#endif

#define DECLARE_SHELL_CMD(cmd) \
	DECLARE_CMD(cmd);

#if CONFIG_CMD_REPEAT == 1
//exec the shell->bgcmds
void cmd_queue_exec(shell_t *shell);
void cmd_queue_free(shell_t *shell);
#endif

/*cmd module i/f*/
void cmd_Init(void);
void cmd_Update(void);

/*to get current shell & current cmd context 's cmd status
note: it must be called with in cmd_xxx_func() duration
*/
int cmd_is_repeated(void);

/*overload me if you want realize it by yourself*/
int cmd_xxx_func(int argc, char *argv[]); //called when cmd_not_exist
int cmd_na_func(int argc, char *argv[]); //called when even xxx faild to resolve the cmd

/*
prefix := 'sig_'
or '@sig_'(use @ to do no prefix forward)
or 'slot%d_' for multiple dest

func :=
int (*)(const char *cmdline, int bytes) or
int (*)(int dest, const char *cmdline, int bytes) when prefix := "slot%d_"
*/
int cmd_forward(const char *prefix, void *func);

//provide ulp default build in cmds
int cmd_default_func(int argc, char *argv[]);

//note: will store the context info to shell->context
int cmd_exec(shell_t *shell, const char *cmdline);

/*used in muli-slave situation, such as:
prefix = lv, then
cmd 'lvGPIO' is the same as cmd 'GPIO'
send cmd 'lvGPIO' will only lv mcu respone
(btw: macro CONFIG_CMD_NAK should be set)
*/
void cmd_opt_prefix(const char *prefix);
int cmd_has_prefix(const char *cmd_name);
const char *cmd_skip_prefix(const char *cmd_name);

/*common command related subroutines*/
int cmd_pattern_get(const char *str); //get pattern from a string, such as: "0,2-5,8" or "all,1" for inverse selection
int cmd_pattern_get_ex(const char *str, void *pattern, int bits);

//software watchdog, updateded by *WDT?
int cmd_wdt_is_timeout(void);
int cmd_wdt_trig(void);

//predefined error types
#define CMD_ERR_NONE	"<+0, OK!\n"
#define CMD_ERR_NCMD	"<-1, cmd not exist\n"
#define CMD_ERR_PARA	"<-100, cmd para error\n"
#define CMD_ERR_CNDS	"<-200, cmd refused dueto conditions are not met\n"
#define CMD_ERR_ESYS    "<-201, cmd refused dueto system has error\n"
#define CMD_ERR_EXEC	"<-300, cmd exec error\n"
#define CMD_ERR_EMEM    "<-400, no enough memory\n"

//static error types
#define CMD_ERR_PARA_OF(info) ("<-100, cmd para error(" #info ")\n")
#define CMD_ERR_CNDS_OF(info) ("<-200, cmd cnds error(" #info ")\n")
#define CMD_ERR_EXEC_OF(info) ("<-300, cmd exec error(" #info ")\n")

#define cmd_error(CMD_ERR_XXX) do { \
	printf("%s", CMD_ERR_XXX); \
	return 0; \
} while(0)

#define cmd_echo(ecode, info) do { \
	printf("<%+d, %s\n", ecode, info); \
} while(0)

#define cmd_json(format, ...) do { \
	sprintf(sys_line, format, ##__VA_ARGS__); \
	printf("<+0, %s\n", sys_line); \
} while(0)

#define cmd_return(format, ...) do { \
	sprintf(sys_line, format, ##__VA_ARGS__); \
	printf("<+0, %s\n", sys_line); \
	return 0; \
} while(0)

//dynamic error types
#define cmd_return_err(ecode, format, ...) do { \
	sprintf(sys_line, format, ##__VA_ARGS__); \
	printf("<%+d, %s\n", ecode, sys_line); \
	return 0; \
} while(0)

#define cmd_return_e_para(format, ...) cmd_return_err(-100, format, ##__VA_ARGS__)
#define cmd_return_e_cnds(format, ...) cmd_return_err(-200, format, ##__VA_ARGS__)
#define cmd_return_e_exec(format, ...) cmd_return_err(-300, format, ##__VA_ARGS__)

#endif /*__CMD_H_*/
