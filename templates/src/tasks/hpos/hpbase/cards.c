/**
 *  cards.c for base cards management
 *  miaofng@2021-09-04 separate from hpbase.c
 *
 */
#include "ulp/sys.h"
#include "hpbase.h"
#include "hp433.h"
#include <string.h>
#include "common/bitops.h"

#define CARD_QOS_MIN 0
#define CARD_QOS_MAX 32
#define CARD_LOST_MS 3000
#define CARD_UPDATE_MS 1000

static hpbase_card_t hpbase_cards[HPBASE_NCID]; //slot 0 is always reserved
uint8_t hpbase_cards_used;
//uint8_t hpbase_cards_active;

//for fast search purpose
#define CARD_NOT_EXIST 0xFF
static uint8_t hpbase_cards_catalog[HPBASE_NLOG]; //0->unused
struct list_head hpbase_cards_free;
struct list_head hpbase_cards_busy;

void hpbase_print_card(const hpbase_card_t *card)
{
	char *alarm_status = (card->info.alarm) ? "A" : "-";
	alarm_status = (card->info.motionless) ? "M" : alarm_status;
	alarm_status = (card->info.freefall) ? "F" : alarm_status;
	printf("<+0, {'tick':%08d, 'alarm':'%s' 'cid':'0x%04x', 'vbat':%02d00, 'come':%d, 'QOS':%02d}\n",
		(int) time_get(0),
		alarm_status,
		card->cid,
		card->info.vbat,
		card->info.rssi,
		card->qos
	);
}

void hpbase_print_card_with_cnds(const hpbase_card_t *card)
{
	sys_verify(!shell_is_paused(NULL));
	if(hpbase_debug.cid_y) {
		sys_verify(hpbase_debug.cid == card->cid);
	}
	hpbase_print_card(card);
error:
	return;
}

void hpbase_print_card_all(void)
{
	hpbase_card_t *card = NULL;
	struct list_head *i;
	list_for_each(i, &hpbase_cards_busy) {
		card = list_entry(i, hpbase_card_s, list);
		hpbase_print_card(card);
	}
}

//return NULL in case card not exist in cards
hpbase_card_t* hpbase_card_search(uint16_t cid)
{
	hpbase_card_t *card = NULL;
	if(HPOS_CID_IS_VALID(cid)) {
		uint8_t idx = hpbase_cards_catalog[cid];
		if(idx != CARD_NOT_EXIST) {
			card = &hpbase_cards[idx];
		}
	}
	return card;
}

//return NULL in case hpbase_cards is too full to insert a new one
hpbase_card_t* hpbase_card_insert(uint16_t cid)
{
	hpbase_card_t *card = NULL;
	if(HPOS_CID_IS_VALID(cid)) {
		uint8_t idx = hpbase_cards_catalog[cid];
		if(idx != CARD_NOT_EXIST) card = &hpbase_cards[idx];
		else { //card not exist, create a new one
			if(!list_empty(&hpbase_cards_free)) {
				card = list_first_entry(&hpbase_cards_free, hpbase_card_s, list);
				list_move(&card->list, &hpbase_cards_busy);
				hpbase_cards_used += 1;
				hpbase_cards_catalog[cid] = card - &hpbase_cards[0];
				card->cid = cid;
			}
		}
	}

	return card;
}

/*to calculate nr of ones inside x*/
static int QOS(uint16_t x)
{
	x = (x&0x5555) + ((x >> 1) & 0x5555);
	x = (x&0x3333) + ((x >> 2) & 0x3333);
	x = (x&0x0f0f) + ((x >> 4) & 0x0f0f);
	x = (x&0x00ff) + ((x >> 8) & 0x00ff);
	return x;
}

/*this routine will be called both by isr and main thread*/
static void hpbase_card_history_update(hpbase_card_t *card, int alive)
{
	int qos = card->qos;
	if(card->last_timer) {
		int ms_elapsed = - time_left(card->last_timer);
		int tick_delta = (ms_elapsed + (HPCARD_TMS >> 2)) / HPCARD_TMS;
		/*
		000mS -> 0.25 -> 0
		050mS -> 0.75 -> 0
		075mS -> 1.00 -> 1 <---
		100mS -> 1.25 -> 1
		150mS -> 1.75 -> 1
		175mS -> 2.00 -> 2 <---
		200mS -> 2.00 -> 2
		*/
		card->history = card->history << tick_delta;
		card->history_rssi <<= tick_delta;
		card->history_A <<= tick_delta;
		card->history_Q <<= tick_delta;
		card->history_D <<= tick_delta;
	}

	card->history |= alive ? 1 : 0;
	card->history_rssi |= alive ? card->info.rssi : 0;
	card->history_A |= alive ? card->info.alarm : 0;
	card->history_Q |= alive ? card->info.motionless : 0;
	card->history_D |= alive ? card->info.freefall : 0;

	card->qos = QOS(card->history);

	qos = QOS(card->history_rssi);
	card->active = qos > 2;

	qos = QOS(card->history_A);
	card->alarm_A = qos > 8;

	qos = QOS(card->history_Q);
	card->alarm_Q = qos > 8;

	qos = QOS(card->history_D);
	card->alarm_D = qos > 8;

	if(hpbase_debug.list_card)
		hpbase_print_card_with_cnds(card);

	card->last_timer = time_get(0);
	if(alive) card->lost_timer = time_get(CARD_LOST_MS);
}

static void hpbase_card_init(hpbase_card_t *card)
{
	/*pls do not init card->list!!!*/
	int bytes = (uint8_t *) &card->list - (uint8_t *) card;
	memset(card, 0x00, bytes);
}

//to remove the card from hpbase_cards_busy
static void hpbase_card_remove(hpbase_card_t *card)
{
	uint16_t cid = card->cid;
	uint8_t idx = hpbase_cards_catalog[cid];
	if(idx != CARD_NOT_EXIST) {
		hpbase_cards_catalog[cid] = CARD_NOT_EXIST;
		list_move(&card->list, &hpbase_cards_free);
		hpbase_cards_used -= 1;
		hpbase_card_init(card);
	}
}

void hpbase_card_add(const hpos_card_txmsg_t *msg)
{
	hpbase_card_t *card = hpbase_card_insert(msg->cid);
	if(card != NULL) {
		card->info.word = msg->word;
		hpbase_card_history_update(card, 1);
		if(msg->warn_y) card->warn_timer = 0;
		/*
		if(msg->motionless || msg->alarm || msg->freefall) {
			card->tick_timer = time_get(-1); //forced to report
		}
		*/
	}
}

static void card_update(hpbase_card_t *card)
{
	//warn card process
	if(card->warn_timer) {
		if(time_left(card->warn_timer) < 0) {
			card->warned = 0;
			card->warn_timer = 0;
		}
	}

	//lost card process
	if(card->last_timer) {
		hpbase_card_history_update(card, 0);
		//if(hpbase_check_print_allow(card)) hpbase_print_card_info(card);
	}

#if WITH_REPORT == 1
	//card report process
	if(card->qos >= hpbase_config.qos_min) {
		hp433_report(card);
	}
#endif
}

void hpbase_warn_card(int cid)
{
	hpbase_card_t *card = hpbase_card_insert(cid);
	if(card) {
		if(card->warn_timer) {
			if (time_left(card->warn_timer) > 0) {
				card->warned = 1;
			}
		}
		card->warn_timer = time_get(HPOS_WARN_MS);
		card->lost_timer = card->warn_timer;
		if(hpbase_debug.list_stat)
			hpbase_print_card_with_cnds(card);
	}
}

static int hpbase_cards_update(void)
{
	struct list_head *i, *backup;
	list_for_each_safe(i, backup, &hpbase_cards_busy) {
		hpbase_card_t *card = list_entry(i, hpbase_card_s, list);
		if(time_left(card->lost_timer) < 0) {
			hpbase_card_remove(card);
			continue;
		}

		card_update(card);
	}

	hpbase_mode_update();
	return CARD_UPDATE_MS;
}

int hpbase_cards_init(void)
{
	hpbase_cards_used = 0;
	//hpbase_cards_active = 0;
	INIT_LIST_HEAD(&hpbase_cards_free);
	INIT_LIST_HEAD(&hpbase_cards_busy);
	memset(hpbase_cards, 0x00, sizeof(hpbase_cards));
	memset(hpbase_cards_catalog, CARD_NOT_EXIST, sizeof(hpbase_cards_catalog));

	for(int i = 0; i < HPBASE_NCID; i ++) {
		hpbase_card_t *card = &hpbase_cards[i];
		INIT_LIST_HEAD(&card->list);
		list_add_tail(&card->list, &hpbase_cards_free);
		hpbase_card_init(card);
	}

	sys_alarm(CARD_UPDATE_MS, hpbase_cards_update);
	return 0;
}
