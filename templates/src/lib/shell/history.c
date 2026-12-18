/*
 * 	miaofng@2022-10-03 new algo for command history process
 */

#include "ulp/sys.h"
#include "shell/shell.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ulp/console.h"
#include <stdarg.h>
#include <ctype.h>
#include "linux/list.h"

typedef struct {
	int bytes;
	struct list_head list;
} shell_history_t;

#if CONFIG_SHELL_LEN_HIS_MAX > 0
static shell_history_t *history_get_by_idx(shell_t *s, int idx)
{
	shell_history_t *item = NULL;
	struct list_head *pos;
	int i = 0;
	list_for_each(pos, &s->history) {
		if(i ++ == idx) {
			item = list_entry(pos, shell_history_t, list);
			break;
		}
	}

	return item;
}

static void history_del_oldest(shell_t *s)
{
	shell_history_t *item = NULL;
	sys_assert(!list_empty(&s->history));
	item = list_first_entry(&s->history, shell_history_t, list);
	s->history_bytes -= item->bytes;
	s->history_items -= 1;
	s->history_item_ridx = s->history_items;
	list_del(&item->list);
	sys_free(item);
}

int shell_HistoryGet(shell_t *s, char *cmdline, char key)
{
	int ecode = -1;
	shell_history_t *history_item;
	sys_verify(!list_empty(&s->history));

	//prepare for next time access
	if(key == 'U') {
		s->history_item_ridx -= 1;
		if(s->history_item_ridx < 0)
			s->history_item_ridx = 0;
	}

	if(key == 'D') {
		s->history_item_ridx += 1;
		if(s->history_item_ridx > s->history_items)
			s->history_item_ridx = s->history_items;
	}

	history_item = history_get_by_idx(s, s->history_item_ridx);
	if(history_item) {
		char *cmd_history = (char *)(history_item + 1);
		strcpy(cmdline, cmd_history);
	}
	else strcpy(cmdline, "");
	ecode = 0;
error:
	return ecode;
}

int shell_HistoryAdd(shell_t *s, const char *cmdline)
{
	int ecode = -1;
	int bytes = strlen(cmdline);
	shell_history_t *item = NULL;
	char *linebuf;

	sys_verify((bytes > 0) && (bytes < s->history_size));
	if(s->history_items) {
		shell_history_t *last_item = history_get_by_idx(s, s->history_items - 1);
		if(last_item->bytes == bytes) {
			char *last_cmd = (char *)(last_item + 1);
			sys_verify(strcmp(last_cmd, cmdline));
		}
	}

	item = sys_malloc(sizeof(shell_history_t) + bytes + 1);
	sys_verify(item != NULL);
	linebuf = (char *)(item + 1);
	strcpy(linebuf, cmdline);
	item->bytes = bytes;

	//check items nr overflow
	while(s->history_items >= s->history_items_max)
		history_del_oldest(s);

	//check bytes overflow
	while(s->history_size - s->history_bytes < bytes)
		history_del_oldest(s);

	//add the item to history now
	list_add_tail(&item->list, &s->history);
	s->history_bytes += item->bytes;
	s->history_items += 1;

	ecode = 0;
error:
	s->history_item_ridx = s->history_items;
	if(ecode && item) sys_free(item);
	return ecode;
}
#endif
