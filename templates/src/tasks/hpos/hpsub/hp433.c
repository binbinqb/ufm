/**
 *  miaofng@2020-10-04 initial version
	to do 433 protocol related affairs
 *  miaofng@2022-01-25 modify to rand report algo
 */

#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "a7139.h"
#include <string.h>
#include "hpsub.h"
#include "hp433.h"
#include <stdlib.h>
#include "intrinsics.h"
#include "common/crc8.h"

#define SEND_TIMEOUT_MS 150

enum {
	HP433_STATE_IDLE,
	HP433_STATE_TX,
	HP433_STATE_RX,
};

static int hp433_state;
static int hp433_rx_full; //to avoid rx overrun error

static uint8_t hp433_rxdat[64];
static uint8_t hp433_txdat[64];
static hp433_cmd_t *hp433_cmd1, *hp433_cmd2;
static hp433_rpt_t *hp433_rpt1, *hp433_rpt2;
static hp433_rpt_info_t *hp433_rpt_info;
static hp433_rpt_card_t *hp433_rpt_cards;
static hp433_cmd_card_t *hp433_cmd_cards;
static int hp433_cmd_cards_total;

static void print_base_with_cnds(const hp433_rpt_t *base, const hp433_rpt_info_t *info)
{
	sys_verify(!shell_is_paused(NULL));
	sys_verify(hpsub_debug.list_base);
	if(hpsub_debug.bid_y)
		sys_verify(hpsub_debug.bid == base->bid);

	printf("<+0, {'tick':%08d, 'bid':'0x%04x', 'vbat':%d00, 'used':%d, 'warn':%d, 'stop':%d, 'ncid':%d, 'ver':%08x}\n",
		(int)time_get(0),
		base->bid,
		base->vbat,
		base->used,
		base->warn,
		base->stop,
		base->ncid,
		info->version
	);

error:
	return;
}

static void print_card_with_cnds(const hp433_rpt_card_t *card, uint16_t bid)
{
	sys_verify(!shell_is_paused(NULL));
	sys_verify(hpsub_debug.list_card);
	if(hpsub_debug.bid_y)
		sys_verify(hpsub_debug.bid == bid);
	if(hpsub_debug.cid_y)
		sys_verify(hpsub_debug.cid == card->cid);

	{
		char *alarm_status = (card->alarm) ? "A" : "-";
		alarm_status = (card->motionless) ? "M" : alarm_status;
		alarm_status = (card->freefall) ? "F" : alarm_status;
		printf("<+0, {'tick':%08d, 'bid':'0x%04X', 'cid':'0x%04X', 'alarm':'%s', 'vbat':%02d00, 'active':%d, 'qos': %d}\n",
			(int)time_get(0),
			bid,
			card->cid,
			alarm_status,
			card->vbat,
			card->rssi,
			card->qosl + (card->qosh << 3)
		);
	}

error:
	return;
}

void hpsub_warn_card_empty_all(void)
{
	hp433_cmd_cards_total = 0;
}

int hpsub_warn_card(uint16_t cid)
{
	int ecode = -1;
	sys_verify(hp433_cmd_cards_total <= 16);
	hp433_cmd_cards[hp433_cmd_cards_total].cid = cid;
	//hp433_cmd_cards[hp433_cmd_cards_total].crc = 0;//???
	hp433_cmd_cards_total ++;

	ecode = 0;
error:
	return ecode;
}

static int hp433_on_send_over(void)
{
	if(hp433_state != HP433_STATE_RX) {
		__disable_interrupt();
		a7139_config_mode(A7139_MODE_IDL);
		a7139_config_addr(HPOS_433_ARPT(hpsub_config.sid));
		a7139_config_mode(A7139_MODE_PRX);
		hp433_state = HP433_STATE_RX;
		__enable_interrupt();
	}
	return 0;
}

static int hp433_send(hpsub_base_t *base)
{
	//fill cmd1 & base_list
	hp433_cmd1->stop = hpsub_stop;
	hp433_cmd1->warn = (base->timer_warn != 0);
	hp433_cmd1->ncid = 0;

	//send
	int total_bytes = (sizeof(hp433_cmd_t) << 1);
	if(hp433_rpt1->head) {
		hp433_cmd1->ncid = hp433_cmd_cards_total;
		total_bytes += hp433_cmd_cards_total * sizeof(hp433_cmd_card_t);
	}

	//fill cmd2
	hp433_cmd2->word = hp433_cmd1->word;
	__disable_interrupt();
	a7139_config_mode(A7139_MODE_IDL);
	a7139_config_addr(HPOS_433_ACMD(base->bid));
	a7139_config_mode(A7139_MODE_PTX);
	a7139_send(hp433_txdat, total_bytes);
	hp433_state = HP433_STATE_TX;
	__enable_interrupt();
	//a7139_wait_until_last_frame_sent();

	sys_alarm(SEND_TIMEOUT_MS, hp433_on_send_over);
	return 0;
}

static int hp433_recv(void)
{
	hpsub_base_t *base = NULL;
	uint8_t *crc_cards;
	led_on(LED_SYS);
	sys_verify(HPOS_BID_IS_VALID(hp433_rpt1->bid));
	sys_verify((hp433_rpt1->vbat <= 40) && (hp433_rpt1->vbat >= 15)); //normal 33*100mV
	print_base_with_cnds(hp433_rpt1, hp433_rpt_info);
	base = hpsub_add_base(hp433_rpt1);
	base->version = hp433_rpt_info->version;
	sys_verify(base != NULL);
	hp433_send(base);

	//add card reports
	sys_verify(hp433_rpt1->ncid > 0);
	crc_cards = (uint8_t *) &hp433_rpt_cards[hp433_rpt1->ncid];
	for(int i = 0; i < hp433_rpt1->ncid; i ++) {
		if(crc_cards[i] == crc8_u32(hp433_rpt_cards[i].word)) {
			hpsub_add_card(base, &hp433_rpt_cards[i]);
			print_card_with_cnds(&hp433_rpt_cards[i], base->info.bid);
		}
	}

error:
	led_off(LED_SYS);
	__disable_interrupt();
	hp433_rx_full = 0;
	__enable_interrupt();
	return 0;
}

void a7139_isr_on_tx_ds(void) {
	sys_alarm(0, hp433_on_send_over);
}

void a7139_isr_on_rx_dr(void)
{
	uint8_t *rxbuf = hp433_rx_full ? NULL : hp433_rxdat;
	int bytes = a7139_recv(rxbuf, sizeof(hp433_rxdat));
	sys_verify(rxbuf != NULL); //sub is busy, drop it
	sys_verify(hp433_rpt1->word == ~hp433_rpt2->word);
	{
		int bytes_expect = (sizeof(hp433_rpt_t) << 1) + sizeof(hp433_rpt_info_t);
		bytes_expect += hp433_rpt1->ncid * sizeof(hp433_rpt_card_t);
		bytes_expect += hp433_rpt1->ncid; //crc8 bytes
		sys_verify(bytes == bytes_expect);
	}

	hp433_rx_full = 1;
	sys_alarm(0, hp433_recv);

error:
	a7139_config_mode(A7139_MODE_PRX);
}

void hp433_init(void)
{
	//tx
	hp433_cmd1 = (hp433_cmd_t *) hp433_txdat;
	hp433_cmd2 = hp433_cmd1 + 1;
	hp433_cmd_cards = (hp433_cmd_card_t *)(hp433_cmd2 + 1);
	hp433_cmd_cards_total = 0;

	//rx
	hp433_rpt1 = (hp433_rpt_t *) hp433_rxdat;
	hp433_rpt2 = hp433_rpt1 + 1;
	hp433_rpt_info  = (hp433_rpt_info_t *)(hp433_rpt2 + 1);
	hp433_rpt_cards = (hp433_rpt_card_t *)(hp433_rpt_info + 1);

	hp433_state = HP433_STATE_IDLE;
	hp433_rx_full = 0;

	a7139_init();
	a7139_config_freq(HPOS_433_FREQ(hpsub_config.sid), A7139_KPS(hpsub_config.kbps));
	a7139_config_power(A7139_DBM(hpsub_config.pdbm));
	//a7139_config_addr(HPOS_433_ARPT(hpsub_config.sid));
	//a7139_config_mode(A7139_MODE_PRX);

	//send after ms-delay
	sys_alarm(0, hp433_on_send_over);
}
