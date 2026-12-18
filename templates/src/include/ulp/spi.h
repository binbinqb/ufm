/*
*	miaofng@2010 initial version
*/
#ifndef __SPI_H_
#define __SPI_H_

#include "ulp/config.h"

/*according to experiment, it is not necessary,
mcu already turn off spi clock and etc, also:
turn off spi leads to GPIO level not match issue,
this increase the current about 1.7mA*/
#define CONFIG_SPI_HALT 0
#define CONFIG_SPI_TXDAT_DUMMY 0

typedef struct {
	uint32_t cpol : 1; /*clock polarity, 0-> idle low level*/
	uint32_t cpha : 1; /*clock phase, 0-> tx/rx data valid at the first clk edge after cs active*/
	uint32_t bits : 6; /*bits of a frame, 1~32*/
	uint32_t bseq : 1; /*bit sequency, 0->lsb*/
	uint32_t freq;
} spi_cfg_t;

#define SPI_CFG_DEF { \
	.freq = 0, /*default spi bus freq*/ \
}

enum {
	SPI_IOCTL_SPEED,
	SPI_IOCTL_BITS,
};

typedef struct {
	void (*init)(const spi_cfg_t *cfg);
	int (*ioctl)(int cmd, int arg);

	/*para - data:
	it is 8bit if spi data width <= 8
	else it is 16bit */
	int (*send)(int data);

#if CONFIG_SPI_DMA == 1
	int (*wbuf)(const void *wbuf, void *rbuf, int nbytes);
	int (*poll)(void); //0 indicates tranfser finished
#endif

#if CONFIG_SPI_HALT == 1
	void (*on_halt_enter)(void);
	void (*on_halt_exit)(void);
#endif
} spi_bus_t;

extern const spi_bus_t spi0;
extern const spi_bus_t spi1;
extern const spi_bus_t spi2;

#endif /*__SPI_H_*/

