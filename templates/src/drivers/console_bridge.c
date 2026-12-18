/*
 * 	miaofng@2010 initial version
 */

#include "ulp/sys.h"
#include "ulp/console.h"
#include "shell/shell.h"
#include "ulp/uart.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "intrinsics.h"
#include "linux/list.h"

typedef struct {
	console_t *x;
	console_t *y;
	struct list_head list;
} cnsl_bridge_t;

static LIST_HEAD(cnsl_bridges);

void console_bridge(console_t *x, console_t *y)
{
	cnsl_bridge_t *bridge = sys_malloc(sizeof(cnsl_bridge_t));
	sys_assert(bridge != NULL);
	bridge->x = x;
	bridge->y = y;
	list_add(&bridge->list, &cnsl_bridges);
}

static int console_forward(console_t *x, console_t *y)
{
	int data;

	//x->y
	while(x->poll(x)) {
		data = x->recv(x);
		y->send(y, data);
	}

	//y->x
	while(y->poll(y)) {
		data = y->recv(y);
		x->send(x, data);
	}
	return 0;
}

void console_update(void)
{
	struct list_head *pos;
	list_for_each(pos, &cnsl_bridges) {
		cnsl_bridge_t *bridge = list_entry(pos, cnsl_bridge_t, list);
		console_forward(bridge->x, bridge->y);
	}
}
