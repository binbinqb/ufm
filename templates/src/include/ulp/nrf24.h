/*
*	miaofng@2010 initial version
*/
#ifndef __NRF_H_
#define __NRF_H_

#include "config.h"
#include "spi.h"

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

typedef struct {
	const spi_bus_t *spi;
	unsigned long addr;
	unsigned gpio_cs;
	unsigned gpio_ce;
	uint16_t alen : 3;
	uint16_t arc  : 4; //0-15, 0 = retransmit disabled
	uint16_t ard  : 4; //0-15, auto retransmit delay = 250uS * N
	/*a. Please take care when setting this parameter. If the ACK payload is more than 15 byte in 2Mbps mode the
ARD must be 500μS or more, if the ACK payload is more than 5byte in 1Mbps mode the ARD must be
500μS or more. In 250kbps mode (even when the payload is not in ACK) the ARD must be 500μS or more.
Please see section 7.4.2 on page 33 for more information.
b. This is the time the PTX is waiting for an ACK packet before a retransmit is made. The PTX is in RX mode
for 250μS (500μS in 250kbps mode) to wait for address match. If the address match is detected, it stays in
RX mode to the end of the packet, unless ARD elapses. Then it goes to standby-II mode for the rest of the
specified ARD. After the ARD it goes to TX mode and then retransmits the packet.*/
} nrf_t;

#define NRF_CFG_DEF { \
	.alen = 4, \
	.addr = 0x12345678, \
	.arc  = 15, \
	.ard  = NRF_ARD_1000uS, \
}

void nrf_init_bus(const nrf_t *chip); //for spi sharing purpose
int nrf_init(const nrf_t *chip);
int nrf_send(const nrf_t *chip, const void *data, int bytes); //normal enhanced shock-burst tx frame
int nrf_send_nak(const nrf_t *chip, const void *data, int bytes); //shock-burst tx frame without ack
int nrf_send_last_frame(const nrf_t *chip);
int nrf_recv(const nrf_t *chip, void *data, int szbuf); //return bytes
int nrf_poll(const nrf_t *chip); //return rx pipe nr, or -1 if no data ready

int nrf_aa_write(const nrf_t *chip, int pipe, const void *buf, int bytes);
int nrf_config(const nrf_t *chip, int mhz, int dbm, int kbps);

//pipe = 0..5, TX = 6
enum {
	NRF_PIPE_RX0,
	NRF_PIPE_RX1,
	NRF_PIPE_RX2,
	NRF_PIPE_RX3,
	NRF_PIPE_RX4,
	NRF_PIPE_RX5,
	NRF_PIPE_TX0,
};

int nrf_config_addr(const nrf_t *chip, int pipe, unsigned long addr);

#define NRF_TIMEOUT_MS  5  //to avoid deadwait
#define NRF_Tpd2stby    5   //unit: mS, nrf from power down to standby mode
#define NRF_Tstby2a     130 //unit: uS, nrf standby mode to active tx/rx mode
#define NRF_Thce        10  //unit: uS, nrf Minimum CE high

enum {
	NRF_MODE_PRX, //13mA
	NRF_MODE_IDL, //Standby-I, ce = 0, 26uA
	NRF_MODE_PTX,

	/*In power down mode nRF24L01+ is disabled using minimal current consumption. All register values available
are maintained and the SPI is kept active, enabling change of configuration and the uploading/downloading
of data registers. For start up times see Table 16. on page 24. Power down mode is entered by
setting the PWR_UP bit in the CONFIG register low.
	*/
	NRF_MODE_OFF, //power down, 900nA
};

/*
1, mode swich between NRF_MODE_OFF and NRF_MODE_IDL should be handled by application
   in order to save more power
2, NRF_MODE_PRX mode must be called, or nrf do not enter into rx mode
3, after nrf_send(), nrf = NRF_MODE_IDL
*/
int nrf_mode(const nrf_t *chip, int mode);

#define NRF_FIFO_TX 0x01
#define NRF_FIFO_RX 0x02
#define NRF_FIFO_BOTH 0x03
int nrf_flush(const nrf_t *chip, int fifo_mask);
#endif /*__NRF_H_*/

