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
*   miaofng@2019-10-11 add macro WITH_IRQ_RX_ONLY for hpcard
*   - TX_IRQ is not needed, wakeup needs more time than Thce=10uS
*   - RX_IRQ shouldn't access SPI(halted)! only for wake-up purpose, once-per-1s
*/

#include "ulp/sys.h"
#include "nrf.h"
#include "common/byteorder.h"
#include "ulp/spi.h"
#include "ulp/gpio.h"

//#define WITH_IRQ 1
#define WITH_IRQ_RX_ONLY 1

static char nrf_status = 0;
static uint8_t nrf_kps;
static uint8_t nrf_dbm;

#if CONFIG_CPU_STM32 == 1
#include "ulp/sys.h"
#include "stm32f10x.h"
#endif

#if CONFIG_CPU_STM32L4XX == 1
#include "sys.h"
#include "stm32l4xx_ll_spi.h"
#include "stm32l4xx_ll_cortex.h"
#include "stm32l4xx_ll_exti.h"
#endif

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

#if CONFIG_CPU_STM8L == 1
/*pinmap
PB4 RFCS
PB3 RFCE
PB2 RF_IRQ, falling edge trig
*/
GPIO_DECLARE(GPIO_QPU, PB2, RF_IRQ)

#define CS_SET_H() GPIOB->ODR |= (1 << 4)
#define CS_SET_L() GPIOB->ODR &= ~(1 << 4)
#define CE_SET_H() GPIOB->ODR |= (1 << 3)
#define CE_SET_L() GPIOB->ODR &= ~(1 << 3)
#endif

#if CONFIG_CPU_STM32 == 1
/*pinmap
PC04 NRF_CS
PA04 NRF_CE
PC05 NRF_IRQ
*/

#define CS_SET_H() do {GPIOC->BSRR = 1 << 4;} while(0)
#define CS_SET_L() do {GPIOC->BRR  = 1 << 4;} while(0)
#define CE_SET_H() do {GPIOA->BSRR = 1 << 4;} while(0)
#define CE_SET_L() do {GPIOA->BRR  = 1 << 4;} while(0)
#endif

#if CONFIG_CPU_STM32L4XX == 1
#if CONFIG_BOARD_ERP == 3155 //HPBASE_V1.0
/*pinmap
PB12 NRF_CS
PC06 NRF_CE
PC07 NRF_IRQ
*/

GPIO_DECLARE(GPIO_PP0, PC06, NRF_CE)
GPIO_DECLARE(GPIO_PP0, PB12, NRF_CS)

#define CS_SET_H() do {GPIOB->BSRR = 1 << 12;} while(0)
#define CS_SET_L() do {GPIOB->BRR  = 1 << 12;} while(0)
#define CE_SET_H() do {GPIOC->BSRR = 1 <<  6;} while(0)
#define CE_SET_L() do {GPIOC->BRR  = 1 <<  6;} while(0)
#else
/*pinmap
PB12 NRF_CS
PA08 NRF_CE
PA11 NRF_nIRQ
*/

GPIO_DECLARE(GPIO_PP1, PB12, NRF_CS)
GPIO_DECLARE(GPIO_PP0, PA08, NRF_CE)
#if WITH_IRQ == 1
GPIO_DECLARE(GPIO_QPU, PA11, NRF_nIRQ)
#endif

#define CS_SET_H() do {GPIOB->BSRR = 1 << 12;} while(0)
#define CS_SET_L() do {GPIOB->BRR  = 1 << 12;} while(0)
#define CE_SET_H() do {GPIOA->BSRR = 1 <<  8;} while(0)
#define CE_SET_L() do {GPIOA->BRR  = 1 <<  8;} while(0)
#endif
#endif

void nrf_bus_init(void)
{
#if CONFIG_CPU_STM8L == 1
	char cr1 = \
		SPI_FirstBit_MSB | \
		SPI_BaudRatePrescaler_2 | \
		SPI_CPOL_Low | \
		SPI_CPHA_1Edge | \
		SPI_Mode_Master;

	char cr2 = \
		SPI_Direction_2Lines_FullDuplex | \
		SPI_NSS_Soft | SPI_CR2_SSI;

	//RFCE(PB3), NSS(PB4), SCK(PB5), MOSI(PB6) = PP0
	GPIOB->DDR |= 0x78;
	GPIOB->ODR &= ~0x68; //NSS=PP1
	GPIOB->CR1 |= 0x78; //push-pull
	GPIOB->CR2 |= 0x78; //10MHz
	/*
	!!!MISO(PB7) = IPU!!!
	according to experiment:
	MISO(PB7)=DIN, IDD@halt = 140uA
	MISO(PB7)=IPU or PP0, IDD@halt = 25uA
	*/
	GPIOB->DDR &= ~0x80;
	GPIOB->CR1 |= 0x80;
	GPIOB->CR2 &= ~0X80;

	CLK->PCKENR1 |= 1 << 4; //PCKEN14 = SPI1
	SPI1->CR1 = cr1;
	SPI1->CR2 = cr2;
	SPI1->CR1 |= SPI_CR1_SPE;
#endif

#ifndef CONFIG_CPU_STM8L
	spi_cfg_t spi_cfg = SPI_CFG_DEF;
	spi_cfg.cpol = 0;
	spi_cfg.cpha = 0;
	spi_cfg.bits = 8;
	spi_cfg.bseq = 1;
	spi_cfg.freq = 10000000;
#endif

#if CONFIG_CPU_STM32 == 1
	GPIO_BIND(GPIO_PP1, PC04, NRF_CS)
	GPIO_BIND(GPIO_PP0, PA04, NRF_CE)
	GPIO_BIND(GPIO_IPU, PC05, NRF_IRQ)

	spi1.init(&spi_cfg);

	#if WITH_IRQ == 1
	RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO,ENABLE);
	EXTI_InitTypeDef EXTI_InitStruct;
	GPIO_EXTILineConfig(GPIO_PortSourceGPIOC, GPIO_PinSource5);
	EXTI_InitStruct.EXTI_Line = EXTI_Line5;
	EXTI_InitStruct.EXTI_Mode = EXTI_Mode_Interrupt;
	EXTI_InitStruct.EXTI_Trigger = EXTI_Trigger_Falling;
	EXTI_InitStruct.EXTI_LineCmd = ENABLE;
	EXTI_Init(&EXTI_InitStruct);
	EXTI_ClearITPendingBit(EXTI_Line5);

	NVIC_InitTypeDef NVIC_InitStructure;
	NVIC_InitStructure.NVIC_IRQChannel = EXTI9_5_IRQn;   // PE2
	NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 2;
	NVIC_InitStructure.NVIC_IRQChannelSubPriority = 2;
	NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
	NVIC_Init(&NVIC_InitStructure);
	#endif
#endif

#if CONFIG_CPU_STM32L4XX == 1
	spi2.init(&spi_cfg);
	#if WITH_IRQ == 1 //PA11 NRF_nIRQ
	NVIC_EnableIRQ(EXTI15_10_IRQn);
	#endif
#endif
}

void nrf_bus_halt(void)
{
	CE_SET_L();
	CS_SET_H();
#if CONFIG_CPU_STM8L == 1
	SPI1->CR1 &= ~ SPI_CR1_SPE; //DISABLE SPI
	CLK->PCKENR1 &= ~(1 << 4); //PCKEN14 = SPI1
#endif
}

#if CONFIG_CPU_STM8L == 1
#define SPI_RREG() SPI_WREG(0x00)
static inline char SPI_WREG(char val) {
	SPI1->DR = val;
	while((SPI1->SR & 0x01) == 0); //bit0: RXNE
	return SPI1->DR;
}
#endif

#if CONFIG_CPU_STM32 == 1
static inline char SPI_RREG(void) {
	SPI1->DR = 0x00;
	while (SPI_I2S_GetFlagStatus(SPI1, SPI_I2S_FLAG_RXNE) == RESET);
	return SPI1->DR;
}

static inline char SPI_WREG(char val) {
	SPI1->DR = val;
	while (SPI_I2S_GetFlagStatus(SPI1, SPI_I2S_FLAG_RXNE) == RESET);
	return SPI1->DR;
}
#endif

#if CONFIG_CPU_STM32L4XX == 1
static inline char SPI_RREG(void) {
	//SPI2->DR = 0x00;
	*((__IO uint8_t *)&SPI2->DR) = 0x00;
	while(LL_SPI_IsActiveFlag_RXNE(SPI2) == 0);
	return SPI2->DR;
}

static inline char SPI_WREG(char val) {
	//SPI2->DR = val; //!!!fuck ST, this reg is 16bit, but 32bit in ST library
	*((__IO uint8_t *)&SPI2->DR) = val;
	while(LL_SPI_IsActiveFlag_RXNE(SPI2) == 0);
	return SPI2->DR;
}
#endif

static void nrf_wreg(char reg, char value)
{
	CS_SET_L();
	nrf_status = SPI_WREG(W_REGISTER + reg);
	SPI_WREG(value);
	CS_SET_H();
}

static char nrf_rreg(char reg)
{
	CS_SET_L();
	nrf_status = SPI_WREG(R_REGISTER + reg);
	char value = SPI_RREG();
	CS_SET_H();
	return value;
}

static char nrf_wbuf(char cmd, const char *buf, char count)
{
	CS_SET_L();
	char status = nrf_status = SPI_WREG(cmd);
	while(count > 0) {
		SPI_WREG(*buf ++);
		count --;
	}
	CS_SET_H();
	return status;
}

static char nrf_rbuf(char cmd, char *buf, int bytes)
{
	CS_SET_L();
	char status = nrf_status = SPI_WREG(cmd);
	for(int i = 0; i < bytes; i ++) {
		buf[i] = SPI_RREG();
	}
	CS_SET_H();
	return status;
}

void nrf_init(char arc, char ard)
{
	nrf_bus_init();
	nrf_wreg(STATUS, MAX_RT | TX_DS | RX_DR);

	//self diag nrf_wreg/rreg
	nrf_wreg(TX_ADDR, 0xc5);
	char val = nrf_rreg(TX_ADDR);
	if(val != 0xc5) {
		sys_assert(1 == 0); //pls check nrf spi hw connection
	}

	//self diag nrf_wbuf/rbuf
	char alen = 3;
	uint32_t addr = 0x123456;
	nrf_config_addr(NRF_PIPE_TX0, addr, alen);
	addr = 0;
	nrf_rbuf(R_REGISTER + TX_ADDR, (char *) &addr, alen);
	if(host_is_big_endian()) addr = swab32(addr);
	if(addr != 0x123456) {
		sys_assert(1 == 0); //pls check nrf spi hw connection
	}

	//char para = 0x73;
	//nrf_wbuf(ACTIVATE, &para, 1); //activate ext function
	nrf_wreg(DYNPD, 0x3F); //enable dynamic payload len of all pipes
	nrf_wreg(FEATURE, EN_DPL|EN_ACK_PAY|EN_DYN_ACK);

	nrf_wreg(SETUP_RETR, (ard << 4) | arc); //auto retx delay = 250uS, count = 15
	nrf_wreg(EN_AA, 0x3F); //enable auto ack of all pipes
	nrf_wreg(EN_RXADDR, 0x3F); //enable all pipes

	nrf_flush(NRF_FIFO_BOTH);
	nrf_mode(NRF_MODE_IDL);
}

void nrf_config_addr(nrf_pipe_t pipe, long addr, char alen)
{
	if(host_is_big_endian()) addr = swab32(addr);
	nrf_wreg(SETUP_AW, alen - 2); //addr width = 4bytes

	/*
	#define RX_ADDR_P0          0x0A
	#define RX_ADDR_P1          0x0B
	#define RX_ADDR_P2          0x0C
	#define RX_ADDR_P3          0x0D
	#define RX_ADDR_P4          0x0E
	#define RX_ADDR_P5          0x0F
	#define TX_ADDR             0x10
	*/
	nrf_wbuf(W_REGISTER + RX_ADDR_P0 + (uint8_t)pipe, (const char *) &addr, alen);
}

void nrf_config(char ch, nrf_dbm_t dbm, nrf_kps_t kps)
{
	nrf_kps = (uint8_t) kps;
	nrf_dbm = (uint8_t) dbm;

	nrf_flush(NRF_FIFO_BOTH);
	nrf_wreg(RF_CH, ch); //0x00-0x7f
	nrf_wreg(RF_SETUP, nrf_kps | nrf_dbm);
}

void nrf_config_power(nrf_dbm_t dbm)
{
	nrf_dbm = (uint8_t) dbm;
	nrf_wreg(RF_SETUP, nrf_kps | nrf_dbm);
}

void nrf_flush(char fifo_mask)
{
	if(fifo_mask & NRF_FIFO_TX) nrf_wbuf(FLUSH_TX, NULL, 0); //flush rx fifo
	if(fifo_mask & NRF_FIFO_RX) nrf_wbuf(FLUSH_RX, NULL, 0); //flush rx fifo
}

void nrf_mode(nrf_mode_t mode)
{
#if WITH_IRQ == 1
	#define CFG_DEFAULT (EN_CRC | CRCO)
#elif WITH_IRQ_RX_ONLY == 1
	#define CFG_DEFAULT (EN_CRC | CRCO | MASK_TX_DS | MASK_MAX_RT)
#else
	#define CFG_DEFAULT (EN_CRC | CRCO | MASK_TX_DS | MASK_MAX_RT | MASK_RX_DR)
#endif
	const char cfg_vals[] = {
		CFG_DEFAULT | PWR_UP | PRIM_RX, //NRF_MODE_PRX
		CFG_DEFAULT | PWR_UP | PRIM_TX, //NRF_MODE_PTX
		CFG_DEFAULT | PWR_UP | PRIM_TX, //NRF_MODE_IDL
		CFG_DEFAULT | PWR_DN, //NRF_MODE_OFF
	};

	CE_SET_L();
	nrf_wreg(CONFIG, cfg_vals[mode]);
	if(mode == NRF_MODE_PRX) CE_SET_H();
}

static void nrf_send_common(const void *buf, int bytes, int wtype)
{
/* 	char status = nrf_rreg(STATUS);
	if(status & TX_FULL) {
		nrf_flush(NRF_FIFO_TX);
	} */

	nrf_mode(NRF_MODE_PTX);
	nrf_wreg(STATUS, MAX_RT | TX_DS | RX_DR);

	//nrf_wbuf(W_REGISTER + RX_ADDR_P0, TX_ADDRESS, TX_ADR_WIDTH);
	nrf_wbuf(wtype, buf, bytes);

	//send
	CE_SET_H();
#if WITH_IRQ == 1
#else
	udelay(NRF_Thce << 2); //scope measured: 40uS
	CE_SET_L();
#endif
}

void nrf_send(const void *buf, int bytes)
{
	nrf_send_common(buf, bytes, W_TX_PAYLOAD);
}

void nrf_send_nak(const void *buf, int bytes)
{
	nrf_send_common(buf, bytes, W_TX_PAYLOAD_NAK);
}

void nrf_send_last_frame(void)
{
	nrf_send_common(NULL, 0, REUSE_TX_PL);
}

char nrf_wait_until_last_frame_sent(void) //return 0 for send success
{
	char status = 0;
	while(1) {
		status = nrf_rreg(STATUS);
		if(status & MAX_RT) {
			status = -1;
			break;
		}
		if(status & TX_DS) {
			break;
		}
	};

	return status;
}

/*return payload_bytes or 0*/
char nrf_poll(char *rssi)
{
	char status = nrf_rreg(STATUS);
	char payload_bytes = 0;

	//char status = nrf_rreg(STATUS);
	//only poll status instead of fifo_status, may lead to rx_fifo overflow
	char fifo_status = nrf_rreg(FIFO_STATUS);
	if(fifo_status & RX_FIFO_EMPTY) {}
	else {
		status = nrf_rbuf(R_RX_PL_WID, &payload_bytes, 1);
		if(payload_bytes > 32) {
			/* according to the spec
			Flush RX FIFO if the read value is larger
			than 32 bytes.
			*/
			nrf_wbuf(FLUSH_RX, NULL, 0); //flush rx fifo
			payload_bytes = 0;
		}

		//pipe = (status >> 1) & 0x07;
		//pipe = (pipe == 7) ? -1 : pipe; //111: RX FIFO Empty

		if(rssi != NULL) {
			char rpd = nrf_rreg(RPD);
			*rssi = (rpd & 0x01) ? 1 : 0;
		}
	}

	return payload_bytes;
}

//could be used by ptx(AA) or prx, return bytes received
void nrf_recv(void *buf, int bytes)
{
	nrf_rbuf(R_RX_PAYLOAD, buf, bytes);
	nrf_wreg(STATUS, MAX_RT | TX_DS | RX_DR );
}

//write AA to specified pipe, range: 0-5
void nrf_aa_write(nrf_pipe_t pipe, const void *buf, int bytes)
{
	nrf_wbuf(W_ACK_PAYLOAD + (uint8_t)pipe, buf, bytes);
	//nrf_wreg(STATUS, TX_DS|MAX_RT);
}

__weak void nrf_isr_on_tx_ds(void){};
__weak void nrf_isr_on_rx_dr(void){};

#if WITH_IRQ == 1
#if CONFIG_CPU_STM32 == 1
void EXTI9_5_IRQHandler(void)
{
	EXTI->PR = EXTI_Line5;
#endif
#if CONFIG_CPU_STM8L == 1
INTERRUPT_HANDLER(EXTI2_IRQHandler, 10)
{
	//EXTI_ClearITPendingBit(EXTI_IT_Pin2);
	EXTI->SR1 = EXTI_IT_Pin2;
#endif
#if CONFIG_CPU_STM32L4XX == 1
void EXTI15_10_IRQHandler(void)
{
	LL_EXTI_ClearFlag_0_31(LL_EXTI_LINE_11);
#endif
	char config = nrf_rreg(CONFIG);
	char status = nrf_rreg(STATUS);
	if(status & (TX_FULL|MAX_RT) ) {
		nrf_flush(NRF_FIFO_TX);
	}

	if(status & TX_DS) {
		if(config & PRIM_RX) {} //PRX, AA
		else { CE_SET_L(); } //PTX
		nrf_isr_on_tx_ds();
	}

	if(status & RX_DR) {
		nrf_isr_on_rx_dr();
	}

	nrf_wreg(STATUS, MAX_RT | TX_DS | RX_DR );
}
#endif

#if WITH_IRQ_RX_ONLY == 1
#if CONFIG_CPU_STM32 == 1
void EXTI9_5_IRQHandler(void)
{
	EXTI->PR = EXTI_Line5;
#endif
#if CONFIG_CPU_STM8L == 1
INTERRUPT_HANDLER(EXTI2_IRQHandler, 10)
{
	//EXTI_ClearITPendingBit(EXTI_IT_Pin2);
	EXTI->SR1 = EXTI_IT_Pin2;
#endif
#if CONFIG_CPU_STM32L4XX == 1
void EXTI15_10_IRQHandler(void)
{
	LL_EXTI_ClearFlag_0_31(LL_EXTI_LINE_11);
#endif

	nrf_isr_on_rx_dr();
	//spi is halted, status to cleared by nrf_send or nrf_recv
	//so level trig IRQ should be avoid
	if(0) nrf_wreg(STATUS, MAX_RT | TX_DS | RX_DR );
}
#endif
