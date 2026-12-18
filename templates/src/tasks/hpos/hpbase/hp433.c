/**
 *  miaofng@2020-10-04 initial version
	to do 433 protocol related affairs
 *
 *  tasks to do:
 *  1, warn card rx needs error proof
 *
 */

#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "a7139.h"
#include <string.h>
#include "hpbase.h"
#include "hp433.h"
#include <stdlib.h>
#include "bsp.h"
#include "common/circbuf.h"
#include "version.h"
#include "intrinsics.h"
#include "common/crc8.h"

#define WITH_SYS_TICK 0
#define WITH_HW_TIMER 0
#define WITH_SW_TIMER 1

#define RAND_MS ((rand() & 0x7F))
#define SEND_MS 100
#define RECV_MS 150
#define RETRY_MAX 3

typedef enum {
	HP433_STATE_IDLE,
	HP433_STATE_SEND, //sending ...
	HP433_STATE_SEND_OVER, //TX_DS
	HP433_STATE_RECV, //recving ...
	HP433_STATE_RECV_OVER, //RX_DR
} hp433_state_t;

static uint8_t hp433_rxdat[64];
static uint8_t hp433_txdat[64];
static hp433_cmd_t *hp433_cmd1, *hp433_cmd2;
static hp433_rpt_t *hp433_rpt1, *hp433_rpt2;
static hp433_rpt_info_t *hp433_rpt_info;
static hp433_rpt_card_t *hp433_rpt_cards;
static hp433_cmd_card_t *hp433_cmd_cards;

static hp433_state_t hp433_state; //state machine
static int hp433_send_retry;
static hp433_rpt_card_t hp433_rptq_data[HPBASE_NCID];
static circbuf_t hp433_rptq;

static int hp433_send(void);
static int hp433_recv(void);

static int hp433_on_send_over(void);
static int hp433_on_recv_over(void);
static int hp433_on_tick_over(void); //all transfer finished

#if WITH_HW_TIMER == 1
static void lptim_init(void);
static void lptim_set(int ms);
#endif

#if WITH_SYS_TICK == 1
static time_t hp433_timer_send;
#endif

int hp433_report(hpbase_card_t *card)
{
	hp433_rpt_card_t rpt;
	rpt.word = card->info.word;
	rpt.rssi = card->active;
	rpt.qosl = card->qos;
	rpt.qosh = card->qos >> 3;

	//alarm process
	rpt.alarm      =  card->alarm_A;
	rpt._alarm     = !card->alarm_A;
	rpt.freefall   =  card->alarm_D;
	rpt._freefall  = !card->alarm_D;
	rpt.motionless =  card->alarm_Q;

	buf_push(&hp433_rptq, &rpt, sizeof(hp433_rpt_card_t));
	return 0;
}

static int hp433_on_lost(void)
{
	hpbase_lost = 1;
	BSP_LED_ERR_Y();
	return 0;
}

static int hp433_recv(void)
{
	//parse the data received
	if(hpbase_debug.list_echo) {
		if(!shell_is_paused(NULL)) {
			printf("<+0, {'tick':%08u, 'warn':%d, 'stop':%d, 'ncid':%d}\n",
				(int)time_get(0),
				hp433_cmd1->warn,
				hp433_cmd1->stop,
				hp433_cmd1->ncid
			);
		}
	}

	hpbase_stop = hp433_cmd1->stop;
	if(hp433_cmd1->warn) hpbase_warn_base(HPBASE_WMS);

	//handle warn cards
	for(int i = 0; i < hp433_cmd1->ncid; i ++) {
		hpbase_warn_card(hp433_cmd_cards[i].cid);
	}

	BSP_LED_ERR_N();
	hpbase_lost = 0;
	sys_alarm(HPBASE_LOST, hp433_on_lost);
	return 0;
}

int hp433_on_tick_over(void)
{
	__disable_interrupt();
	a7139_config_mode(A7139_MODE_IDL);
	hp433_state = HP433_STATE_IDLE;
	__enable_interrupt();
	return 0;
}

int hp433_on_recv_over(void)
{
	sys_verify(hp433_state == HP433_STATE_RECV_OVER);
	hp433_recv();
	hp433_rpt1->head = 0;
	if(buf_size(&hp433_rptq) > 0) {
		hp433_send_retry = 0;
		sys_alarm(RAND_MS, hp433_send);
	}
	else hp433_on_tick_over();
	return 0;

error:
	//RX_DR not get
	hp433_send_retry += 1;
	if(hp433_send_retry >= RETRY_MAX) hp433_on_tick_over();
	else sys_alarm(RAND_MS, hp433_send);
	return 0;
}

void a7139_isr_on_rx_dr(void)
{
	int bytes = a7139_recv(hp433_rxdat, sizeof(hp433_rxdat));
	if(hp433_cmd1->ncid) sys_verify(bytes == (sizeof(hp433_cmd_t) << 1) + hp433_cmd1->ncid * sizeof(hp433_cmd_card_t));
	else sys_verify(bytes == (sizeof(hp433_cmd_t) << 1));
	sys_verify(hp433_cmd1->word == hp433_cmd2->word);
	hp433_state = HP433_STATE_RECV_OVER;

error:
	/*note: must call with sys_alarm!!!
	to avoid recv_over() be called when timeout occurs*/
	sys_alarm(0, hp433_on_recv_over);
}

static int hp433_on_send_over(void)
{
	sys_verify(hp433_state == HP433_STATE_SEND_OVER);
	//switch to rx
	__disable_interrupt();
	a7139_config_mode(A7139_MODE_IDL);
	a7139_config_addr(HPOS_433_ACMD(hpbase_config.bid));
	a7139_config_mode(A7139_MODE_PRX);
	hp433_state = HP433_STATE_RECV;
	__enable_interrupt();
	sys_alarm(RECV_MS, hp433_on_recv_over);
	return 0;

error:
	//TX_DS not get
	hp433_send_retry += 1;
	if(hp433_send_retry >= RETRY_MAX) hp433_on_tick_over();
	else sys_alarm(RAND_MS, hp433_send);
	return 0;
}

void a7139_isr_on_tx_ds(void)
{
	hp433_state = HP433_STATE_SEND_OVER;
	/*note: must call with sys_alarm!!!
	to avoid send_over() be called when timeout occurs*/
	sys_alarm(0, hp433_on_send_over);
}

static int hp433_send(void)
{
	if(hp433_send_retry == 0) {
		hp433_rpt1->bid = hpbase_config.bid;
		hp433_rpt1->vbat = bsp_vbat_get() / 100;
		hp433_rpt1->used = hpbase_cards_used;
		hp433_rpt1->ncid = 0;
		hp433_rpt1->warn = hpbase_is_warned();
		hp433_rpt1->stop = 0; //???

		//add card rpts
		#define RPT_CARDS_MAX 8
		if(buf_size(&hp433_rptq) > 0) {
			int popped = buf_pop(
				&hp433_rptq,
				hp433_rpt_cards,
				sizeof(hp433_rpt_card_t) * RPT_CARDS_MAX
			);

			hp433_rpt1->ncid = popped >> 2; //each card tooks 4 bytes
		}

		hp433_rpt2->word = ~hp433_rpt1->word;
	}

	if(hpbase_debug.list_send) {
		if(!shell_is_paused(NULL)) {
			printf("<+0, {'tick':%08d, 'bid':'0x%04x', 'vbat':%d00, 'used':%d, 'warn':%d, 'stop':%d, 'ncid':%d, 'retry':%d}\n",
				(int)time_get(0),
				hp433_rpt1->bid,
				hp433_rpt1->vbat,
				hp433_rpt1->used,
				hp433_rpt1->warn,
				hp433_rpt1->stop,
				hp433_rpt1->ncid,
				hp433_send_retry
			);
		}
	}

	__disable_interrupt();
	a7139_config_mode(A7139_MODE_IDL);
	a7139_config_addr(HPOS_433_ARPT(hpbase_config.sid));
	a7139_config_mode(A7139_MODE_PTX);
	/*at most 4*2 + 4 + 4*8 + 8(crc) = 52bytes*/
	int bytes = (sizeof(hp433_rpt_t) << 1) + sizeof(hp433_rpt_info_t) + sizeof(hp433_rpt_card_t) * hp433_rpt1->ncid;
	for(int i = 0; i < hp433_rpt1->ncid; i ++) {
		hp433_txdat[bytes + i] = crc8_u32(hp433_rpt_cards[i].word);
	}

	a7139_send(hp433_txdat, bytes + hp433_rpt1->ncid);
	hp433_state = HP433_STATE_SEND;
	__enable_interrupt();

	sys_alarm(SEND_MS, hp433_on_send_over);
	return 0;
}

void hp433_on_halt_enter(void)
{
	a7139_config_mode(A7139_MODE_IDL);
	a7139_bus_halt();
}

void hp433_on_halt_exit(void)
{
	a7139_bus_init();
	a7139_flush(A7139_FIFO_BOTH);
}

static int hp433_on_tick(void)
{
	if(hp433_state == HP433_STATE_IDLE) {
		hp433_rpt1->head = 1;
		hp433_send_retry = 0;
		sys_alarm(0, hp433_send);
	}
	return HPBASE_TICK + (rand() & 0x1FF) - 0x100; //500-1500
}

int hp433_init(void)
{
	srand(hpbase_config.bid);
	hp433_rpt1 = (hp433_rpt_t *) hp433_txdat;
	hp433_rpt2 = hp433_rpt1 + 1;
	hp433_rpt_info  = (hp433_rpt_info_t *)(hp433_rpt2 + 1);
	hp433_rpt_cards = (hp433_rpt_card_t *)(hp433_rpt_info + 1);

	hp433_cmd1 = (hp433_cmd_t *) hp433_rxdat;
	hp433_cmd2 = hp433_cmd1 + 1;
	hp433_cmd_cards = (hp433_cmd_card_t *)(hp433_cmd2 + 1);

	hp433_rptq.data = (char*) hp433_rptq_data;
	hp433_rptq.totalsize = sizeof(hp433_rptq_data);
	buf_init(&hp433_rptq, 0);

	//fill hp433_rpt_info
	hp433_rpt_info->version = CONFIG_VERSION_INT;

	a7139_init();
	a7139_config_freq(HPOS_433_FREQ(hpbase_config.sid), A7139_KPS(hpbase_config.kps_433));
	a7139_config_power(A7139_DBM(hpbase_config.dbm_433));

#if WITH_SW_TIMER == 1
	sys_alarm(HPBASE_TICK, hp433_on_tick);
#endif
	sys_alarm(HPBASE_LOST, hp433_on_lost);
	return 0;
}
