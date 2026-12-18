/**
 *  hpcard.c
 *  miaofng@2019-01-19 initial version
 *  power consumption:
 *  mcu: 192uA*16Mhz=3.072mA@normal, 1uA@active-halt-with-rtc
 *  nrf: tx_11.3mA@0dbm, rx_13.5mA@2Mbps, 26uA@standby-I, 0.9uA@power-down
 *  led: 157uA@LED_R, 68uA@LED_G
 *
 *  measured:
 *  ldo     rtc     mcu     nrf     hall    samp/adc
 *  y       -       y       -       -       -
 *  y       -       H       -       -       -           290uA(+SWIM +DBG)
 *  y       -       H       -       -       -           1.79uA/2.2uA(+SWIM)
 *
 *  principal:
 *  halt: with RTC/LIS3/SWITCH/WAKEUP(Wireless Charge)/IRQ_HALL(/NFC) active ==> 3.2uA(24.5uA@+NRF)
 *
 *  test result:
 *  1, full run  - IBAT_AVG = 3.82?mA
 *  2, full halt - IBAT_AVG = 0.060mA
 *
 *  miaofng@2020-09-18 tested with Keysight 34461A(NPLC=100)
 *  ibat = 0.062mA @ without nrf_send@tms=50mS & nrf_poll
 *  ibat = 0.077mA @ with nrf_send @tms=50mS
 *  ibat = 0.122mA @ with nrf_send@tms=50mS + nrf_poll@qms = 1000mS(no hpbase)
 *
 *  ibat = 0.056mA @ with nrf_send @tms=100mS
 *  ibat = 0.077mA @ with nrf_send @tms=50mS
 *  ibat = 0.145mA @ with nrf_send @tms=20mS
 *  ibat = 0.234mA @ with nrf_send @tms=10mS
 *
 */

#include "ulp/sys.h"
#include "hpcard.h"
#include "bsp.h"
#include "nrf.h"
#include "common/byteorder.h"
#include "ulp/rtc.h"
#include <stdlib.h>
#include "ulp/led.h"

#define CONFIG_SEND_RAND 1
#if CONFIG_SEND_RAND == 1
#define hpcard_wake_ms_get() (hpcard_config.tms + (rand() % 20))
#else
#define hpcard_wake_ms_get() (hpcard_config.tms)
#endif

//configuration inside NFC chip
hpcard_status_t hpcard_status;
hpcard_config_t hpcard_config;

//enable hpcard low power mode
#define hpcard_lowpower 1
static int hpcard_wake_ms; //time to wakeup

//nrf
#pragma data_alignment=4
static hpos_card_txmsg_t hpcard_txmsg;
#pragma data_alignment=4
static hpos_card_rxmsg_t hpcard_rxmsg;
static time_t hpcard_send_timer;
static time_t hpcard_poll_timer;

static char hpcard_aa_is_ready;
static time_t hpcard_baselost_timer;
static char hpcard_charger_exist = 0;

void nrf_isr_on_rx_dr(void)
{
	hpcard_aa_is_ready = 1;
}

static void hpcard_init(void)
{
	bsp_init();
	rtc_init();

#if CONFIG_SEND_RAND == 1
	srand(hpcard_config.cid);
#endif
	hpcard_poll_timer = 0;
	hpcard_send_timer = 0;
	hpcard_baselost_timer = time_get(hpcard_config.baselost_s * 1000);

	//fill txmsg, bsp_init() must be called hpcard_txmsg init
	uint16_t cid = hpcard_config.cid;
	hpcard_txmsg.cid = host_is_big_endian() ? swab16(cid) : cid;
	hpcard_txmsg.vbat = hpcard_status.vbat;
	hpcard_txmsg.alarm = 0;
	//hpcard_txmsg.warn_y = 0;
	hpcard_txmsg.query = 0;

	//init finish
	bsp_nfc_status_update();
}

static void hpcard_update(void)
{
	bsp_update();

	//note: spi bus is shared by MEMS&NRF24, so bus re-init is needed
	nrf_bus_init();

	if(hpcard_aa_is_ready) {
		hpcard_baselost_timer = time_get(hpcard_config.baselost_s * 1000);
		hpcard_aa_is_ready = 0;
		char bytes = nrf_poll(NULL);
		if(bytes > 0) {
			nrf_recv(&hpcard_rxmsg, bytes);
			uint16_t cid =  hpcard_rxmsg.cid;
			cid = host_is_big_endian() ? swab16(cid) : cid;
			if(cid == hpcard_config.cid) {
				debug_printf("dbm = %03d, warn=%d,%d,%d\n",
					hpcard_rxmsg.dbm,
					hpcard_rxmsg.warn_card,
					hpcard_rxmsg.warn_base,
					hpcard_rxmsg.warn_all
				);

				if(hpcard_rxmsg.warn_card || hpcard_rxmsg.warn_base || hpcard_rxmsg.warn_all) {
					if(!hpcard_rxmsg.txmsg) bsp_warn();
				}
			}
		}
	}
	else {
		if(hpcard_baselost_timer) {
			if(time_left(hpcard_baselost_timer) <= 1) {
				hpcard_baselost_timer = 0;
			}
		}

		if(hpcard_baselost_timer == 0) {
			if(bsp_motionless_get()) {
				/*no motion and base is lost?
				2.4g send could be ignored*/
				return;
			}
		}
	}

	//note: must compare with 1 to in void of RTC sync issue!
	if(time_left(hpcard_send_timer) <= 1) {
		hpcard_send_timer = time_get(hpcard_wake_ms);
		if(time_left(hpcard_poll_timer) <= 1) {
			hpcard_poll_timer = time_get(hpcard_config.qms);
			hpcard_txmsg.vbat = hpcard_status.vbat;
			hpcard_txmsg.motionless = bsp_motionless_get();
			hpcard_txmsg.alarm = bsp_alarm_get();
			hpcard_txmsg.freefall = bsp_freefall_get();
			hpcard_txmsg.warn_y = bsp_warn_get();
			hpcard_txmsg.query = 1;
			hpcard_txmsg.txmsg = 1;

			bsp_led(BSP_LED_SRC_NRF, 1);
			nrf_flush(NRF_FIFO_BOTH);
			nrf_dbm_t dbm = NRF_DBM(hpcard_config.dbm);
			if(hpcard_config.option & NFC_OPT_EPWR) {
				dbm = hpcard_txmsg.freefall ? NRF_DBM_MAX : dbm;
				dbm = hpcard_txmsg.alarm ? NRF_DBM_MAX : dbm;
				dbm = hpcard_txmsg.motionless ? NRF_DBM_MAX : dbm;
			}
			nrf_config_power(dbm);
			nrf_send(&hpcard_txmsg, sizeof(hpcard_txmsg));
			//bsp_led(BSP_LED_SRC_NRF | BSP_LED_SRC_KEY, 0);
			bsp_led(BSP_LED_SRC_NRF, 0);
		}
		else {
			//bsp_led(BSP_LED_SRC_NRF, 1);
			if(hpcard_txmsg.query) { //last txmsg is hpbase status query
				hpcard_txmsg.query = 0;
				nrf_flush(NRF_FIFO_BOTH);
				nrf_send_nak(&hpcard_txmsg, sizeof(hpcard_txmsg));
			}
			else {
				//note: do not flush txfifo before this line!!!
				nrf_send_last_frame();
			}
			//bsp_led(BSP_LED_SRC_NRF, 0);
		}
	}
}

static void hpcard_halt(void)
{
	//gpio_init();
	nrf_bus_halt();
	int halt_is_rejected = bsp_on_halt_enter();
	int wake_ms = hpcard_wake_ms;

	char charger_exist = bsp_charger_exist();
	if(charger_exist) {
		halt_is_rejected = 1;
	}
	else {
		if(hpcard_charger_exist) {
			//last time charger exist? reset
			WWDG->CR |= 0x80;
			WWDG->CR &= ~0x40;
		}

#if 0
		//voltage is low?
		if(hpcard_vbat_is_out()) {
			wake_ms = 0;
			bsp_led(BSP_LED_SRC_ALL, 0);
		}
#endif

		//card is not registered?
		if((hpcard_config.cid == 0) || (hpcard_config.cid > 8191)) {
			wake_ms = 0;
			bsp_led(BSP_LED_SRC_ALL, 0);
		}
	}

	if(!halt_is_rejected) sys_halt(wake_ms);
	hpcard_charger_exist = charger_exist;
	bsp_on_halt_exit();
	if((wake_ms == 0) && (!halt_is_rejected)) {
		//reset
		WWDG->CR |= 0x80;
		WWDG->CR &= ~0x40;
	}
}

void main(void)
{
	sys_init();
	hpcard_init();
	enableInterrupts();
	while(1) {
		hpcard_wake_ms = hpcard_wake_ms_get();
		hpcard_update();
		if(hpcard_lowpower) hpcard_halt();
		else sys_update();
	}
}
