/*
 * 	miaofng@2009 initial version
 * 	miaofng@2019 simplify
 */

#include "ulp/sys.h"
#include "shell/shell.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shell/cmd.h"
#include "ulp/console.h"
#include <stdarg.h>
#include <ctype.h>
#include "version.h"

#if CONFIG_SHELL_LEN_HIS_MAX > 0
extern int shell_HistoryGet(shell_t *s, char *cmdline, char key);
extern int shell_HistoryAdd(shell_t *s, const char *cmdline);
#else
#define shell_HistoryGet(...) sys_assert(1 == 0)
#define shell_HistoryAdd(...)
#endif

#ifdef CONFIG_BOARD_NAME
static const char *shell_prompt_def = CONFIG_BOARD_NAME"# ";
#else
static const char *shell_prompt_def = CONFIG_SHELL_PROMPT;
#endif

#define shell_print(s, ...) do { \
	if(!(s->config & SHELL_CONFIG_MUTE)) \
		printf(__VA_ARGS__); \
} while (0)

/*remove char@caret-1, char@caret-2, ... total nchars,
return nchars deleted*/
static char *shell_str_delete(char *line, int caret, int nchars_to_del)
{
	int bytes = strlen(line);

	line[caret - 1] = '\0';
	nchars_to_del = (nchars_to_del > caret) ? caret : nchars_to_del;
	int bytes_after_caret = bytes - caret;

	if(bytes_after_caret > 0) {
		int src, dst;
		for(int i = 0; i < bytes_after_caret; i ++) {
			src = caret + i;
			dst = src - nchars_to_del;
			line[dst] = line[src];
		}

		line[dst + 1] = '\0';
	}
	return &line[caret - nchars_to_del];
}

static char *shell_str_insert(char *line, int caret, int key)
{
	int src, dst;
	int bytes = strlen(line);
	int bytes_after_caret = bytes - caret;
	for(int i = 0; i < bytes_after_caret; i ++) {
		src = bytes - i - 1;
		dst = src + 1;
		line[dst] = line[src];
	}

	line[caret] = (char) key;
	line[bytes + 1] = '\0';
	return &line[caret + 1];
}

static void shell_str_inc_or_dec(char *line, int caret, char key)
{
	if(!isdigit(line[caret]))
		return;

	for(;caret >= 0; caret --) {
		char c = line[caret];
		if(c == '.') continue;
		if(isdigit(c)) {
			if(key == 'U') {
				if(c != '9') {
					line[caret] = c + 1;
					break;
				}
				else line[caret] = '0';
			}
			if(key == 'D') {
				if(c != '0') {
					line[caret] = c - 1;
					break;
				}
				else line[caret] = '9';
			}
		}
		else break;
	}
}

static void shell_str_trim(char *line)
{
	int n = strlen(line);
	//trim tail
	for(int i = 0; i < n; i ++ ) {
		int p = n - i - 1;
		if((line[p] == ' ') || (line[p] == '\t')) {
			line[p] = '\0';
		}
                else break;
	}
	//trim head
	for(int src = 0, dst = 0;; src ++) {
		char c = line[src];
		if(c == '\0') break;
		if((c != ' ') && (c != '\t')) break;
		line[dst ++] = line[src];
	}
}

shell_t *shell_get(const char *name)
{
	console_t *console = console_get(name);
	sys_assert(console != NULL);
	shell_t *shell = console->shell;
	return shell;
}

shell_t *shell_new(int sz_linebuf, int sz_history)
{
	sys_assert(sz_linebuf >= 0);
	sys_assert(sz_history >= 0);

	int sz = sizeof(shell_t);
	sz += sz_linebuf;
	sz += sz_history;

	shell_t *s = (shell_t *) sys_malloc(sz);
	if(s != NULL) {
		memset(s, 0x00, sz);
		s->status = SHELL_STATUS_IDLE;
		s->prompt = shell_prompt_def;
		if(sz_linebuf) {
			s->linebuf = (char *) s + sizeof(shell_t);
			s->linebuf_bytes = sz_linebuf;
		}

#if CONFIG_SHELL_LEN_HIS_MAX > 0
		INIT_LIST_HEAD(&s->history);
		s->history_bytes = 0;
		s->history_size = sz_history;
		s->history_items = 0;
		s->history_items_max = 8;
		s->history_item_ridx = 0;
		shell_HistoryAdd(s, "help");
#endif
	}

	return s;
}

shell_t *shell_register_ex(console_t *cnsl, int sz_linebuf, int sz_history, int config)
{
	sys_assert(cnsl != NULL);
	sys_assert(cnsl->shell == NULL);
	shell_t *shell = shell_new(sz_linebuf, sz_history);
	sys_assert(shell != NULL);
	cnsl->shell = shell;
	shell->config = (uint32_t) config;
	console_t *console_last = console_select(cnsl);

	shell_print(shell, "\033c"); /*clear screen*/
	if(!(shell->config & SHELL_CONFIG_MUTE)) {
		sys_info("cnsl: %s is registered as console\n", cnsl->name);
	}

	shell_print(shell, "<+%d, build: %s\n", CONFIG_BOARD_ERP, CONFIG_VERSION);
#ifdef CONFIG_BOARD_NAME
	shell_print(shell, "Welcome to %s Console\n", CONFIG_BOARD_NAME);
#else
	shell_print(shell, "%s\n", CONFIG_SHELL_BANNER);
#endif
	shell_print(shell, "Press ALT+m to Switch Auto/Manual Mode\n");
#if CONFIG_CMD_REPEAT == 1
	shell_print(shell, "Press CTL+x to Exit cmd suffix with '&'\n");
#endif
	shell_print(shell, "Press CTL+r to Reset ...\n");

#if CONFIG_SHELL_AUTORUN == 1
#endif
	console_select(console_last);
	return shell;
}

void shell_free(shell_t *s)
{
#if CONFIG_CMD_REPEAT == 1
	if(s->bgcmds) {
		//...?
	}
#endif

	sys_free(s);
}

void shell_Init(void)
{
#ifdef stdout
	setbuf(stdout, 0);
	#ifdef __ICCARM__
	setbuf(stderr, 0);
	#endif
#endif

	cmd_Init();
}

void shell_Update(void)
{
	const char *name;
	console_t *console, *console_last;
	shell_t *shell = NULL;

	console_last = console_get(NULL);
	for(int i = 0;; i ++) {
		name = console_enum(i);
		if(name == NULL) break; //last one

		console = console_get(name);
		sys_assert(console != NULL);

		shell = console->shell;
		if(shell == NULL) {
			/*it is a outlying cnsl, not registered yet
			ignore it*/
			continue;
		}

		//console is locked, do nothing
		if(shell->config & SHELL_CONFIG_LOCK) {
			continue;
		}

		console_select(console);
#if CONFIG_CMD_REPEAT == 1
		if(shell->bgcmds) {
			if(shell->config & SHELL_CONFIG_PAUS) {}
			else {
				cmd_queue_exec(shell);
				if(shell->bgcmds == NULL) {
					shell_print(shell, "%s", shell->prompt);
				}
			}
		}
#endif

		//do not touch read console in case cmd exec not finished
		if(shell->status != SHELL_STATUS_EXEC) {
			shell_readline_update(shell);
			if(shell->status == SHELL_STATUS_EXEC) {
				int err = shell_on_exec(shell->linebuf);
				if(!err) cmd_exec(shell, shell->linebuf);
				shell->status = SHELL_STATUS_IDLE;
#if CONFIG_CONSOLE_LAST_ACTIVE == 1
				console_last = console; //dynamic default console
#endif
			}
		}
	}
	console_select(console_last);
	cmd_Update();
}

__weak int shell_on_exec(char *cmdline)
{
	return 0;
}

void shell_mute_set(const char *name, int enable)
{
	struct shell_s *s = shell_get(name);
	sys_assert(s != NULL);

	if(enable == -1) {
		s->config ^= SHELL_CONFIG_MUTE;
	}
	else {
		enable = (enable) ? SHELL_CONFIG_MUTE : 0;
		s->config &= ~SHELL_CONFIG_MUTE;
		s->config |= enable;
	}
}

int shell_is_muted(const char *name)
{
	struct shell_s *s = shell_get(name);
	sys_assert(s != NULL);
	return (s->config & SHELL_CONFIG_MUTE) ? 1 : 0;
}

void shell_lock_set(const char *name, int enable)
{
	struct shell_s *s = shell_get(name);
	sys_assert(s != NULL);

	enable = (enable) ? SHELL_CONFIG_LOCK : 0;
	s->config &= ~SHELL_CONFIG_LOCK;
	s->config |= enable;
}

/*
int shell_trap(const struct console_s *cnsl, cmd_t *cmd)
{
	int ret = -1;
	struct shell_s *s = shell_get(cnsl);
	if(s != NULL) {
		s->cmd_queue.trap = cmd;
		ret = 0;
	}
	return ret;
}
*/

void shell_prompt(const char *name, const char *prompt)
{
	struct shell_s *s = shell_get(name);
	sys_assert(s != NULL);
	s->prompt = prompt;
}

void shell_pause(const char *name, int y)
{
	struct shell_s *s = shell_get(name);
	sys_assert(s != NULL);
	s->config &= ~ SHELL_CONFIG_PAUS;
	s->config |= y ? SHELL_CONFIG_PAUS : 0;
}

int shell_is_paused(const char *name)
{
	struct shell_s *s = shell_get(name);
	sys_assert(s != NULL);
	return (s->config & SHELL_CONFIG_PAUS) ? 1 : 0;
}

int shell_execute(const char *name, const char *cmdline)
{
	struct shell_s *shell = shell_get(name);
	return cmd_exec(shell, cmdline);
}

/*read a line of string from specifed console, note:
cnsl->shell->cmd_buffer will be affected*/
int shell_readline_update(shell_t *shell)
{
	if(shell->status == SHELL_STATUS_IDLE) {
		shell->status = SHELL_STATUS_BUSY;
#if CONFIG_CMD_REPEAT == 1
		if(shell->bgcmds == NULL)
#endif
		{
			shell_print(shell, "%s", shell->prompt);
		}

		if(shell->caret != 0) {
			/* to handle cmd already prepared situation, such as:
			'+'/'-' key for fast debug */
			shell_print(shell, "%s", shell->linebuf);
			shell_print(shell, "\033[%dD", strlen(shell->linebuf)); /*mov cursor to left*/
			shell_print(shell, "\033[%dC", shell->caret); /*mov cursor to right*/
		}
		else {
			memset(shell->linebuf, 0x00, shell->linebuf_bytes);
		}
	}

	long key; int ch;
	int nchars = strlen(shell->linebuf);
	int nchars_after_caret = nchars - shell->caret;

	//'[' = 0x5B
	#define KEY_ALT_m (0x001B00 | ('m' << 0x00))
	#define KEY_ALT_M (0x001B00 | ('M' << 0x00))
	#define KEY_DIR_U (0x1B5B00 | ('A' << 0x00))
	#define KEY_DIR_D (0x1B5B00 | ('B' << 0x00))
	#define KEY_DIR_R (0x1B5B00 | ('C' << 0x00))
	#define KEY_DIR_L (0x1B5B00 | ('D' << 0x00))
	#define KEY_HOME  (0x1B5B00 | ('1' << 0x00)) //49
	#define KEY_END   (0x1B5B00 | ('4' << 0x00)) //52

	while(console_IsNotEmpty()) {
		key = ch = console_getch();
		if(ch == 0x1B) {
			ch = console_getch();
			key = (key << 0x08) | ch;
			if(ch == '[') {
				ch = console_getch();
				key = (key << 0x08) | ch;
			}
		}

		switch(key) {
		case '\n':
			continue;
		case 18: /*ctrl-r*/
			strcpy(shell->linebuf, "*RST");
			shell_print(shell, "\n");
			shell->caret = 0; shell->status = SHELL_STATUS_EXEC;
			break;
		case 24: /*ctrl-x*/
			strcpy(shell->linebuf, "kill all");
			shell_print(shell, "\n");
			shell->caret = 0; shell->status = SHELL_STATUS_EXEC;
			break;
		case 3: /*ctrl-c*/
			strcpy(shell->linebuf, "pause");
			shell_print(shell, "\n");
			shell->caret = 0; shell->status = SHELL_STATUS_EXEC;
			break;
		case KEY_ALT_M:
		case KEY_ALT_m:
			strcpy(shell->linebuf, "shell -x");
			shell_print(shell, "\n");
			shell->caret = 0; shell->status = SHELL_STATUS_EXEC;
			break;
#if CONFIG_CMD_RET_OPT
		case '@':
			shell_print(shell, "%c", '\r');
#endif
		case '\r': // Return
			shell_print(shell, "\n");
			shell->caret = 0; shell->status = SHELL_STATUS_EXEC;
			break;

		case 8:
		case 127:
			if(shell->caret >= 1) {
				const char *str_been_moved = shell_str_delete(shell->linebuf, shell->caret, 1);
				shell->caret --;
				shell_print(shell, "%c", ch);
				shell_print(shell, "\033[s"); /*save cursor pos*/
				shell_print(shell, "\033[K"); /*clear contents after cursor*/
				shell_print(shell, "%s", str_been_moved);
				shell_print(shell, "\033[u"); /*restore cursor pos*/
			}
			break;

		case KEY_DIR_U:
		case KEY_DIR_D:
			if(shell->caret == nchars) {
#if CONFIG_SHELL_LEN_HIS_MAX > 0
				if(shell->caret >= 1) shell_print(shell, "\033[%dD", shell->caret); /*mov cursor to left*/
				shell_print(shell, "\033[K"); /*clear contents after cursor*/

				//history cmds invocation
				shell_HistoryGet(shell, shell->linebuf, key == KEY_DIR_U ? 'U' : 'D');
				shell->caret = strlen(shell->linebuf);
				shell_print(shell, "%s", shell->linebuf);
#endif
			}
			else {
				//fast digit +/-
				if(isdigit(shell->linebuf[shell->caret])) {
					shell_str_inc_or_dec(shell->linebuf, shell->caret, key == KEY_DIR_U ? 'U' : 'D');
					if(shell->caret >= 1) shell_print(shell, "\033[%dD", shell->caret); /*mov cursor to left*/
					shell_print(shell, "\033[K"); /*clear contents after cursor*/
					shell_print(shell, "%s\n", shell->linebuf);
					shell->status = SHELL_STATUS_EXEC;
					break;
				}
			}
			break;

		case KEY_DIR_R:
			if(shell->caret < nchars) {
				shell->caret ++;
				shell_print(shell, "\033[C"); /*mov cursor right*/
			}
			break;
		case KEY_DIR_L:
			if(shell->caret >= 1) {
				shell->caret --;
				shell_print(shell, "\033[D"); /*mov cursor left*/
			}
			break;

		case KEY_HOME:
			console_getch(); //'~'
			if(shell->caret >= 1) shell_print(shell, "\033[%dD", shell->caret); /*mov cursor to left*/
			shell->caret = 0;
			break;

		case KEY_END:
			console_getch(); //'~'
			if(shell->caret < nchars) shell_print(shell, "\033[%dC", nchars_after_caret); /*mov cursor to right*/
			shell->caret = nchars;
			break;

		default:
			if(isprint(key) || (key == '\t')) {
				if(nchars < shell->linebuf_bytes - 1) {
					const char *str_been_moved = shell_str_insert(shell->linebuf, shell->caret, key);
					shell->caret ++;
					shell_print(shell, "%c", ch);
					shell_print(shell, "\033[s"); /*save cursor pos*/
					shell_print(shell, "\033[K"); /*clear contents after cursor*/
					shell_print(shell, "%s", str_been_moved);
					shell_print(shell, "\033[u"); /*restore cursor pos*/
				}
			}
			break;
		}

		if(shell->status == SHELL_STATUS_EXEC) {
			shell_str_trim(shell->linebuf);
			shell_HistoryAdd(shell, shell->linebuf);
			break;
		}
	}

	return shell->status;
}

char *shell_readline(const char *prompt)
{
	console_t *console = console_get(NULL);
	shell_t *shell = console->shell;
	sys_assert(shell != NULL);

	shell_t *s = shell_new(0, CONFIG_SHELL_LEN_HIS_MAX);
	sys_assert(s != NULL);

	//reuse current shell's linebuf
	s->linebuf = shell->linebuf;
	s->linebuf_bytes = shell->linebuf_bytes;
	s->prompt = prompt;

	//shell's status re-init
	shell->status = SHELL_STATUS_IDLE;
	shell->caret = 0;

	//wait-loop
	do {
		sys_update();
		shell_readline_update(s);
	} while(s->status == SHELL_STATUS_BUSY);

	shell_free(s);
	return shell->linebuf;
}
