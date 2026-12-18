/*
*	miaofng@2010 initial version
*/
#ifndef __NRF_H_
#define __NRF_H_

#include "ulp/sys.h"
#ifdef CONFIG_CPU_STM8L
#include "ulp/sys.h"
#else
#include <stdint.h>
#endif

#define NRF_IS_SI24R1 1

enum {
	NRF_ARD_0250uS = 0,
	NRF_ARD_0500uS,
	NRF_ARD_0750uS,
	NRF_ARD_1000uS,
	NRF_ARD_1250uS,
	NRF_ARD_1500uS,
	NRF_ARD_1750uS,
	NRF_ARD_2000uS,
	NRF_ARD_2250uS,
	NRF_ARD_2500uS,
	NRF_ARD_2750uS,
	NRF_ARD_3000uS,
	NRF_ARD_3250uS,
	NRF_ARD_3500uS,
	NRF_ARD_3750uS,
	NRF_ARD_4000uS,
};

//pipe = 0..5, TX = 6
typedef enum {
	NRF_PIPE_RX0 = 0,
	NRF_PIPE_RX1,
	NRF_PIPE_RX2,
	NRF_PIPE_RX3,
	NRF_PIPE_RX4,
	NRF_PIPE_RX5,
	NRF_PIPE_TX0,
} nrf_pipe_t;

#define NRF_CH(MHZ)          (MHZ - 2400)

typedef enum {
	NRF_KPS_1000 = (0x00 << 3), //[RF_DR_LOW, RF_DR_HIGH] = 0b0x0
	NRF_KPS_2000 = (0x01 << 3), //[RF_DR_LOW, RF_DR_HIGH] = 0b0x1
	NRF_KPS_0250 = (0x04 << 3) //[RF_DR_LOW, RF_DR_HIGH] = 0b1x0
} nrf_kps_t;

static inline nrf_kps_t NRF_KPS(uint16_t kps) {
	nrf_kps_t kps_option = NRF_KPS_0250;
	kps_option = (kps >= 1000) ? NRF_KPS_1000 : kps_option;
	kps_option = (kps >= 2000) ? NRF_KPS_2000 : kps_option;
	return kps_option;
}

#if NRF_IS_SI24R1 == 1
typedef enum {          // CHIP  NFC
	NRF_DBM_N12 = 0x00, //0b000 FFF4
	NRF_DBM_N06 = 0x01, //0b001 FFFA
	NRF_DBM_N04 = 0x02, //0b010 FFFC
	NRF_DBM_000 = 0x03, //0b011 0000
	NRF_DBM_001 = 0x04, //0b100 0001
	NRF_DBM_003 = 0x05, //0b101 0003
	NRF_DBM_004 = 0x06, //0b110 0004
	NRF_DBM_007 = 0x07, //0b111 0007  (bit0 is added)

	NRF_DBM_MIN = NRF_DBM_N12,
	NRF_DBM_MAX = NRF_DBM_007,
} nrf_dbm_t;

static inline nrf_dbm_t NRF_DBM(int16_t dbm) {
	nrf_dbm_t dbm_option = NRF_DBM_N12;
	dbm_option = (dbm >= -6) ? NRF_DBM_N06 : dbm_option;
	dbm_option = (dbm >= -4) ? NRF_DBM_N04 : dbm_option;
	dbm_option = (dbm >=  0) ? NRF_DBM_000 : dbm_option;
	dbm_option = (dbm >=  1) ? NRF_DBM_001 : dbm_option;
	dbm_option = (dbm >=  3) ? NRF_DBM_003 : dbm_option;
	dbm_option = (dbm >=  4) ? NRF_DBM_004 : dbm_option;
	dbm_option = (dbm >=  7) ? NRF_DBM_007 : dbm_option;
	return dbm_option;
}
#else
typedef enum {
	NRF_DBM_N18 = 0x00, //0b000
	NRF_DBM_N12 = 0x02, //0b010
	NRF_DBM_N06 = 0x04, //0b100
	NRF_DBM_000 = 0x06,  //0b110

	NRF_DBM_MIN = NRF_DBM_N18,
	NRF_DBM_MAX = NRF_DBM_000,
} nrf_dbm_t;

static inline nrf_dbm_t NRF_DBM(int16_t dbm) {
	nrf_dbm_t dbm_option = NRF_DBM_N18;
	dbm_option = (dbm >= -12) ? NRF_DBM_N12 : dbm_option;
	dbm_option = (dbm >=  -6) ? NRF_DBM_N06 : dbm_option;
	dbm_option = (dbm >=   0) ? NRF_DBM_000 : dbm_option;
	return dbm_option;
}
#endif

#define NRF_TIMEOUT_MS  5  //to avoid deadwait
#define NRF_Tpd2stby    5   //unit: mS, nrf from power down to standby mode
#define NRF_Tstby2a     130 //unit: uS, nrf standby mode to active tx/rx mode
#define NRF_Thce        10  //unit: uS, nrf Minimum CE high = 10uS

typedef enum {
	NRF_MODE_PRX, //13mA
	NRF_MODE_PTX,
	NRF_MODE_IDL, //Standby-I, ce = 0, 26uA


	/*In power down mode nRF24L01+ is disabled using minimal current consumption. All register values available
are maintained and the SPI is kept active, enabling change of configuration and the uploading/downloading
of data registers. For start up times see Table 16. on page 24. Power down mode is entered by
setting the PWR_UP bit in the CONFIG register low.
	*/
	NRF_MODE_OFF, //power down, 900nA
} nrf_mode_t;

//spi & gpio init/deinit
void nrf_bus_init(void);
void nrf_bus_halt(void);

//nrf reg init, arc=0..15
void nrf_init(char arc, char ard);

void nrf_config(char ch, nrf_dbm_t dbm, nrf_kps_t kbps);
void nrf_config_power(nrf_dbm_t dbm);
void nrf_config_addr(nrf_pipe_t pipe, long addr, char alen); //alen=3..5
void nrf_mode(nrf_mode_t mode);
#define NRF_FIFO_TX 0x01
#define NRF_FIFO_RX 0x02
#define NRF_FIFO_BOTH 0x03
void nrf_flush(char fifo_mask);

void nrf_send(const void *data, int bytes); //normal enhanced shock-burst tx frame
void nrf_send_nak(const void *data, int bytes); //shock-burst tx frame without ack
void nrf_send_last_frame(void);
char nrf_wait_until_last_frame_sent(void); //return 0 for send success
void nrf_recv(void *data, int szbuf); //return bytes
char nrf_poll(char *rssi); //return bytes available in fifo

void nrf_aa_write(nrf_pipe_t pipe, const void *buf, int bytes);

//isr callbacks
extern void nrf_isr_on_tx_ds(void);
extern void nrf_isr_on_rx_dr(void);

#endif /*__NRF_H_*/

