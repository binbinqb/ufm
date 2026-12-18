/**
 *  hpsub.c
 *  miaofng@2020-10-13 initial version
 *  note:
 *  1, fifo@ch340e = 64bytes!!!
 *
 *  principal:
 *  1, sent sub broadcast frame every 100mS(to sync mulitiple base/TDMA)
 *  2, recv card status
 *
 *  miaofng@2021-09-16 separate base managements from hpsub.c
 *  1, busy/free list algo used to handle base enter or exit
 *  2, only do cards store in fifo, then rasp in charge of process and filter
 *  3, warn cards only do distribute, rasp should set/clr card warn status
 *
 */

#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include <string.h>
#include "shell/shell.h"
#include "shell/cmd.h"
#include "hpsub.h"
#include "hp433.h"

#define HPSUB_CARDQ_SIZE 100

static struct list_head hpsub_bases_free;
static struct list_head hpsub_bases_busy;
hpsub_base_t hpsub_bases[HPSUB_NBASE];
hp433_rpt_card_t hpsub_bases_cardq[HPSUB_NBASE][HPSUB_CARDQ_SIZE];
uint8_t hpsub_bases_used;

#define CATALOG_NOT_EXIST 0xFF
static uint8_t hpsub_bases_catalog[HPOS_BID_MAX];
static time_t hpsub_tick_timer = 0;

void hpsub_print_base(const hpsub_base_t *base)
{
	printf("<+0, {'tick':%08d, 'bid':'0x%04x', 'vbat':%d00, 'ncards':%d, 'warn':%d, 'stop':%d, 'lost':%d}\n",
		(int)time_get(0),
		base->info.bid,
		base->info.vbat,
		base->info.ncid,
		base->info.warn,
		base->info.stop,
		(base->timer_lost == 0) ? 1 : 0
	);
}

void hpsub_print_card(const hpsub_card_t *card, uint16_t bid)
{
	char *alarm_status = (card->alarm) ? "A" : "-";
	alarm_status = (card->motionless) ? "M" : alarm_status;
	alarm_status = (card->freefall) ? "F" : alarm_status;

	printf("<+0, {'tick':%08d, 'bid':'0x%04X', 'cid':'0x%04X', 'alarm':'%s', 'vbat':%d00, 'active':%d, 'qos':%d}\n",
		(int)time_get(0),
		bid,
		card->cid,
		alarm_status,
		card->vbat,
		card->rssi,
		card->qosl + (card->qosh << 3)
	);
}

static void print_base_with_cnds(const hpsub_base_t *base)
{
	sys_verify(!shell_is_paused(NULL));
	sys_verify(hpsub_debug.list_stat);
	if(hpsub_debug.bid_y)
		sys_verify(hpsub_debug.bid == base->info.bid);

	hpsub_print_base(base);
error:
	return;
}

hpsub_base_t* hpsub_base_search(uint16_t bid)
{
	int idx;
	hpsub_base_t *base = NULL;
	sys_verify(HPOS_BID_IS_VALID(bid));
	idx = hpsub_bases_catalog[bid];
	sys_verify(idx != CATALOG_NOT_EXIST);
	base = &hpsub_bases[idx];

error:
	return base;
}

static hpsub_base_t* base_insert(uint16_t bid)
{
	hpsub_base_t *base = hpsub_base_search(bid);
	sys_verify(base == NULL);
	sys_verify(!list_empty(&hpsub_bases_free));

	//new base
	base = list_first_entry(&hpsub_bases_free, hpsub_base_s, list);
	list_del(&base->list);

	{
		//init base items
		int idx = base - &hpsub_bases[0];
		memset(base, 0x00, sizeof(hpsub_base_t));
		hpsub_bases_catalog[bid] = (uint8_t) idx;
		base->cardq.data = (char *) hpsub_bases_cardq[idx];
		base->cardq.totalsize = sizeof(hpsub_bases_cardq[idx]);
		buf_init(&base->cardq, 0);
	}

	list_add(&base->list, &hpsub_bases_busy);
	hpsub_bases_used += 1;
error:
	return base;
}

int hpsub_warn_base(uint16_t bid)
{
	int ecode = -1;
	if(bid) {
		hpsub_base_t *base = hpsub_base_search(bid);
		sys_verify(base != NULL);
		base->timer_warn = time_get(HPSUB_WMS);
	}
	else {
		struct list_head *curr;
		list_for_each(curr, &hpsub_bases_busy) {
			hpsub_base_t *base = list_entry(curr, hpsub_base_s, list);
			base->timer_warn = time_get(HPSUB_WMS);
		}
	}

	ecode = 0;
error:
	return ecode;
}

//pls always do value copy
hpsub_base_t *hpsub_add_base(const hp433_rpt_t *info)
{
	hpsub_base_t *base = base_insert(info->bid);
	sys_verify(base != NULL);
	base->info.word = info->word;
	base->timer_lost = time_get(HPSUB_BASE_LOST);
	if(!base->timer_tick) {
		//newly inserted
		print_base_with_cnds(base);
	}
error:
	return base;
}

int hpsub_add_card(hpsub_base_t *base, const hp433_rpt_card_t *info)
{
	buf_push(&base->cardq, info, sizeof(hp433_rpt_card_t));
	return 0;
}

#if CONFIG_HPRPT_TDMA == 1
int hpsub_get_base(hp433_cmd_base_t *base_list)
{
	int i = 0;
	struct list_head *curr;
	list_for_each(curr, &hpsub_bases_busy) {
		hpsub_base_t *base = list_entry(curr, hpsub_base_s, list);
		base_list[i].bid = base->bid;
		base_list[i].warn = base->timer_warn != 0;
		i ++;
	}

	return i;
}
#endif

//for cmd i/f
hpsub_base_t *hpsub_bases_search_not_empty(void)
{
	hpsub_base_t *result = NULL;
	struct list_head *curr;
	list_for_each(curr, &hpsub_bases_busy) {
		hpsub_base_t *base = list_entry(curr, hpsub_base_s, list);
		if(buf_size(&base->cardq) > 0) {
			result = base;
			break;
		}
	}
	return result;
}

int hpsub_pop_card(hpsub_base_t *base, hp433_rpt_card_t *card)
{
	int popped = buf_pop(&base->cardq, card, sizeof(hp433_rpt_card_t));
	return popped == sizeof(hp433_rpt_card_t) ? 0 : -1;
}

static void base_update(hpsub_base_t *base)
{
	if(base->timer_warn) {
		if(time_left(base->timer_warn) < 0) {
			base->timer_warn = 0;
		}
	}

	if(base->timer_lost) {
		if(time_left(base->timer_lost) < 0) {
			base->timer_lost = 0;
		}
	}
}

void __sys_tick(void)
{
	if(hpsub_tick_timer) {
		if(time_left(hpsub_tick_timer) < 0) {
			hpsub_tick_timer = time_get(HPBASE_TICK);
			int idx = 0;
			struct list_head *curr;
			list_for_each(curr, &hpsub_bases_busy) {
				hpsub_base_t *base = list_entry(curr, hpsub_base_s, list);
				base->timer_tick = time_get(1000 * idx / hpsub_bases_used);
				idx ++;
			}
		}
	}
}

static int bases_on_tick(void)
{
	struct list_head *curr;
	list_for_each(curr, &hpsub_bases_busy) {
		hpsub_base_t *base = list_entry(curr, hpsub_base_s, list);
		base_update(base);
	}

	//remove bases lost
	struct list_head *next;
	list_for_each_safe(curr, next, &hpsub_bases_busy) {
		hpsub_base_t *base = list_entry(curr, hpsub_base_s, list);
		if(base->timer_lost == 0) {
			print_base_with_cnds(base);
			hpsub_bases_catalog[base->info.bid] = CATALOG_NOT_EXIST;
			list_move(&base->list, &hpsub_bases_free);
			hpsub_bases_used -= 1;
			base->info.word = 0; //for cmd 'hpsub show'
		}
	}
	return HPBASE_TICK;
}

void hpsub_bases_init(void)
{
	hpsub_bases_used = 0;
	memset(hpsub_bases_catalog, CATALOG_NOT_EXIST, sizeof(hpsub_bases_catalog));
	INIT_LIST_HEAD(&hpsub_bases_free);
	INIT_LIST_HEAD(&hpsub_bases_busy);
	for(int i = 0; i < HPSUB_NBASE; i ++) {
		hpsub_base_t *base = &hpsub_bases[i];
		memset(base, 0x00, sizeof(hpsub_base_t));
		list_add_tail(&base->list, &hpsub_bases_free);
	}
	sys_alarm(HPBASE_TICK, bases_on_tick);
	hpsub_tick_timer = time_get(0);
}
