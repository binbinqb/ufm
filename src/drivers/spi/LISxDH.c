/*
* 	miaofng@2019-01-23 initial version
*		LIS2DH12/LIS3DHTR, MEMS Accelerometer, integrate with 32-level FIFO
*		interface: spi, 10Mhz, 8bit, CPOL=1(sck idle high), CPHA=1(strobe at 2nd edge of sck), msb first
*/

#include "sys.h"
#include "spi.h"
#include "LISxDH.h"
#include "gpio.h"
#include "common/byteorder.h"

//LIS2DH12
#define OUT_TEMP_L 0x0C
#define OUT_TEMP_H 0x0D

//LIS3DHTR
#define OUT_ADC1_L 0x08
#define OUT_ADC1_H 0x09
#define OUT_ADC2_L 0x0A
#define OUT_ADC2_H 0x0B
#define OUT_ADC3_L 0x0C
#define OUT_ADC3_H 0x0D

//common
#define STATUS_REG_AUX 0x07
#define WHO_AM_I 0x0F
#define CTRL_REG0 0x1E
#define TEMP_CFG_REG 0x1F
#define CTRL_REG1 0x20
#define CTRL_REG2 0x21
#define CTRL_REG3 0x22
#define CTRL_REG4 0x23
#define CTRL_REG5 0x24
#define CTRL_REG6 0x25
#define REFERENCE 0x26
#define STATUS_REG 0x27
#define OUT_X_L 0x28
#define OUT_X_H 0x29
#define OUT_Y_L 0x2A
#define OUT_Y_H 0x2B
#define OUT_Z_L 0x2C
#define OUT_Z_H 0x2D
#define FIFO_CTRL_REG 0x2E
#define FIFO_SRC_REG 0x2F
#define INT1_CFG 0x30
#define INT1_SRC 0x31
#define INT1_THS 0x32
#define INT1_DURATION 0x33
#define INT2_CFG 0x34
#define INT2_SRC 0x35
#define INT2_THS 0x36
#define INT2_DURATION 0x37
#define CLICK_CFG 0x38
#define CLICK_SRC 0x39
#define CLICK_THS 0x3A
#define TIME_LIMIT 0x3B
#define TIME_LATENCY 0x3C
#define TIME_WINDOW 0x3D
#define ACT_THS 0x3E
#define ACT_DUR 0x3F

#define CS_SET(level)  gpio_set_h(chip->gpio_cs, level)
#define SPI_WREG(val)  chip->spi->send(val)
#define SPI_RREG()     chip->spi->send(0x00)
#define WREG(reg, val) lis_wreg(chip, reg, val)
#define RREG(reg)      lis_rreg(chip, reg)

static void lis_wreg(const lis_t *chip, char reg, char val)
{
	CS_SET(0);
	SPI_WREG(reg);
	SPI_WREG(val);
	CS_SET(1);
}

static char lis_rreg(const lis_t *chip, char reg)
{
	CS_SET(0);
	SPI_WREG(reg | (1 << 7));
	char val = SPI_RREG();
	CS_SET(1);
	return val;
}

/*
static int lis_rbuf(int cmd, char *buf, int payload_bytes, int szbuf)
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
*/

void lis_init_bus(const lis_t *chip)
{
	spi_cfg_t spi_cfg = SPI_CFG_DEF;
	spi_cfg.cpol = 1;
	spi_cfg.cpha = 1;
	spi_cfg.bits = 8;
	spi_cfg.bseq = 1;
	spi_cfg.freq = 10000000;
	chip->spi->init(&spi_cfg);
	CS_SET(1);
}

int lis_init(const lis_t *chip)
{
	lis_init_bus(chip);

	//self diag
	char val = RREG(WHO_AM_I);
	if(val != 0x33) {
		sys_assert(1 == 0); //pls check LISxDH spi hw connection
	}

	return 0;
}
