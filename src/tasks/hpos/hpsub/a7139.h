/*
*	miaofng@2010 initial version
*/
#ifndef __A7139_H_
#define __A7139_H_

#include "ulp/config.h"
#include <stdint.h>

typedef enum { //@symbol_rate_t
	A7139_KPS_200 = 200, //not works
	A7139_KPS_066 = 66, //IF CAL FAIL :(

	A7139_KPS_102 = 102, //100kbps, Fdev=100KHZ, IFBW=250KHZ
	A7139_KPS_101 = 101, //100kbps, Fdev= 62KHZ, IFBW=150KHZ
	A7139_KPS_100 = 100, //100kbps, FDEV= 37KHZ, IFBW=100KHZ

	A7139_KPS_050 = 50,  // 50kbps, FDEV= 37KHZ, IFBW=100KHZ
	A7139_KPS_033 = 33,
	A7139_KPS_025 = 25,
	A7139_KPS_020 = 20,
	A7139_KPS_010 = 10,
	A7139_KPS_005 = 5,

	A7139_KPS_002 = 2,
	A7139_KPS_CARRIER_ONLY = 0,
} a7139_kps_t;

static inline a7139_kps_t A7139_KPS(uint16_t kps) {
	a7139_kps_t kps_option = (a7139_kps_t)(kps);
	kps_option = (kps <   2) ? A7139_KPS_002 : kps_option;
	kps_option = (kps > 101) ? A7139_KPS_102 : kps_option;
	return kps_option;
}

#if 0
typedef enum { //@symbol_power_t
	A7139_DBM_MAX = 0x035f,
	A7139_DBM_P15 = 0x0326,
	A7139_DBM_P10 = 0x030C,
	A7139_DBM_P05 = 0x0303,
	A7139_DBM_000 = 0x0302,
} a7139_dbm_t;

static inline a7139_dbm_t A7139_DBM(int16_t dbm) {
	a7139_dbm_t dbm_option = A7139_DBM_000;
	dbm_option = (dbm >=  5) ? A7139_DBM_P05 : dbm_option;
	dbm_option = (dbm >= 10) ? A7139_DBM_P10 : dbm_option;
	dbm_option = (dbm >= 15) ? A7139_DBM_P15 : dbm_option;
	dbm_option = (dbm >= 20) ? A7139_DBM_MAX : dbm_option;
	return dbm_option;
}
#else
typedef enum { //@symbol_power_t
	A7139_DBM_6 = 0x032e,
	A7139_DBM_5 = 0x032d,
	A7139_DBM_4 = 0x032c,
	A7139_DBM_3 = 0x032b,
	A7139_DBM_2 = 0x032a,
	A7139_DBM_1 = 0x0329, //PAC=1,TDC=1 | GAIN
	A7139_DBM_0 = 0x0300,

	A7139_DBM_MIN = A7139_DBM_0,
	A7139_DBM_MAX = A7139_DBM_6,
} a7139_dbm_t;

static inline a7139_dbm_t A7139_DBM(int16_t dbm) {
	a7139_dbm_t dbm_option = A7139_DBM_MIN;
	dbm_option = (dbm >=  1) ? A7139_DBM_1 : dbm_option;
	dbm_option = (dbm >=  2) ? A7139_DBM_2 : dbm_option;
	dbm_option = (dbm >=  3) ? A7139_DBM_3 : dbm_option;
	dbm_option = (dbm >=  4) ? A7139_DBM_4 : dbm_option;
	dbm_option = (dbm >=  5) ? A7139_DBM_5 : dbm_option;
	dbm_option = (dbm >=  6) ? A7139_DBM_6 : dbm_option;
	return dbm_option;
}
#endif

/* #define NRF_TIMEOUT_MS  5  //to avoid deadwait
#define NRF_Tpd2stby    5   //unit: mS, nrf from power down to standby mode
#define NRF_Tstby2a     130 //unit: uS, nrf standby mode to active tx/rx mode
#define NRF_Thce        20  //unit: uS, nrf Minimum CE high = 10uS */

typedef enum {
	A7139_MODE_PRX, //13mA
	A7139_MODE_PTX,
	A7139_MODE_IDL, //Standby-I, ce = 0, 26uA

	/*In power down mode nRF24L01+ is disabled using minimal current consumption. All register values available
are maintained and the SPI is kept active, enabling change of configuration and the uploading/downloading
of data registers. For start up times see Table 16. on page 24. Power down mode is entered by
setting the PWR_UP bit in the CONFIG register low.
	*/
	A7139_MODE_OFF, //power down, 900nA
	A7139_MODE_INVALID,
} a7139_mode_t;

//spi & gpio init/deinit
void a7139_bus_init(void);
void a7139_bus_halt(void);

//nrf reg init, arc=0..15
void a7139_init(void);

void a7139_config_power(a7139_dbm_t dbm);
void a7139_config_freq(float mhz, a7139_kps_t kbps);
void a7139_config_addr(uint32_t addr);
void a7139_config_mode(a7139_mode_t mode);

//void nrf_mode(nrf_mode_t mode);
#define A7139_FIFO_TX 0x01
#define A7139_FIFO_RX 0x02
#define A7139_FIFO_BOTH 0x03
void a7139_flush(char fifo_mask);

void a7139_send(const void *data, int bytes);
void a7139_wait_until_last_frame_sent(void);
int a7139_recv(void *data, int szbuf); //return bytes
int a7139_poll(void/*char *rssi*/); //return npkts available

extern void a7139_isr_on_tx_ds(void);
extern void a7139_isr_on_rx_dr(void);

#endif /*__A7139_H_*/

