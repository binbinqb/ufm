/*
* miaofng@2019-07-19 initial version
*	a7139, monolithic low-IF FSK/GFSK ISM TRX(315/433/470/510/868/915MHz)
*	very low power consumption: 3.8mA@RX_433MHZ
*	very good link budget: -40~20dbm class-E AMP TX, -110dbm RX@100Kbps/FSK/433MHz
*	datarate: 2K~250Kbps, IFBW: 50/100/150/250KHZ
*	64bytes TX/RX FIFO, +CRC/FEC
*	interface: 3/4 wire spi, 10Mhz, 8bit, CPOL=0(sck low idle), CPHA=0(strobe at 1st edge of sck), msb first
*/

#include "ulp/sys.h"
#include "a7139.h"
#include "common/byteorder.h"
#include "ulp/spi.h"
#include "ulp/gpio.h"

#if CONFIG_CPU_STM32 == 1
#include "ulp/sys.h"
#include "stm32f10x.h"
#endif

#if CONFIG_CPU_STM32L4XX == 1
#include "ulp/sys.h"
#include "stm32l4xx_ll_spi.h"
#endif

#define CONFIG_IRQ433 1
#define CONFIG_NOCRC 1
//#define CONFIG_SWCRC 1
//#define CONFIG_HWCRC 1
#define CONFIG_EMULATE_SPI3W 0
#define CONFIG_GIO2_AS_VPOAK 0 //do not turn on, has problem
#define A7139_CRYSTAL_MHZ 12.8

static a7139_mode_t a7139_mode = A7139_MODE_INVALID;
static float a7139_mhz; //for debug use
static uint32_t a7139_addr; //for debug use

// !!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!
//                                   NOTE                                    !!
// !!         THIS CONFIG TABLE ONLY USE ON RF CRYSTAL = 12.8MHz             !!
// !!         433.301MHz, 10kbps(IFBW = 50KHz, Fdev = 18.75KHz)              !!
// !!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!
const uint16_t A7139Config[16] = {
	/*SYSTEMCLOCK_REG
	Fmsck = 12.8M, DMOS=1
	Fcsck = Fmsck/(CSC+1)=3.2M, CSC=3
	SDR   = Fcsck/rate/64-1
	*/
	0x1221,		//SYSTEM CLOCK register,
	0x0A21,		//PLL1 register,
	0xDA05,		//PLL2 register,    433.301MHz
	0x0000,		//PLL3 register,
	0x0A20,		//PLL4 register,
	0x0024,		//PLL5 register,
	0x0000,		//PLL6 register,
	0x0001,		//CRYSTAL register,
	0x0000,		//PAGEA,
	0x0000,		//PAGEB,
	0x18D4,		//RX1 register, 	IFBW=100KHz, (ETH=1  ID code error bit tolerance 1bit)
	0x7009,		//RX2 register, 	by preamble
	0x4400,		//ADC register,
	0x0800,		//PIN CONTROL register,		Use Strobe CMD
#if 0 //??? CONFIG_HWCRC == 1
	0x4845 | (1 << 15),		//CALIBRATION register, | MSCRC
#else
	0x4845,		//CALIBRATION register,
#endif
	0x20C0		//MODE CONTROL register, 	Use FIFO mode
};

const uint16_t A7139Config_PageA[16] = {
	0xF706,		//TX1 register, 	Fdev = 37.5kHz
	0x0000,		//WOR1 register,
	0xF800,		//WOR2 register,
	0x1107,		//RFI register, 	Enable Tx Ramp up/down
	0x8170,		//PM register,		CST=1
	0x0201,		//RTH register,
	0x400F,		//AGC1 register,
	0x2AC0,		//AGC2 register,
#if CONFIG_EMULATE_SPI3W == 1
	0x0041,     //GIO register      GIO1->WTR GIO2->WTR
#else
	0x0059,     //GIO register      GIO1->SDO GIO2->WTR
#endif
	0xD281,		//CKO register
	0x0004,		//VCB register,
	0x0A21,		//CHG1 register, 	430MHz
	0x0022,		//CHG2 register, 	435MHz
	0x003F,		//FIFO register, 	FEP=63+1=64bytes
#if CONFIG_HWCRC == 1
	0x1507 | (1 << 3), //Preamble=4bytes, ID=4bytes | CRCS
#else
	0x1507,		//CODE register, 	Preamble=4bytes, ID=4bytes
#endif
	0x0000		//WCAL register,
};

const uint16_t A7139Config_PageB[5] = {
	0x0337,		//TX2 register,
	0x8400,		//IF1 register, 	Enable Auto-IF, IF=200KHz
	0x0000,		//IF2 register,
	0x0000,		//ACK register,
	0x0000		//ART register,
};

//===================================================================================
// A7139 register address
//===================================================================================
#define SYSTEMCLOCK_REG 	0x00
#define PLL1_REG 			0x01
#define PLL2_REG 			0x02
#define PLL3_REG 			0x03
#define PLL4_REG			0x04
#define PLL5_REG			0x05
#define PLL6_REG			0x06
#define CRYSTAL_REG			0x07
#define PAGEA_REG	  		0x08
#define PAGEB_REG			0x09
#define RX1_REG  			0x0A
#define RX2_REG  			0x0B
#define ADC_REG  			0x0C
#define PIN_REG 			0x0D
#define CALIBRATION_REG  	0x0E
#define MODE_REG  			0x0F

//PAGEA
#define TX1_PAGEA           0x00
#define WOR1_PAGEA          0x01
#define WOR2_PAGEA          0x02
#define RFI_PAGEA           0x03
#define PM_PAGEA            0x04
#define RTH_PAGEA           0x05
#define AGC1_PAGEA          0x06
#define AGC2_PAGEA          0x07
#define GIO_PAGEA           0x08
#define CKO_PAGEA           0x09
#define VCB_PAGEA           0x0A
#define CHG1_PAGEA          0x0B
#define CHG2_PAGEA          0x0C
#define FIFO_PAGEA			0x0D
#define CODE_PAGEA			0x0E
#define WCAL_PAGEA			0x0F

//PAGEB
#define TX2_PAGEB			0x00
#define	IF1_PAGEB			0x01
#define IF2_PAGEB			0x02
#define	ACK_PAGEB			0x03
#define	ART_PAGEB			0x04

//===================================================================================
// A7139 strobe command
//===================================================================================
#define CMD_SLEEP		0x10	//0001,0000	SLEEP mode
#define CMD_IDLE		0x12	//0001,0010	IDLE mode
#define CMD_STBY		0x14	//0001,0100	Standby mode
#define CMD_PLL			0x16	//0001,0110	PLL mode
#define CMD_RX			0x18	//0001,1000	RX mode
#define CMD_TX			0x1A	//0001,1010	TX mode
#define CMD_DEEP_SLEEP_HI_IMPEDANCE		0x1C	//0001,1100 Deep Sleep mode(tri-state)
#define CMD_DEEP_SLEEP_PULL_HIGH		0x1F	//0001,1111 Deep Sleep mode(pull-high)

//===================================================================================
// A7139 command
//===================================================================================
#define CMD_Reg_W		0x00	//000x,xxxx	control register write
#define CMD_Reg_R		0x80	//100x,xxxx	control register read
#define CMD_ID_W		0x20	//001x,xxxx	ID write
#define CMD_ID_R		0xA0	//101x,xxxx	ID Read
#define CMD_FIFO_W		0x40	//010x,xxxx	TX FIFO Write
#define CMD_FIFO_R		0xC0	//110x,xxxx	RX FIFO Read
#define CMD_RF_RST		0x70	//x111,xxxx	RF reset
#define CMD_TFR			0x60	//0110,xxxx	TX FIFO address pointrt reset
#define CMD_RFR			0xE0	//1110,xxxx	RX FIFO address pointer reset

#if CONFIG_CPU_STM32L4XX == 1
/*pinmap
PA03 A7139_GIO2/WTR(PIN5)
PA04 SPI1_CSEL/A7139_CS(PIN1)
PA05 SPI1_SCLK/A7139_CK(PIN2)
PA06 SPI1_MISO/A7139_GIO1/SDO(PIN4)
PA07 SPI1_MOSI/A7139_SDIO(PIN3)
*/

//SPI1
GPIO_DECLARE_AF5(GPIO_AFPP, PA07, A7139_MOSI)
GPIO_DECLARE_AF5(GPIO_AFIN, PA06, A7139_MISO)
GPIO_DECLARE_AF5(GPIO_AFPP, PA05, A7139_SCLK)

#define CS_SET_H() do {GPIOA->BSRR = 1 << 4;} while(0)
#define CS_SET_L() do {GPIOA->BRR  = 1 << 4;} while(0)
GPIO_DECLARE(GPIO_PP1, PA04, A7139_CS)

#define GIO2_GET() ((GPIOA->IDR & (1 << 3)) ? 1 : 0)
#if CONFIG_IRQ433 == 1
GPIO_DECLARE(GPIO_QPU, PA03, A7139_WTR) //GIO2
#else
GPIO_DECLARE(GPIO_DIN, PA03, A7139_WTR) //GIO2
#endif

#if CONFIG_EMULATE_SPI3W == 1
#define SCK_SET_H() do {GPIOA->BSRR = 1 << 5;} while(0)
#define SCK_SET_L() do {GPIOA->BRR  = 1 << 5;} while(0)
GPIO_DECLARE(GPIO_PP0, PA05, A7139_SCK)

#define DIO_SET_H() do {GPIOA->BSRR = 1 << 7;} while(0)
#define DIO_SET_L() do {GPIOA->BRR  = 1 << 7;} while(0)
#define DIO_GET() ((GPIOA->IDR & (1 << 7)) ? 1 : 0)
GPIO_DECLARE(GPIO_OD0, PA07, A7139_DIO)

#define GIO1_GET() ((GPIOA->IDR & (1 << 6)) ? 1 : 0)
GPIO_DECLARE(GPIO_DIN, PA06, A7139_GIO1) //WTR
#endif

#endif

void a7139_bus_init(void)
{
	spi_cfg_t spi_cfg = SPI_CFG_DEF;
	spi_cfg.cpol = 0;
	spi_cfg.cpha = 0;
	spi_cfg.bits = 8;
	spi_cfg.bseq = 1;
	spi_cfg.freq = 10000000;

#if CONFIG_CPU_STM32L4XX == 1
#if CONFIG_EMULATE_SPI3W == 1
#else
	spi1.init(&spi_cfg);
#endif
#endif

#if CONFIG_IRQ433
	LL_EXTI_ClearFlag_0_31(LL_EXTI_LINE_3);
	NVIC_ClearPendingIRQ(EXTI3_IRQn);
	NVIC_EnableIRQ(EXTI3_IRQn);
#endif
}

void a7139_bus_halt(void)
{
	CS_SET_H();
	//spi1.on_halt_enter();
#if CONFIG_IRQ433
	LL_EXTI_ClearFlag_0_31(LL_EXTI_LINE_3);
	NVIC_DisableIRQ(EXTI3_IRQn);
	NVIC_ClearPendingIRQ(EXTI3_IRQn);
#endif
}

#if CONFIG_CPU_STM32 == 1
static inline uint8_t SPI_RREG(void) {
	SPI1->DR = 0x00;
	while (SPI_I2S_GetFlagStatus(SPI1, SPI_I2S_FLAG_RXNE) == RESET);
	return SPI1->DR;
}

static inline uint8_t SPI_WREG(uint8_t val) {
	SPI1->DR = val;
	while (SPI_I2S_GetFlagStatus(SPI1, SPI_I2S_FLAG_RXNE) == RESET);
	return SPI1->DR;
}
#endif

#if CONFIG_CPU_STM32L4XX == 1
static inline uint8_t SPI_RECV(void) {
#if CONFIG_EMULATE_SPI3W == 1
	uint8_t val = 0;
	for(int i = 0; i < 8; i ++) {
		//udelay(10);
		val <<= 1;
		val |= DIO_GET();
		SCK_SET_H();
		SCK_SET_L();
	}
	return val;
#else
	*((__IO uint8_t *)&SPI1->DR) = 0x00;
	while(LL_SPI_IsActiveFlag_RXNE(SPI1) == 0);
	return SPI1->DR;
#endif
}

static inline uint8_t SPI_SEND(uint8_t val) {
#if CONFIG_EMULATE_SPI3W == 1
	for(int i = 0; i < 8; i ++) {
		if(val & 0x80) { DIO_SET_H(); udelay(10); } //high level@OD type output needs delay
		else DIO_SET_L();
		SCK_SET_H();
		SCK_SET_L();
		val <<= 1;
	}

	//avoid level conflict
	DIO_SET_H();
#else
	//SPI1->DR = val; //!!!fuck ST, this reg is 16bit, but 32bit in ST library
	*((__IO uint8_t *)&SPI1->DR) = val;
	while(LL_SPI_IsActiveFlag_RXNE(SPI1) == 0);
	return SPI1->DR;
#endif
}
#endif

static void StrobeCMD(uint8_t cmd)
{
	CS_SET_L();
	SPI_SEND(cmd);
	CS_SET_H();
}

static void A7139_WriteReg(char reg, uint16_t value)
{
	CS_SET_L();
	SPI_SEND(CMD_Reg_W | reg);
	SPI_SEND(value >> 8);
	SPI_SEND(value);
	CS_SET_H();
}

static uint16_t A7139_ReadReg(char reg)
{
	CS_SET_L();
	SPI_SEND(CMD_Reg_R | reg);
	uint16_t msb = SPI_RECV();
	uint16_t lsb = SPI_RECV();
	CS_SET_H();
	uint16_t value = (msb << 8) | lsb;
	return value;
}

static void A7139_WritePageA(uint8_t address, uint16_t dataWord)
{
	uint16_t tmp = address;
	tmp = ((tmp << 12) | A7139Config[CRYSTAL_REG]);
	A7139_WriteReg(CRYSTAL_REG, tmp);
	A7139_WriteReg(PAGEA_REG, dataWord);
}

static uint16_t A7139_ReadPageA(uint8_t address)
{
	uint16_t tmp = address;
	tmp = ((tmp << 12) | A7139Config[CRYSTAL_REG]);
	A7139_WriteReg(CRYSTAL_REG, tmp);
	return A7139_ReadReg(PAGEA_REG);
}

static void A7139_WritePageB(uint8_t address, uint16_t dataWord)
{
	uint16_t tmp = address;
	tmp = ((tmp << 7) | A7139Config[CRYSTAL_REG]);
	A7139_WriteReg(CRYSTAL_REG, tmp);
	A7139_WriteReg(PAGEB_REG, dataWord);
}

void A7139_WriteID(uint32_t id)
{
	uint8_t *pbuf = (uint8_t *) &id;

	CS_SET_L();
	SPI_SEND(CMD_ID_W);
	for(int i = 3; i >= 0; i --) SPI_SEND(pbuf[i]);
	CS_SET_H();
}

static uint32_t A7139_ReadID(void)
{
	uint32_t id = 0;
	uint8_t *pbuf = (uint8_t *) &id;

	CS_SET_L();
	SPI_SEND(CMD_ID_R);
	for(int i = 3; i >= 0; i --) pbuf[i] = SPI_RECV();
	CS_SET_H();
	return id;
}

static void A7139_Cal(void)
{
	uint16_t tmp;
	uint8_t  fbcf,vbcf,vccf;

	//VCC & IF calibration
	A7139_WriteReg(MODE_REG, (A7139Config[MODE_REG] | 0x0802));
	do {
		tmp = A7139_ReadReg(MODE_REG);
	} while(tmp & 0x0802);

	//check fbcf
	tmp = A7139_ReadReg(CALIBRATION_REG);
	fbcf = (tmp>>4) & 0x01;
	if(fbcf) {
		sys_assert(1 == 0);
	}

	//check vccf
	tmp = A7139_ReadPageA(VCB_PAGEA);
	vccf = (tmp>>4) & 0x01;
	if(vccf) {
		sys_assert(1 == 0);
	}

	//RSSI Calibration procedure
	A7139_WriteReg(ADC_REG, 0x4C00);//set ADC average=64
	A7139_WritePageA(WOR2_PAGEA, 0xF800);//set RSSC_D=40us and RS_DLY=80us
	A7139_WritePageA(TX1_PAGEA, A7139Config_PageA[TX1_PAGEA] | 0xE000);//set RC_DLY=1.5ms
	A7139_WriteReg(MODE_REG, (A7139Config[MODE_REG] | 0x1000));//RSSI Calibration
	do {
		tmp = A7139_ReadReg(MODE_REG);
	} while(tmp & 0x1000);

	A7139_WriteReg(ADC_REG, A7139Config[ADC_REG]);
	A7139_WritePageA(WOR2_PAGEA, A7139Config_PageA[WOR2_PAGEA]);
	A7139_WritePageA(TX1_PAGEA, A7139Config_PageA[TX1_PAGEA]);

	//VCO calibration procedure
	A7139_WriteReg(PLL1_REG, 0x0A21);
	A7139_WriteReg(PLL2_REG, 0xDA05);
	A7139_WriteReg(MODE_REG, (A7139Config[MODE_REG] | 0x0004));//vco calibration
	do {
		tmp = A7139_ReadReg(MODE_REG);
		tmp &= 0x0004;
	} while (tmp);

	//check vbcf
	tmp = A7139_ReadReg(CALIBRATION_REG);
	vbcf = (tmp >>8) & 0x01;
	if (vbcf) {
		sys_assert(1 == 0);
	}
}

void a7139_init(void)
{
	a7139_bus_init();
	StrobeCMD(CMD_RF_RST);
	udelay(10000);

	//register init
	for(int i = 0; i < 16; i ++) A7139_WriteReg  (i, A7139Config[i]);
	for(int i = 0; i < 16; i ++) A7139_WritePageA(i, A7139Config_PageA[i]);
	for(int i = 0; i <  5; i ++) A7139_WritePageB(i, A7139Config_PageB[i]);
	udelay(2000); //for crystal stabilized

#if CONFIG_EMULATE_SPI3W == 1
	{
		uint16_t gio_cfg = A7139Config_PageA[GIO_PAGEA];
		gio_cfg = 0x0041; //GIO register      GIO1->WTR GIO2->WTR
		A7139_WritePageA(GIO_PAGEA, gio_cfg);
	}
#endif

#if CONFIG_GIO2_AS_VPOAK == 1
	#define GIO2_SEL (0x0f << 8)
	#define GIO2_INV (0x01 << 7)
	#define GIO2_OEN (0x01 << 6)

	#define GIO2_SEL_WTR    (0x00 << 8)
	#define GIO2_SEL_VPOAK  (0x0C << 8)
	{
		uint16_t gio_cfg = A7139Config_PageA[GIO_PAGEA];
		gio_cfg &= ~(GIO2_SEL | GIO2_INV | GIO2_OEN);
		gio_cfg |=  GIO2_OEN | GIO2_SEL_VPOAK;
		A7139_WritePageA(GIO_PAGEA, gio_cfg);
	}

	#define ACK_DEF 0x1806
	#define ACK_VKM_MODE_EVENT (0 << 7) //VPOAK = pulse mode
	#define ACK_VKM_MODE_PULSE (1 << 7) //VPOAK = pulse mode
	#define ACK_VPM_10US (0 << 6)
	#define ACK_VPM_30US (1 << 6)
	#define ACK_ARTMS_RANDOM_INTERVAL (0 << 5)
	#define ACK_ARTMS_FIXED_INTERVAL (1 << 5)
	#define ACK_ARC(n) ((n & 0x0f) << 1)
	#define ACK_EARKS_Y (1 << 0)
	#define ACK_EARKS_N (0 << 0)

	uint16_t ack_cfg = ACK_DEF;
	ack_cfg |= ACK_VKM_MODE_EVENT;
	ack_cfg |= ACK_ARTMS_RANDOM_INTERVAL;
	ack_cfg |= ACK_ARC(3);
	ack_cfg |= ACK_EARKS_N;
	A7139_WritePageB(ACK_PAGEB, ack_cfg);
#endif

	//self diag(must after reg init!)
	uint32_t id_r = 0, id_w = 0x5475C52A;
	A7139_WriteID(id_w);
	id_r = A7139_ReadID();
	if(id_r != id_w) {
		sys_assert(1 == 0); //pls check spi hw connection
	}

	//self diag pageA read and write
	A7139_WritePageA(CHG2_PAGEA, A7139Config_PageA[CHG2_PAGEA]);
	uint16_t regv = A7139_ReadPageA(CHG2_PAGEA);
	sys_assert(regv == A7139Config_PageA[CHG2_PAGEA]);

	A7139_Cal();
	StrobeCMD(CMD_STBY);
	a7139_config_mode(A7139_MODE_IDL);
	a7139_config_freq(433.301, A7139_KPS_100);
	a7139_config_power(A7139_DBM_MAX);
	a7139_config_addr(id_w);

#if CONFIG_CPU_STM32L4XX == 1
#if CONFIG_IRQ433 == 1
	//PB05 A7139_WTR#0
	LL_EXTI_ClearFlag_0_31(LL_EXTI_LINE_3);
	NVIC_ClearPendingIRQ(EXTI3_IRQn); //!!!must, or IRQ still happens
	NVIC_EnableIRQ(EXTI3_IRQn);
#endif
#endif
}

//range: 433.301MHz~434.201MHz
void a7139_config_freq(float mhz, a7139_kps_t kbps)
{
	sys_assert(a7139_mode == A7139_MODE_IDL);
	{
		float divide = mhz / A7139_CRYSTAL_MHZ;
		uint16_t trunc = (uint16_t) divide;
		uint16_t fract = (uint16_t)((divide - trunc) * (1 << 16));
		A7139_WriteReg(PLL1_REG, 0x0A00 | trunc);
		A7139_WriteReg(PLL2_REG, fract);
		a7139_mhz = mhz;
	}

	/*
	RX1_REG
	0001 1000 1101 0100 <==== 0x18D4
	    ETH0_/ |||  \\____IFBW1..0    [00]  50KHZ(<50kbps)     [01] 100KHZ( 50-100kbps)
	  DMOS=1 _/  \\__ DMG1..0         [10] 150KHz(100-150kbps) [11] 250KHz(150~250kbps)

	TX1_PAGEA
	1111 0111 0000 1000 <==== 0xF708
	   |  |||  \\\\_\\\\_ FD7..0 TX Frequency Deviation setting
	  TME  \\\_ FDP2..0 Frequency Deviation Exponential Coefficient setting
	Fpfd = Fxtal / (RFC[3:0] + 1) PLL reference input freq(RFC @ PLL6_REG)
	     = 12.8MHz / (0000 + 1) = 12.8MHz

	0xF708 =>
	FDP[2:0] = 7
	FD [7:0] = 8
	Fdev = 2 * Fpfd * FD[7..0] * 2^FDP[2..0] / 2^19 TX Frequency Deviation
	     = 2 * 12.8Mhz * 8 * 2^7/2^19
		 = 50KHz

	0xF710 => 100KHz
	0xF708 => 50KHz
	0xF706 => 37.5KHZ
	0xF60A => 31.25KHZ
	0xF608 => 25KHZ
	0xF606 => 18.75KHZ
	0xF50A => 15.625KHZ
	0xF507 => 10.9375KHZ
	0xF505 => 7.8125KHZ

	SYSTEMCLOCK_REG
	0000 0000 0010 0001 <==== 0x0021
	//// ///| |||| | \\\__ CSC2:0
	SDR6:0  |  \\\\_\_____ GRC4:0
	       GRS

	Fmsck = CGS@CRYSTAL_REG.1 == 0 ? Xtal : internal CLK Generator
	      = 12.8MHz
	Fcsck = Fmsck / (CSC[2:0] + 1) clk for data clock and IF calibration clock
	      = 12.8Mhz / (1 + 1) = 6.4Mhz

	DMOS@RX1_REG.6 = 1
	datarate = 1/64 * Fcsck / (SDR[6:0] + 1)
	         = 1/64 * Fmsck / (CSC[2:0] + 1) / (SDR[6:0] + 1)
			 = 1/64 * 12.8MHz / (SDR[6:0] + 1) / (CSC[2:0] + 1)
	         = 1/64 * 12.8MHz / (0 + 1) / (1 + 1)
			 = 100kbps

	0x0021 => 100kbps(SDR=0, CSC=1) .. prefer
	0x0023 =>  50kbps(SDR=0, CSC=3) .. prefer
	0x0221 =>  50kbps(SDR=1, CSC=1)
	0x0223 =>  25kbps(SDR=1, CSC=3) .. prefer
	0x1221 =>  10kbps(SDR=9, CSC=1)
	0x0823 =>  10kbps(SDR=4, CSC=3) .. prefer
	0x1223 =>   5kbps(SDR=9, CSC=3) .. prefer
	0x6223 =>   1kbps(SDR=49,CSC=3) .. prefer
	*/

	//datarate = 200kbps / (csc + 1) / (sdr + 1)
	uint16_t csc, sdr;

	switch(kbps) {
	case A7139_KPS_CARRIER_ONLY:
		//send carrier only, for spectrum test purpose
		A7139_WritePageA(TX1_PAGEA, 0xE706); //modulation disable
		StrobeCMD(CMD_TX);
		break;
	case A7139_KPS_200:
		A7139_WriteReg(RX1_REG, 0x18DA);     //RX IFBW=[11] 250KHz(150~250kbps)
		//A7139_WritePageA(TX1_PAGEA, 0xF720); //TX FDEV=200KHz
		A7139_WritePageA(TX1_PAGEA, 0xF710); //TX FDEV=100KHz

		//datarate = 200kbps / (csc + 1) / (sdr + 1)
		csc = 0;
		sdr = 200 / kbps - 1;
		break;
	case A7139_KPS_066: //!!!IF CAL FAIL :(
		A7139_WriteReg(RX1_REG, 0x18D4);     //RX IFBW=[01]100KHZ(50~100kbps)
		A7139_WritePageA(TX1_PAGEA, 0xF706); //TX FDEV=37.5KHz

		//datarate = 200kbps / (csc + 1) / (sdr + 1)
		csc = 1 - 1;
		sdr = 200 / kbps - 1;
		break;

	case A7139_KPS_102:
		A7139_WriteReg(RX1_REG, 0x18DA);     //RX IFBW=[11] 250KHz(150~250kbps)
		A7139_WritePageA(TX1_PAGEA, 0xF710); //TX FDEV=100KHz

		//datarate = 200kbps / (csc + 1) / (sdr + 1)
		csc = 2 - 1;
		sdr = 100 / kbps - 1;
		break;
	case A7139_KPS_101:
		A7139_WriteReg(RX1_REG, 0x18D8);     //RX IFBW=[10] 150KHz(100-150kbps)
		A7139_WritePageA(TX1_PAGEA, 0xF70A); //TX FDEV=62.5KHz
		//A7139_WritePageA(TX1_PAGEA, 0xF708); //TX FDEV=50KHz

		//datarate = 200kbps / (csc + 1) / (sdr + 1)
		csc = 2 - 1;
		sdr = 100 / kbps - 1;
		break;
	default:
		A7139_WriteReg(RX1_REG, 0x18D4);     //RX IFBW=[01]100KHZ(50~100kbps)
		A7139_WritePageA(TX1_PAGEA, 0xF706); //TX FDEV=37.5KHz

		//datarate = 200kbps / (csc + 1) / (sdr + 1)
		csc = 2 - 1;
		sdr = 100 / kbps - 1;
		break;
	}

	A7139_WriteReg(SYSTEMCLOCK_REG, 0x0020 | (sdr << 9) | csc);
	A7139_Cal();
}

void a7139_config_power(a7139_dbm_t dbm)
{
	A7139_WritePageB(TX2_PAGEB, dbm);
}

void a7139_config_addr(uint32_t addr)
{
	a7139_addr = addr;
	A7139_WriteID(addr);
}

void a7139_flush(char fifo_mask)
{
	//FIFO address pointer reset
	if(fifo_mask & A7139_FIFO_TX) StrobeCMD(CMD_TFR);
	if(fifo_mask & A7139_FIFO_RX) StrobeCMD(CMD_RFR);
}

void a7139_send(const void *data, int bytes)
{
	/*
	uint16_t regv = A7139Config_PageA[FIFO_PAGEA];
	regv = (regv & 0xFF00) + bytes - 1;
	A7139_WritePageA(FIFO_PAGEA, regv); //set FIFO bytes
	*/
#if CONFIG_NOCRC == 1
	A7139_WritePageA(FIFO_PAGEA, bytes + 2 - 1);
	StrobeCMD(CMD_TFR); //flush txfifo

	//write (bytes + 1) data to txfifo
	CS_SET_L();
	SPI_SEND(CMD_FIFO_W);//send write fifo cmmmand
	SPI_SEND((uint8_t) bytes);
	SPI_SEND((uint8_t) bytes);
	const uint8_t *buffer = data;
	for(int i = 0; i < bytes; i ++) {
		SPI_SEND(buffer[i]);
	}
	CS_SET_H();
#endif
#if CONFIG_SWCRC == 1
	A7139_WritePageA(FIFO_PAGEA, bytes + 3 - 1);
	StrobeCMD(CMD_TFR); //flush txfifo

	//write (bytes + 1) data to txfifo
	CS_SET_L();
	SPI_SEND(CMD_FIFO_W);//send write fifo cmmmand
	SPI_SEND(bytes & 0xff);
	SPI_SEND(bytes & 0xff);
	const uint8_t *buffer = (const uint8_t *) data;
	uint8_t cksum = 0;
	for(int i = 0; i < bytes; i ++) {
		SPI_SEND(buffer[i]);
		cksum += buffer[i];
	}
	SPI_SEND(-cksum);
	CS_SET_H();
#endif
#if CONFIG_HWCRC == 1
	A7139_WritePageA(FIFO_PAGEA, bytes + 1 - 1);
	StrobeCMD(CMD_TFR); //flush txfifo

	//write (bytes + 1) data to txfifo
	CS_SET_L();
	SPI_SEND(CMD_FIFO_W);//send write fifo cmmmand
	SPI_SEND(bytes & 0xff);
	const uint8_t *buffer = (const uint8_t *) data;
	for(int i = 0; i < bytes; i ++) {
		SPI_SEND(buffer[i]);
	}
	CS_SET_H();
#endif

	//send ...
	StrobeCMD(CMD_TX);
}

void a7139_wait_until_last_frame_sent(void)
{
#if CONFIG_GIO2_AS_VPOAK == 1
	while(GIO2_GET() == 0);
	//StrobeCMD(CMD_STBY); //optional, any strobe cmd to clear VPOAK
#else
	udelay(50);
	while(GIO2_GET() == 1) {
		if(a7139_mode != A7139_MODE_PTX)
			break;
	}
#endif
}

int a7139_recv(void *data, int szbuf)
{
#if CONFIG_NOCRC == 1
	CS_SET_L();
	SPI_SEND(CMD_FIFO_R);//send read fifo command
	uint8_t *buffer = data;
	int bytes = 0;
	uint8_t bytes1 = SPI_RECV();
	uint8_t bytes2 = SPI_RECV();
	if((bytes1 == bytes2) && (bytes1 != 0)) {
		bytes = (bytes1 > szbuf) ? szbuf : bytes1;
		for(int i = 0; i < bytes; i ++) {
			uint8_t v = SPI_RECV();
			if(buffer) buffer[i] = v;
		}
	}
	CS_SET_H();
#endif
#if CONFIG_SWCRC == 1
	CS_SET_L();
	SPI_SEND(CMD_FIFO_R);//send read fifo command
	uint8_t *buffer = (uint8_t *) data;
	int bytes = 0;
	uint8_t bytes1 = SPI_RECV();
	uint8_t bytes2 = SPI_RECV();
	if((bytes1 == bytes2) && (bytes1 != 0)) {
		bytes = (bytes1 > szbuf) ? szbuf : bytes1;
		uint8_t cksum = 0;
		for(int i = 0; i < bytes; i ++) {
			uint8_t v = SPI_RECV();
			if(buffer) buffer[i] = v;
			cksum += v;
		}

		cksum += SPI_RECV();
		if(cksum != 0) bytes = 0;
	}
	CS_SET_H();
#endif
#if CONFIG_HWCRC == 1
	CS_SET_L();
	SPI_SEND(CMD_FIFO_R);//send read fifo command
	uint8_t *buffer = (uint8_t *) data;
	int bytes = SPI_RECV();
	bytes = (bytes > szbuf) ? szbuf : bytes;
	for(int i = 0; i < bytes; i ++) {
		uint8_t v = SPI_RECV();
		if(buffer) buffer[i] = v;
	}

#if CONFIG_HWCRC == 1
	uint16_t crc = SPI_RECV();
	crc <<= 8;
	crc |= SPI_RECV();
	uint16_t mode = A7139_ReadReg(MODE_REG);
	printf("CRC = 0x%02X, passed = %d ", crc, (mode & (1 << 9)) ? 0 : 1);
#endif

	CS_SET_H();
#endif

	return bytes;
}

//return npkts available
int a7139_poll(void/*char *rssi*/)
{
#if CONFIG_GIO2_AS_VPOAK == 1
	return GIO2_GET() ? 1 : 0;
#else
	return GIO2_GET() ? 0 : 1;
#endif
}

void a7139_config_mode(a7139_mode_t mode)
{
	a7139_mode = A7139_MODE_INVALID;
	switch(mode) {
	case A7139_MODE_IDL:
	case A7139_MODE_PTX:
		StrobeCMD(CMD_STBY); //0.45mA
		/*    ____________           _____
		GIO2              |_________|
		      ----PRX--><---PTX/IDL------------ ¡Ì
			  --------PRX--><---PTX/IDL------- ¡Á
			              ¡ü
						 IRQ
		note: as the graph shows, when IRQ occurs,
		a7139 is in PTX mode, then a7139_isr_on_tx_ds()
		will change mode back to PRX!
		so we must wait GIO2 == 0, then set mode to PTX
		*/
		while(GIO2_GET() == 1);
		break;
	case A7139_MODE_PRX:
		StrobeCMD(CMD_STBY);
		A7139_WritePageA(FIFO_PAGEA,0x003F); //FIFO len = 64bytes
		StrobeCMD(CMD_RFR); //reset rxfifo pointer
		StrobeCMD(CMD_RX); //0.45mA-2mA->8.5mA->3.8mA
		//while(GIO2_GET() == 0);
		break;
	case A7139_MODE_OFF:
		StrobeCMD(CMD_SLEEP); //1.5uA, 2mS wakeup
		break;
	}

	a7139_mode = mode;
}

#if CONFIG_IRQ433 == 1
__weak void a7139_isr_on_tx_ds(void) {
	a7139_config_mode(A7139_MODE_PRX);
	//while(a7139_poll()); //wait for WTR high
}

__weak void a7139_isr_on_rx_dr(void) {
	a7139_config_mode(A7139_MODE_PRX);
}

void EXTI3_IRQHandler(void)
{
#if CONFIG_SYS_LOWPOWER == 1
	sys_wake();
#endif
	uint32_t flag = LL_EXTI_ReadFlag_0_31(LL_EXTI_LINE_3);
	if(flag) {
		LL_EXTI_ClearFlag_0_31(LL_EXTI_LINE_3);
		if(a7139_mode == A7139_MODE_PRX) a7139_isr_on_rx_dr();
		if(a7139_mode == A7139_MODE_PTX) a7139_isr_on_tx_ds();
	}
}
#endif
