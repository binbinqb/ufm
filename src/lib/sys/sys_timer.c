/**
 * @file sys_timer.c
 * @brief Manage the fixed software timer pool and foreground callbacks.
 * @details Timer registration and cancellation share the BASEPRI guard. The
 * foreground copies due slots before dispatch and diagnostic rows before output.
 * @author binbina
 * @date 2026-12-26
 * @version V1.1.0
 * @par Original implementation
 * miaofng, 2021-09-13. Hash table added 2021-12-14.
 */
#include "ulp/sys.h"
#include "ulp/sys_timer.h"
#include "linux/list.h"
#include "linux/hashtable.h"
#include "linux/jhash.h"
#include "intrinsics.h"
#include <string.h>

#define NTIMER_BITS 5
#define NTIMERS (1 << NTIMER_BITS)
#define HASH(cb, cp) jhash_2words((u32)cb, (u32)cp, 0)

typedef struct sys_timer_s {
	time_t deadline;
	const void* callback;
	const void* callpara;
	uint32_t idx : 8; //only for debug purpose
	uint32_t sorted : 1; //order by deadline already
	uint32_t used : 1; //only for debug purpose
	uint32_t due : 1;
	uint32_t running : 1;
	struct list_head list; //list for free or used
	struct hlist_node hash; //for hash table use
} sys_timer_t;

DECLARE_HASHTABLE(sys_timers, NTIMER_BITS);
static sys_timer_t sys_timer_list[NTIMERS];
struct list_head sys_timer_idle;
struct list_head sys_timer_used;

static bool dispatching;
static uint8_t sys_timer_used_cnt;
static uint8_t sys_timer_used_cnt_max;

static sys_timer_t *sys_timer_malloc(void)
{
	sys_timer_t *timer = NULL;
	sys_verify(!list_empty(&sys_timer_idle));
	timer = list_first_entry(&sys_timer_idle, sys_timer_t, list);
	list_move_tail(&timer->list, &sys_timer_used);
	timer->callback = NULL;
	timer->callpara = NULL;
	timer->used = 1;
	timer->sorted = 0;

	//for stat purpose
	sys_timer_used_cnt += 1;
	if(sys_timer_used_cnt > sys_timer_used_cnt_max)
		sys_timer_used_cnt_max = sys_timer_used_cnt;

error:
	return timer;
}

static void sys_timer_free(sys_timer_t *timer)
{
	timer->sorted = 0;
	timer->used = 0;
	timer->due = 0;
	timer->running = 0;
	list_move_tail(&timer->list, &sys_timer_idle);
	sys_timer_used_cnt -= 1;
}

/**
 * @brief Read the earliest active deadline without changing dispatch order.
 * @return Signed milliseconds remaining, or one hour for an empty pool.
 */
int sys_timer_ms_left_min(void)
{
	sys_irq_state_t state = sys_irq_save();
	const sys_timer_t *earliest = NULL;
	struct list_head *pos;
	int ms_left = 3600000;

	/* An ISR can insert or rearm a timer after the last foreground sort. */
	list_for_each(pos, &sys_timer_used) {
		const sys_timer_t *timer = list_entry(pos, sys_timer_t, list);
		if (earliest == NULL || time_diff(timer->deadline, earliest->deadline) < 0)
			earliest = timer;
	}
	if (earliest != NULL)
		ms_left = time_left(earliest->deadline);
	sys_irq_restore(state);
	return ms_left;
}

void sys_timer_init(void)
{
	hash_init(sys_timers);
	dispatching = false;
	memset(sys_timer_list, 0, sizeof(sys_timer_list));
	INIT_LIST_HEAD(&sys_timer_idle);
	INIT_LIST_HEAD(&sys_timer_used);
	sys_timer_used_cnt = 0;
	sys_timer_used_cnt_max = 0;

	memset(sys_timers, 0x00, sizeof(sys_timers));
	for(int i = 0; i < NTIMERS; i ++) {
		sys_timer_t *timer = &sys_timer_list[i];
		INIT_LIST_HEAD(&timer->list);
		timer->idx = i;
		list_add_tail(&timer->list, &sys_timer_idle);
	}
}

/*to found the timer with deadline later than para specified */
static struct list_head* sys_timer_search_by_deadline(time_t deadline)
{
	struct list_head *pos, *next = NULL;
	list_for_each(pos, &sys_timer_used) {
		sys_timer_t *timer = list_entry(pos, sys_timer_t, list);
		if(timer->sorted) {
			if(time_diff(timer->deadline, deadline) > 0) {
				//found the next timer, insert to the front of it
				next = pos;
				break;
			}
		}
	}
	return next;
}

//move timers from wait queue to used
static void sys_timer_sort_by_deadline(void)
{
	struct hlist_node *pos = NULL;
	hash_for_each(sys_timers, pos) {
		sys_timer_t *timer = hlist_entry(pos, sys_timer_t, hash);
		if(!timer->sorted) {
			struct list_head *next = sys_timer_search_by_deadline(timer->deadline);
			if(next == NULL) next = &sys_timer_used;
			list_move_tail(&timer->list, next);
			timer->sorted = 1;
		}
	}
}

void sys_timer_update(void)
{
	uint8_t pending[NTIMERS];
	unsigned count = 0;
	sys_irq_state_t state = sys_irq_save();
	/* 回调中的 sys_mdelay 会再次进入系统更新，外层负责本轮分发。 */
	if (dispatching) {
		sys_irq_restore(state);
		return;
	}
	dispatching = true;
	sys_timer_sort_by_deadline();

	/* 只保存本轮到期的槽号，回调可能取消后继并立即复用其节点。 */
	struct list_head *pos;
	list_for_each(pos, &sys_timer_used) {
		sys_timer_t *timer = list_entry(pos, sys_timer_t, list);
		if (time_left(timer->deadline) > 0)
			break;
		timer->due = 1;
		pending[count++] = timer->idx;
	}
	sys_irq_restore(state);

	for (unsigned i = 0; i < count; ++i) {
		state = sys_irq_save();
		sys_timer_t *timer = &sys_timer_list[pending[i]];
		if (!timer->due) {
			sys_irq_restore(state);
			continue;
		}
		timer->due = 0;
		timer->running = 1;
		const void *callback = timer->callback;
		const void *arg = timer->callpara;
		sys_irq_restore(state);

		int ms;
		if (arg)
			ms = ((int (*)(const void *))callback)(arg);
		else
			ms = ((int (*)(void))callback)();

		state = sys_irq_save();
		/* 取消、复用或显式重设均清除 running，即使截止时间相同。 */
		if (timer->running) {
			timer->running = 0;
			if (ms > 0) {
				timer->deadline = time_get(ms);
				timer->sorted = 0;
			} else {
				hash_del(&timer->hash);
				sys_timer_free(timer);
			}
		}
		sys_irq_restore(state);
	}

	state = sys_irq_save();
	sys_timer_sort_by_deadline();
	dispatching = false;
	sys_irq_restore(state);
}

static sys_timer_t* sys_timer_search_by_callback(const void *callback, const void *callpara)
{
	uint32_t key = HASH(callback, callpara);
	struct hlist_node *pos = NULL;
	sys_timer_t *result = NULL;

	hash_for_each_possible(sys_timers, pos, key) {
		sys_timer_t *timer = hlist_entry(pos, sys_timer_t, hash);
		if((timer->callback == callback) && (timer->callpara == callpara)) {
			result = timer;
			break;
		}
	}
	return result;
}

int sys_alarm_ex(int delay_ms, const void *callback, const void *callpara)
{
	if (!callback)
		return -1;
	int ecode = -1;
	sys_timer_t *timer;
	uint32_t key = HASH(callback, callpara);

	sys_irq_state_t state = sys_irq_save();
	timer = sys_timer_search_by_callback(callback, callpara);
	if(timer == NULL) {
		timer = sys_timer_malloc();
		sys_verify(timer != NULL);
		hash_add(sys_timers, &timer->hash, key);

		timer->callback = callback;
		timer->callpara = callpara;
	}

	timer->due = 0;
	timer->running = 0;
	timer->deadline = time_get(delay_ms);
	timer->sorted = 0;
	ecode = 0;
error:
	sys_irq_restore(state);
	return ecode;
}

void sys_alarm_cancel(const void *callback)
{
	sys_irq_state_t state = sys_irq_save();
	sys_timer_t *timer = sys_timer_search_by_callback(callback, NULL);
	if (timer) {
		hash_del(&timer->hash);
		sys_timer_free(timer);
	}
	sys_irq_restore(state);
}

#if CONFIG_LIB_SHELL == 1
typedef struct {
	uint32_t callback;
	uint32_t argument;
	int32_t remaining_ms;
	uint8_t index;
	uint8_t sorted;
	uint8_t bucket;
} timer_row_t;

/* Foreground Shell only. Never follow a live timer link during UART output. */
static timer_row_t timer_rows[NTIMERS];
static bool timer_printing;

/** @brief Copy a timer under the timer lock. */
static void capture_row(timer_row_t *row, const sys_timer_t *timer, unsigned bucket)
{
	row->callback = (uint32_t)(uintptr_t)timer->callback;
	row->argument = (uint32_t)(uintptr_t)timer->callpara;
	row->remaining_ms = time_left(timer->deadline);
	row->index = timer->idx;
	row->sorted = timer->sorted;
	row->bucket = (uint8_t)bucket;
}

/** @brief Capture a deadline or hash traversal, then print with the caller's mask restored. */
static void print_timers(bool by_deadline, const void *filter)
{
	unsigned count = 0;
	sys_irq_state_t state = sys_irq_save();
	if (by_deadline) {
		struct list_head *pos;
		sys_timer_sort_by_deadline();
		list_for_each(pos, &sys_timer_used) {
			sys_timer_t *timer = list_entry(pos, sys_timer_t, list);
			capture_row(&timer_rows[count++], timer, 0);
		}
	} else {
		struct hlist_node *pos = NULL;
		hash_for_each(sys_timers, pos) {
			sys_timer_t *timer = hlist_entry(pos, sys_timer_t, hash);
			if (filter == NULL || filter == timer->callback)
				capture_row(&timer_rows[count++], timer, bkt);
		}
	}
	sys_irq_restore(state);

	timer_printing = true;
	for (unsigned i = 0; i < count; ++i) {
		const timer_row_t *row = &timer_rows[i];
		if (by_deadline) {
			printf("{'seq':%02u, 'idx':%02d, 'cb':%08x, 'cp':%08x, 'sorted':%d, 'ms':%08d}\n",
				i, row->index, (unsigned)row->callback, (unsigned)row->argument,
				row->sorted, (int)row->remaining_ms);
		} else {
			printf("{'bkt':%02d, 'idx:%02d, 'cb':%08x, 'cp':%08x, 'sorted':%d, 'ms':%04d}\n",
				row->bucket, row->index, (unsigned)row->callback, (unsigned)row->argument,
				row->sorted, (int)row->remaining_ms);
		}
	}
	printf("total = %u\n", count);
	timer_printing = false;
}

#include "shell/cmd.h"

static int cmd_stimer_func(int argc, char *argv[])
{
	/* 两个前台命令共用一份快照。输出中重入时不能改写快照，也不能再调用 printf。 */
	if (timer_printing) {
		return -1;
	}

	const char *usage = {
		"usage:\n"
		"stimer info           show timer usage\n"
		"stimer list [cb]      show timer list\n"
		"stimer sort           show timer in time sequence\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_INFO,
		CMD_LIST,
		CMD_SORT,
	};

	const char *cmd_list[] = {"info", "list", "sort"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_INFO:
		{
			printf("<+0, {'used':%d, 'used_max':%d, 'total':%d, 'left_ms':%d}\n",
				sys_timer_used_cnt,
				sys_timer_used_cnt_max,
				NTIMERS,
				sys_timer_ms_left_min()
			);
		}
		return 0;
	case CMD_LIST:
		{
			const void *callback = NULL;
			if (argc > 2)
				callback = (const void *)(uintptr_t)htoi(argv[2]);
			print_timers(false, callback);
		}
		return 0;
	case CMD_SORT:
		print_timers(true, NULL);
		return 0;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

DECLARE_CMD(cmd_stimer) = {"stimer", cmd_stimer_func, "stimer monitor cmds"};
#endif
