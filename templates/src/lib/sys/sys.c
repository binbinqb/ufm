/**
 *  \file sys.c
 *  \brief
 *  2021-06-17 initial version by miaofng
 */
#include "ulp/sys.h"
#include "ulp/led.h"
#include "ulp/console.h"
#include "ulp/sys_timer.h"
#include "ulp/os.h"
#include "shell/shell.h"
#include "ulp/net.h"
#if CONFIG_LIB_LWIP == 1
#include "ulp/net.h"
#endif

int sys_ecode = 0;
const char *sys_emsg = "OK";
static uint8_t sys_low_power_mode = 0;

__weak void __sys_init(void) {}
__weak void __sys_tick(void) {}
__weak void __sys_ready(void) {}
__weak void __sys_update(void) {}

__weak const sys_emsg_t sys_emsg_list[] = {
	{0, "OK"},
};

int sys_low_power(int low_power_mode)
{
	sys_low_power_mode = low_power_mode;
	return 0;
}

void sys_update(void)
{
	if(sys_low_power_mode == 0) { //traditional mode
		__sys_update();

		#if CONFIG_LED_SYS_ECODE == 1
		if(sys_ecode) led_on(LED_ERR);
		else led_off(LED_ERR);
		#endif

		#if CONFIG_CONSOLE_BRIDGE == 1
		console_update();
		#endif

		#if CONFIG_LIB_SHELL == 1
		shell_Update();
		#endif

#if CONFIG_WITH_RTOS == 1
#else
		#if CONFIG_LIB_LWIP == 1
		net_update();
		#endif
#endif
	}

#if CONFIG_SYS_TIMER == 1
	sys_timer_update();
#else
	__sys_update();
	led_update();
#endif

#if CONFIG_SYS_TIMER == 1
	if(sys_low_power_mode) {
		int ms_to_wakeup = sys_timer_ms_left_min();
		if(ms_to_wakeup > 0) {
			sys_halt(ms_to_wakeup);
		}
		else {
			//don't sleep! get up and work first ...
		}
	}
#endif

#if CONFIG_WITH_RTOS == 1
	os_sleep(0);
#endif
}

__weak void sys_mdelay(int ms)
{
	time_t deadline = time_get(ms);
	while(time_left(deadline) > 0) {
		sys_update();
	}
}

__weak const char *sys_translate(int ecode)
{
	const char *emsg = "UNDEF";
	for(int i = 0;; i ++) {
		if(ecode == sys_emsg_list[i].ecode) {
			emsg = sys_emsg_list[i].emsg;
			break;
		}
		if(sys_emsg_list[i].ecode == 0) {
			//list is finished
			break;
		}
	}

	return emsg;
}

static int mem_detect(uint32_t addr, uint32_t step, uint32_t step_min)
{
	uint32_t addr_good_last = addr;
	for(int i = 0;; i += step) {
		if(!__sys_mem_detect(addr + i)) addr_good_last = addr + i;
		else {
			addr += i;
			if(step > step_min) {
				addr = mem_detect(addr_good_last, step >> 1, step_min);
			}
			break;
		}
	}
	return addr;
}

__weak int __sys_mem_detect(uint32_t addr) {
	return -1;
}

int sys_mem_detect_size(uint32_t addr, uint32_t step_max)
{
	uint32_t step_min = step_max >> 8;
	step_min = step_min < 16 ? 16 : step_min;

	uint32_t addr_last = mem_detect(addr, step_max, step_min);
	addr_last &= ~(step_min - 1);
	return addr_last - addr;
}

#include "linux/list.h"
#include <string.h>

typedef struct rsrc_s {
	const char *name;
	int nr_of_ch;
	struct list_head list;
	struct list_head user_list;
} rsrc_t;

typedef struct user_s {
	int ch; //range: 0 .. nr_of_ch - 1
	const char *name;
	struct list_head list;
} user_t;

LIST_HEAD(rsrc_list);

static rsrc_t *rsrc_search(const char *name)
{
	rsrc_t *found = NULL;
	struct list_head *pos;
	list_for_each(pos, &rsrc_list) {
		rsrc_t *rsrc = list_entry(pos, rsrc_t, list);
		if(!strcmp(rsrc->name, name)) {
			found = rsrc;
			break;
		}
	}

	return found;
}

static user_t *user_search_by_idx(const rsrc_t *rsrc, int ch)
{
	user_t *found = NULL;
	struct list_head *pos;
	list_for_each(pos, &rsrc->user_list) {
		user_t *user = list_entry(pos, user_t, list);
		if(user->ch == ch) {
			found = user;
			break;
		}
	}

	return found;
}

static user_t *user_search_by_name(const rsrc_t *rsrc, const char *name)
{
	user_t *found = NULL;
	struct list_head *pos;
	list_for_each(pos, &rsrc->user_list) {
		user_t *user = list_entry(pos, user_t, list);
		if(!strcmp(user->name, name)) {
			found = user;
			break;
		}
	}

	return found;
}

void sys_resource_register(const char *name, int nr_of_ch)
{
	rsrc_t *rsrc = rsrc_search(name);
	sys_assert(rsrc == NULL);
	rsrc = sys_malloc(sizeof(rsrc_t));
	sys_assert(rsrc != NULL);
	rsrc->name = name;
	rsrc->nr_of_ch = nr_of_ch;
	INIT_LIST_HEAD(&rsrc->list);
	INIT_LIST_HEAD(&rsrc->user_list);
	list_add(&rsrc->list, &rsrc_list);
}

int sys_resource_malloc(const char *name, const char *requester)
{
	int idx = -1;
	user_t *user = NULL;
	rsrc_t *rsrc = rsrc_search(name);
	sys_assert(rsrc != NULL);

	user = user_search_by_name(rsrc, requester);
	sys_verify(user == NULL);

	for(int ch = 0; ch < rsrc->nr_of_ch; ch ++) {
		user_t *user = user_search_by_idx(rsrc, ch);
		if(user == NULL) {
			idx = ch;
			break;
		}
	}

	sys_assert(idx != -1);
	user = sys_malloc(sizeof(user_t));
	sys_assert(user != NULL);
	user->ch   = idx;
	user->name = requester;
	INIT_LIST_HEAD(&user->list);
	list_add(&user->list, &rsrc->user_list);

error:
	return idx;
}

void sys_resource_free(const char *name, int idx)
{
	rsrc_t *rsrc = rsrc_search(name);
	sys_assert(rsrc != NULL);

	{
		user_t *user = user_search_by_idx(rsrc, idx);
		sys_verify(user != NULL);

		list_del(&user->list);
		sys_free(user);
	}

error:
	return;
}

#if CONFIG_LIB_SHELL == 1
#include "shell/cmd.h"

static void rsrc_print(const rsrc_t *rsrc)
{
	printf("resource '%s': nr_of_ch = %d\n", rsrc->name, rsrc->nr_of_ch);
}

static void user_print(const user_t *user)
{
	printf("ch#%02d: -> %s\n", user->ch, user->name);
}

static void rsrc_dump(const rsrc_t *rsrc)
{
	rsrc_print(rsrc);
	struct list_head *pos;
	list_for_each(pos, &rsrc->user_list) {
		user_t *user = list_entry(pos, user_t, list);
		user_print(user);
	}
}

static void rsrc_dump_all(void)
{
	struct list_head *pos;
	list_for_each(pos, &rsrc_list) {
		rsrc_t *rsrc = list_entry(pos, rsrc_t, list);
		rsrc_dump(rsrc);
	}
}

static int cmd_rsrc_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"RSRC LIST [name]  show resource info\n"
		//"RSRC USER xxx     show resource info of specified user\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_LIST,
		CMD_USER,
	};

	const char *cmd_list[] = {"LIST", "USER"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_LIST:
		if(argc > 2) {
			rsrc_t *rsrc = rsrc_search(argv[2]);
			sys_verify(rsrc != NULL);
			rsrc_dump(rsrc);
		}
		else {
			rsrc_dump_all();
		}
		return 0;
	case CMD_USER:
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_rsrc = {"RSRC", cmd_rsrc_func, "show resource usage"};
DECLARE_SHELL_CMD(cmd_rsrc)
#endif
