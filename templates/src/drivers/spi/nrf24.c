/*
* 	miaofng@2010 initial version
*		nrf24l01, 2.4g wireless gfsk transceiver
*		interface: spi, 8Mhz, 8bit, CPOL=0(sck low idle), CPHA=0(strobe at 1st edge of sck), msb first
*		-tx fifo: 32bytes x 3, rx fifo 32bytes x 3
*	miaofng@2011 almost completely rewritten all
*		-AA with payload is selected as main communication method
*		-modify for new driver architecture
*	- always enable Auto ACK with Payload
*	- always enable Dynamic Payload Length(through command R_RX_PL_WID)
*	- always setup addr length to 4 bytes
*	- always use pipe 0 for tx&rx
*	- to support multi communication, each machine need an phy address to avoid ack issue
*	- byte0 of payload is used as frame type, such as "D" for normal data frame
*	- one chip can handle multiple rx pipe, but only pipe0 support tx/rx dual direction, multi pipe and dynamic create not supported yet
*	- ptx always sent a frame at each time update, in order to read the echo from prx
*	- prx ack without payload if there's no data to tx
*   miaofng@2018 almost completely rewritten all
*   - do not implement high level protocol inside nrf hw driver!
*/

#include "sys.h"
#include "spi.h"
#include "nrf24.h"
#include "gpio.h"
#include "common/byteorder.h"
#include "led.h"

#define R_REGISTER          0x00 //reg = [00..31]
#define W_REGISTER          0x20
#define ACTIVATE            0x50
#define R_RX_PL_WID         0x60 //read dynamic payload width
#define R_RX_PAYLOAD        0x61
#define W_TX_PAYLOAD        0xA0
#define W_ACK_PAYLOAD       0xA8 //pipe = [0..5]
#define W_TX_PAYLOAD_NAK    0xB0
#define FLUSH_TX            0xE1
#define FLUSH_RX            0xE2
#define REUSE_TX_PL         0xE3 //Reuse last transmitted payload
#define NOP                 0xFF

#define CONFIG              0x00
#define EN_AA               0x01
#define EN_RXADDR           0x02
#define SETUP_AW            0x03 //1: 3bytes, 2: 4bytes, 3: 5bytes
#define SETUP_RETR          0x04
#define RF_CH               0x05
#define RF_SETUP            0x06
#define STATUS              0x07
#define OBSERVE_TX          0x08
#define RPD                 0x09
#define RX_ADDR_P0          0x0A
#define RX_ADDR_P1          0x0B
#define RX_ADDR_P2          0x0C
#define RX_ADDR_P3          0x0D
#define RX_ADDR_P4          0x0E
#define RX_ADDR_P5          0x0F
#define TX_ADDR             0x10
#define RX_PW_P0            0x11 //config static payload width when DPL not used
#define RX_PW_P1            0x12 //config static payload width when DPL not used
#define RX_PW_P2            0x13 //config static payload width when DPL not used
#define RX_PW_P3            0x14 //config static payload width when DPL not used
#define RX_PW_P4            0x15 //config static payload width when DPL not used
#define RX_PW_P5            0x16 //config static payload width when DPL not used
#define FIFO_STATUS         0x17
#define DYNPD               0x1C
#define FEATURE             0x1D

//REG CONFIG
#define MASK_RX_DR          (1 << 6)
#define MASK_TX_DS          (1 << 5)
#define MASK_MAX_RT         (1 << 4)
#define EN_CRC              (1 << 3) //1: enable CRC, Forced high if one of reg EN_AA = 1
#define CRCO                (1 << 2) //0: 1byte, 1: 2bytes
#define PWR_UP              (1 << 1) //0: power down
#define PWR_DN              (0 << 1)
#define PRIM_RX             (1 << 0) //0: PTX, 1: PRX
#define PRIM_TX             (0 << 0)

//REG RF_SETUP
#define CONT_WAVE           (1 << 7) //1: Enable continuous carrier transmit
#define PLL_LOCK			(1 << 4) //1: froce pll lock, used by test only
#define RF_DR_1MBPS         (0x00 << 3) //[RF_DR_LOW, RF_DR_HIGH] = 0b0x0
#define RF_DR_2MBPS         (0x01 << 3) //[RF_DR_LOW, RF_DR_HIGH] = 0b0x1
#define RF_DR_250KBPS       (0x04 << 3) //[RF_DR_LOW, RF_DR_HIGH] = 0b1x0
#define RF_PWR_N18dBm       (0x00 << 1) //0b00
#define RF_PWR_N12dBm       (0x01 << 1) //0b01
#define RF_PWR_N06dBm       (0x02 << 1) //0b10
#define RF_PWR_0dBm         (0x03 << 1) //0b11

//REG STATUS
#define RX_DR               (1 << 6) //new data arrives rx fifo
#define TX_DS               (1 << 5) //data sent (and ACK received if AA enabled)
#define MAX_RT              (1 << 4) //max retransmits reached, must be cleared
#define TX_FULL             (1 << 0) //1: TX FIFO = FULL

//REG FIFO_STATUS
#define TX_FIFO_REUSE       (1 << 6)
#define TX_FIFO_FULL        (1 << 5)
#define TX_FIFO_EMPTY       (1 << 4)
#define RX_FIFO_FULL        (1 << 1)
#define RX_FIFO_EMPTY       (1 << 0)

//REG FEATURE
#define EN_DPL              (1 << 2) //Enables Dynamic Payload Length
#define EN_ACK_PAY          (1 << 1) //Enables Payload with ACK
#define EN_DYN_ACK          (1 << 0) //Enables the W_TX_PAYLOAD_NOACK command

static const nrf_t *nrf_chip;

#define CS_SET(level) gpio_set_h((nrf_chip->gpio_cs), level)
#define CE_SET(level) gpio_set_h((nrf_chip->gpio_ce), level)
#define CE_GET() gpio_get_h(nrf_chip->gpio_ce)
#define SPI_WREG(val) nrf_chip->spi->send(val)
#define SPI_RREG()    nrf_chip->spi->send(0x00)

static void nrf_wreg(char reg, char value)
{
	CS_SET(0);
	SPI_WREG(W_REGISTER + reg);
	SPI_WREG(value);
	CS_SET(1);
}

static char nrf_rreg(char reg)
{
	CS_SET(0);
	SPI_WREG(R_REGISTER + reg);
	char value = SPI_RREG();
	CS_SET(1);
	return value;
}

static int nrf_wbuf(int cmd, const char *buf, int count)
{
	int status;
	CS_SET(0);
	status = SPI_WREG(cmd);
	while(count > 0) {
		SPI_WREG(*buf ++);
		count --;
	}
	CS_SET(1);
	return status;
}

static int nrf_rbuf(int cmd, char *buf, int payload_bytes, int szbuf)
{
	int status;
	CS_SET(0);
	status = SPI_WREG(cmd);
	for(int i = 0; i < payload_bytes; i ++) {
		if(i < szbuf) buf[i] = SPI_RREG();
	}
	CS_SET(1);
	return status;
}

void nrf_init_bus(const nrf_t *chip)
{
	spi_cfg_t spi_cfg = SPI_CFG_DEF;
	spi_cfg.cpol = 0,
	spi_cfg.cpha = 0,
	spi_cfg.bits = 8,
	spi_cfg.bseq = 1,
	spi_cfg.freq = 8000000;
	chip->spi->init(&spi_cfg);

	nrf_chip = chip;
	CE_SET(0);
	CS_SET(1);
}

int nrf_init(const nrf_t *chip)
{
	nrf_chip = chip;
	nrf_init_bus(chip);

	//self diag
	nrf_wreg(TX_ADDR, 0xc5);
	char val = nrf_rreg(TX_ADDR);
	if(val != 0xc5) {
		sys_assert(1 == 0); //pls check nrf spi hw connection
	}

	//char para = 0x73;
	//nrf_wbuf(ACTIVATE, &para, 1); //activate ext function
	nrf_wreg(DYNPD, 0x01); //enable dynamic payload len of pipe 0
	nrf_wreg(FEATURE, EN_DPL|EN_ACK_PAY|EN_DYN_ACK);

	nrf_wreg(RF_CH, 0); //2.4GHz
	nrf_wreg(RF_SETUP, RF_DR_2MBPS | RF_PWR_0dBm);
	nrf_wreg(SETUP_RETR, (chip->ard << 4) | chip->arc); //auto retx delay = 250uS, count = 15
	nrf_wreg(EN_AA, 0x01); //enable auto ack of pipe 0
	nrf_wreg(EN_RXADDR, 0x01); //enable pipe 0

	nrf_wreg(SETUP_AW, chip->alen - 2); //addr width = 4bytes
	//nrf_wreg(RX_PW_P0, RX_PLOAD_WIDTH);
	uint32_t addr = chip->addr;
	if(host_is_big_endian()) addr = swab32(addr);
	nrf_wbuf(W_REGISTER + TX_ADDR, (const char *) &addr, chip->alen);
	nrf_wbuf(W_REGISTER + RX_ADDR_P0, (const char *) &addr, chip->alen);

	nrf_config(chip, 2400, 0, 2000);
	nrf_flush(chip, NRF_FIFO_BOTH);
	nrf_mode(chip, NRF_MODE_IDL);
	return 0;
}

int nrf_config_addr(const nrf_t *chip, int pipe, unsigned long addr)
{
	const char reg_list[] = {
		RX_ADDR_P0, RX_ADDR_P1,
		RX_ADDR_P2, RX_ADDR_P3,
		RX_ADDR_P4, RX_ADDR_P5,
		TX_ADDR
	};

	nrf_chip = chip;
	sys_assert((pipe >= NRF_PIPE_RX0) && (pipe <= NRF_PIPE_TX0));
	int reg = reg_list[pipe];
	if(host_is_big_endian()) addr = swab32(addr);
	nrf_wbuf(W_REGISTER + reg, (const char *) &addr, chip->alen);
	return 0;
}

int nrf_mode(const nrf_t *chip, int mode)
{
	int ecode = 0;
	char cfg = EN_CRC | CRCO | MASK_TX_DS | MASK_MAX_RT;
	char cen = 0;

	switch(mode) {
	case NRF_MODE_PRX:
		cfg |= PWR_UP | PRIM_RX;
		cen = 1;
		break;
	case NRF_MODE_IDL:
	case NRF_MODE_PTX:
		cfg |= PWR_UP | PRIM_TX; //in fact, PRIM_TX is 0
		break;
	case NRF_MODE_OFF:
		cfg |= PWR_DN;
		break;
	default:
		ecode = -1;
		break;
	}

	if(!ecode) {
		nrf_chip = chip;
		CE_SET(0);
		nrf_wreg(CONFIG, cfg);
		CE_SET(cen);
	}

	return ecode;
}

/*
return
 -1  send fail
arc  0-15, packet retransmitted packet counts
*/
static int nrf_send_common(const nrf_t *chip, const void *buf, int bytes, int wtype)
{
	int arc = -1;
	nrf_chip = chip;

	char status = nrf_rreg(STATUS);
	if(status & TX_FULL) {
		nrf_flush(chip, NRF_FIFO_TX);
	}

	nrf_mode(chip, NRF_MODE_PTX);
	nrf_wreg(STATUS, MAX_RT | TX_DS);

	//nrf_wbuf(W_REGISTER + RX_ADDR_P0, TX_ADDRESS, TX_ADR_WIDTH);
	nrf_wbuf(wtype, buf, bytes);

	//send
	CE_SET(1);
	udelay(NRF_Thce); //scope = 1.2mS
	CE_SET(0);

#if 0
	//wait for send finish or timeout or error occurs
	time_t deadline = time_get(NRF_TIMEOUT_MS);
	while(1) {
		status = nrf_rreg(STATUS);
		if(status & TX_DS) {
			arc = nrf_rreg(OBSERVE_TX);
			arc &= 0x0f;
			break;
		}

		if(status & MAX_RT) {
			nrf_flush(chip, NRF_FIFO_TX);
			break;
		}

		if(time_left(deadline) < 0) {
			nrf_flush(chip, NRF_FIFO_TX);
			break;
		}
	}

	nrf_mode(chip, NRF_MODE_IDL);
	return arc;
#endif
	return 0;
}

int nrf_send(const nrf_t *chip, const void *buf, int bytes)
{
	return nrf_send_common(chip, buf, bytes, W_TX_PAYLOAD);
}

int nrf_send_nak(const nrf_t *chip, const void *buf, int bytes)
{
	return nrf_send_common(chip, buf, bytes, W_TX_PAYLOAD_NAK);
}

int nrf_send_last_frame(const nrf_t *chip)
{
	return nrf_send_common(chip, NULL, 0, REUSE_TX_PL);
}

//could be used by ptx(AA) or prx, return bytes received
int nrf_recv(const nrf_t *chip, void *buf, int bytes)
{
	char payload_bytes = 0;
	char status, fifo_status;
	nrf_chip = chip;

#if 0
	//Ensure AA sent already, or be interrupted by AA write
	time_t deadline = time_get(NRF_TIMEOUT_MS);
	while(0) {
		status = nrf_rreg(STATUS);
		if(status & TX_DS) {
			nrf_flush(chip, NRF_FIFO_TX); //AA send fail
			break;
		}
		else if(status & MAX_RT) {
			nrf_flush(chip, NRF_FIFO_TX); //AA send fail
			break;
		}

		fifo_status = nrf_rreg(FIFO_STATUS);
		if(fifo_status & TX_FIFO_EMPTY) {
			break;
		}

		if(time_left(deadline) < 0) {
			nrf_flush(chip, NRF_FIFO_TX);
			break;
		}
	}
#endif

	fifo_status = nrf_rreg(FIFO_STATUS);
	if(fifo_status & RX_FIFO_EMPTY) {
	}
	else {
		nrf_rbuf(R_RX_PL_WID, &payload_bytes, 1, sizeof(payload_bytes));
		if(payload_bytes > 32) {
			/* according to the spec
			Flush RX FIFO if the read value is larger
			than 32 bytes.
			*/
			nrf_wbuf(FLUSH_RX, NULL, 0); //flush rx fifo
			payload_bytes = 0;
		}
		else {
			nrf_rbuf(R_RX_PAYLOAD, buf, payload_bytes, bytes);
			//nrf_wreg(STATUS, RX_DR);
		}
	}

	return payload_bytes < bytes ? payload_bytes : bytes;
}

/*
return:
 0 no packet received
 1 packet received, and RSSI > -64dbm
-1 packet received, and RSSI < -64dbm
*/

int nrf_poll(const nrf_t *chip)
{
	int rssi = 0; //no rx pipe is ready
	nrf_chip = chip;

	/*only poll status instead of fifo_status, may lead to
	rx_fifo overflow
	*/
	char status = nrf_rreg(STATUS);
	char fifo_status = nrf_rreg(FIFO_STATUS);
	if(fifo_status & RX_FIFO_EMPTY) {
		rssi = 0;
	}
	else {
		//pipe = (status >> 1) & 0x07;
		//pipe = (pipe == 7) ? -1 : pipe; //111: RX FIFO Empty
		char rpd = nrf_rreg(RPD);
		rssi = (rpd & 0x01) ? 1 : -1;
	}
	return rssi;
}

int nrf_aa_write(const nrf_t *chip, int pipe, const void *buf, int bytes)
{
	nrf_chip = chip;

	int cen = CE_GET();
	if(cen) CE_SET(0);
	char status = nrf_rreg(STATUS);
	if(status & TX_FULL) {
		nrf_flush(chip, NRF_FIFO_TX);
	}

	//write AA
	nrf_wbuf(W_ACK_PAYLOAD + pipe, buf, bytes);
	nrf_wreg(STATUS, TX_DS|MAX_RT);
	if(cen) CE_SET(cen);
	return 0;
}

int nrf_config(const nrf_t *chip, int mhz, int dbm, int kps)
{
	nrf_chip = chip;
	int ecode = 0;
	int ch = mhz - 2400;
	if(ch & (~0x07f)) ecode = -1;

	int opt_dbm, opt_kps;

	switch(dbm) {
	case   0: opt_dbm = RF_PWR_0dBm; break;
	case  -6: opt_dbm = RF_PWR_N06dBm; break;
	case -12: opt_dbm = RF_PWR_N12dBm; break;
	case -18: opt_dbm = RF_PWR_N18dBm; break;
	default: ecode = -1;
	}

	switch(kps) {
	case 2000: opt_kps = RF_DR_2MBPS; break;
	case 1000: opt_kps = RF_DR_1MBPS; break;
	case  250: opt_kps = RF_DR_250KBPS; break;
	default: ecode = -1;
	}

	if(!ecode) {
#if CONFIG_TASK_SHELL == 1
		printf("nrf: mhz = %d MHz\n", mhz);
		printf("nrf: dbm = %d\n", dbm);
		printf("nrf: kps = %d kbaud\n", kps);
#endif
		int cen = CE_GET();
		if(cen) CE_SET(0);
		nrf_wreg(RF_CH, ch); //0x00-0x7f
		nrf_wreg(RF_SETUP, opt_kps | opt_dbm);
		nrf_flush(chip, NRF_FIFO_BOTH);
		if(cen) CE_SET(cen);
	}

	return ecode;
}

int nrf_flush(const nrf_t *chip, int fifo_mask)
{
	nrf_chip = chip;
	int cen = CE_GET();
	if(cen) CE_SET(0);
	if(fifo_mask & NRF_FIFO_TX) nrf_wbuf(FLUSH_TX, NULL, 0); //flush rx fifo
	if(fifo_mask & NRF_FIFO_RX) nrf_wbuf(FLUSH_RX, NULL, 0); //flush rx fifo
	if(cen) CE_SET(cen);
	return 0;
}
