/**
 *  hp24g.c
 *  miaofng@2019-04-01 initial version
 *  miaofng@2020-10-08 separate from hpbase.c
 *  principal:
 *  1, card send_nak to public address every 0.1s
 *  2, card send_ack to public address every 1.0s
 *
 */

#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "hpbase.h"
#include "nrf.h"
#include <string.h>
#include "stack.h"
#include "hp24g.h"
#include "shell/shell.h"
#include "shell/cmd.h"
#include "bsp.h"
#include "common/circbuf.h"

#define RX_FIFO_SZ 16

static hpos_card_rxmsg_t hp24g_cmd;
static hpos_card_txmsg_t hp24g_rpt;
static hpos_card_txmsg_t hp24g_rfifo[RX_FIFO_SZ]; //for rxq use
static circbuf_t hp24g_rxq;

static void print_card_info(const hpos_card_txmsg_t *card)
{
	char *status = (card->alarm) ? "A" : " ";
	status = (card->motionless) ? "M" : status;
	status = (card->freefall) ? "F" : status;
	printf("%08dmS: %s cid=0x%04x, vbat=%02d00mV, rssi=%d\n",
		(int)time_get(0),
		status,
		card->cid,
		card->vbat,
		card->rssi
	);
}

static void print_card_with_cnds(const hpos_card_txmsg_t *card)
{
	sys_verify(!shell_is_paused(NULL));
	sys_verify(hpbase_debug.list_rpts);
	if(hpbase_debug.cid_y) {
		sys_verify(hpbase_debug.cid == card->cid);
	}
	print_card_info(card);
error:
	return;
}

int hp24g_recv(void)
{
	hpos_card_txmsg_t info;
	//BSP_LED_SYS_Y();
	while(buf_size(&hp24g_rxq) > 0) {
		__disable_irq();
		int popped = buf_pop(&hp24g_rxq, &info, sizeof(info));
		__enable_irq();

		//print newly received card message?
		print_card_with_cnds(&info);

		sys_verify(popped == sizeof(info));
		sys_verify(HPOS_CID_IS_VALID(info.cid));
		sys_verify((info.vbat >= 20) && (info.vbat <= 45)); //max 45*100mV
		hpbase_card_add(&info);
	}

error:
	//BSP_LED_SYS_N();
	return 0;
}

void nrf_isr_on_rx_dr(void)
{
	while(1) {
		int bytes = nrf_poll(NULL);
		if(bytes != sizeof(hp24g_rpt)) {
			//abnormal ...
			if(bytes != 0) nrf_flush(NRF_FIFO_RX);
			break;
		}

		int rssi = nrf_recv(&hp24g_rpt, bytes);
		hp24g_rpt.rssi = rssi;
		if(!hp24g_rpt.txmsg) {
			//other base's response, ignore it
			continue;
		}

		if(hp24g_rpt.query) {
			int warn_card = 0;
			hpbase_card_t *card = hpbase_card_search(hp24g_rpt.cid);
			if(card != NULL) {
				warn_card = card->warned;//card->warn_timer ? 1 : 0;
			}

			hp24g_cmd.cid = card->cid;
			hp24g_cmd.warn_card = warn_card;
			hp24g_cmd.warn_base = hpbase_is_warned();
			hp24g_cmd.dbm += 1;
			nrf_flush(NRF_FIFO_TX);
			nrf_aa_write(NRF_PIPE_RX0, &hp24g_cmd, sizeof(hp24g_cmd));
		}

		//push to rxfifo for later process
		buf_push(&hp24g_rxq, &hp24g_rpt, sizeof(hp24g_rpt));
	}

	sys_alarm(0, hp24g_recv);
}

void hp24g_on_halt_enter(void)
{
	nrf_mode(NRF_MODE_IDL);
	nrf_bus_halt();
}

void hp24g_on_halt_exit(void)
{
	nrf_bus_init();
	nrf_flush(NRF_FIFO_BOTH);
	nrf_mode(NRF_MODE_PRX);
}

int hp24g_init(void)
{
	hp24g_rxq.data = (char *) hp24g_rfifo;
	hp24g_rxq.totalsize = sizeof(hp24g_rfifo);
	buf_init(&hp24g_rxq, 0);

	nrf_init(8, NRF_ARD_4000uS); //do not resend
	nrf_config(NRF_CH(hpbase_config.mhz), NRF_DBM(hpbase_config.dbm), NRF_KPS(hpbase_config.kps));
	nrf_config_addr(NRF_PIPE_TX0, HPOS_24G_ADDR, HPOS_24G_ALEN);
	nrf_config_addr(NRF_PIPE_RX0, HPOS_24G_ADDR, HPOS_24G_ALEN);
	nrf_mode(NRF_MODE_PRX);
	return 0;
}
