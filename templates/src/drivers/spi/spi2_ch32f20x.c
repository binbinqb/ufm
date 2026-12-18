/**
 *  \file spi1_stm32l4xx.c
 *  \brief
 *  2019-05-02 initial version by miaofng
 *  2022-03-13 port to hc32f460
 */

#include "ulp/sys.h"
#include "ulp/spi.h"

#include "ch32f20x_rcc.h"
#include "ch32f20x_spi.h"
#include "ch32f20x_dma.h"

#include <string.h>

#define SPIx SPI2
#define dma_ch_tx DMA1_Channel5 //conflict with UART1.rx_dma
#define dma_ch_rx DMA1_Channel4 //conflict with UART1.tx_dma

static spi_cfg_t spi_cfg;
static int spi_ioctl(int cmd, int arg);

static void spi_init(const spi_cfg_t *cfg)
{
	SPI_InitTypeDef SPI_InitStructure = {0};
	RCC_APB1PeriphClockCmd(RCC_APB1Periph_SPI2, ENABLE);

	memcpy(&spi_cfg, cfg, sizeof(spi_cfg));
	sys_assert((spi_cfg.bits == 8) || (spi_cfg.bits == 16));

	SPI_I2S_DeInit(SPIx);
	SPI_InitStructure.SPI_Direction = SPI_Direction_2Lines_FullDuplex;
	SPI_InitStructure.SPI_Mode = SPI_Mode_Master;
	SPI_InitStructure.SPI_DataSize = (spi_cfg.bits == 8) ? SPI_DataSize_8b : SPI_DataSize_16b;
	SPI_InitStructure.SPI_CPOL = spi_cfg.cpol ? SPI_CPOL_High  : SPI_CPOL_Low;
	SPI_InitStructure.SPI_CPHA = spi_cfg.cpha ? SPI_CPHA_2Edge : SPI_CPHA_1Edge;
	SPI_InitStructure.SPI_NSS = SPI_NSS_Soft;
	SPI_InitStructure.SPI_BaudRatePrescaler = SPI_BaudRatePrescaler_16; //default=pclk1(144MHz)/16=9MHz
	SPI_InitStructure.SPI_FirstBit = spi_cfg.bseq ? SPI_FirstBit_MSB : SPI_FirstBit_LSB;
	SPI_InitStructure.SPI_CRCPolynomial = 7;
	SPI_Init(SPIx, &SPI_InitStructure );
	SPI_Cmd(SPIx, ENABLE );

	if(spi_cfg.freq != 0) {
		spi_ioctl(SPI_IOCTL_SPEED, spi_cfg.freq);
	}
}

static int spi_send(int data)
{
	if(spi_cfg.bits <= 8) *((__IO uint8_t *)&SPIx->DATAR) = data;
	else SPIx->DATAR = data;

	while((SPIx->STATR & SPI_I2S_FLAG_TXE)  == 0);
	while((SPIx->STATR & SPI_I2S_FLAG_RXNE) == 0);

	data = SPIx->DATAR;
	return data;
}

static int spi_ioctl(int cmd, int arg)
{
	int ecode = -1;
	switch(cmd) {
	case SPI_IOCTL_SPEED:
		{
			int br, pclk;
			RCC_ClocksTypeDef RCC_ClocksStatus;

			RCC_GetClocksFreq(&RCC_ClocksStatus);
			pclk = RCC_ClocksStatus.PCLK1_Frequency;
			for(br = 0; br < 8; br ++) {
				uint32_t hz = pclk >> (br + 1);
				if(hz <= arg) break;
			}

			uint16_t tmpreg = SPIx->CTLR1;
			tmpreg &= ~0x0038; //0011 1000
			tmpreg |= br << 0x03;
			SPI_Cmd(SPIx, DISABLE);
			SPIx->CTLR1 = tmpreg;
			SPI_Cmd(SPIx, ENABLE);
		}
		break;
	default:
		sys_verify(1 == 0);
	}

	ecode = 0;
error:
	return ecode;
}

#if CONFIG_SPI_DMA == 1
static int spi_wbuf(const void *wbuf, void *rbuf, int nbytes)
{
	DMA_InitTypeDef DMA_InitStructure;
	uint32_t ntrans, pdata_type, mdata_type;
	int meminc = 1;
	if(nbytes < 0)  {
		meminc = 0;
		nbytes = - nbytes;
	}

	switch(spi_cfg.bits) {
	case 8:
		ntrans = nbytes;
		pdata_type = DMA_PeripheralDataSize_Byte;
		mdata_type = DMA_MemoryDataSize_Byte;
		break;
	case 16:
		ntrans = nbytes >> 1;
		pdata_type = DMA_PeripheralDataSize_HalfWord;
		mdata_type = DMA_MemoryDataSize_HalfWord;
		break;
	default:
		//stm32f10x spi only support 8bit/16bit mode
		sys_assert(1 == 0);
	}

	RCC_AHBPeriphClockCmd(RCC_AHBPeriph_DMA1, ENABLE);

	//setup tx dma
	if(wbuf) {
		DMA_Cmd(dma_ch_tx, DISABLE);
		SPI_I2S_DMACmd(SPIx, SPI_I2S_DMAReq_Tx, ENABLE);

		DMA_DeInit(dma_ch_tx);
		DMA_InitStructure.DMA_PeripheralBaseAddr = (unsigned)&SPIx->DATAR;
		DMA_InitStructure.DMA_MemoryBaseAddr = (unsigned) wbuf;
		DMA_InitStructure.DMA_DIR = DMA_DIR_PeripheralDST;
		DMA_InitStructure.DMA_BufferSize = ntrans;
		DMA_InitStructure.DMA_PeripheralInc = DMA_PeripheralInc_Disable;
		DMA_InitStructure.DMA_MemoryInc = meminc ? DMA_MemoryInc_Enable : DMA_MemoryInc_Disable;
		DMA_InitStructure.DMA_PeripheralDataSize = pdata_type;
		DMA_InitStructure.DMA_MemoryDataSize = mdata_type;
		DMA_InitStructure.DMA_Mode = DMA_Mode_Normal;
		DMA_InitStructure.DMA_Priority = DMA_Priority_VeryHigh;
		DMA_InitStructure.DMA_M2M = DMA_M2M_Disable;
		DMA_Init(dma_ch_tx, &DMA_InitStructure);
	}

	//setup rx dma
	if(rbuf) {
		DMA_Cmd(dma_ch_rx, DISABLE);
		SPI_I2S_DMACmd(SPIx, SPI_I2S_DMAReq_Rx, ENABLE);

		DMA_DeInit(dma_ch_rx);
		DMA_InitStructure.DMA_PeripheralBaseAddr = (unsigned)&SPIx->DATAR;
		DMA_InitStructure.DMA_MemoryBaseAddr = (unsigned) rbuf;
		DMA_InitStructure.DMA_DIR = DMA_DIR_PeripheralSRC;
		DMA_InitStructure.DMA_BufferSize = ntrans;
		DMA_InitStructure.DMA_PeripheralInc = DMA_PeripheralInc_Disable;
		DMA_InitStructure.DMA_MemoryInc = DMA_MemoryInc_Enable;
		DMA_InitStructure.DMA_PeripheralDataSize = pdata_type;
		DMA_InitStructure.DMA_MemoryDataSize = mdata_type;
		DMA_InitStructure.DMA_Mode = DMA_Mode_Normal;
		DMA_InitStructure.DMA_Priority = DMA_Priority_VeryHigh;
		DMA_InitStructure.DMA_M2M = DMA_M2M_Disable;
		DMA_Init(dma_ch_rx, &DMA_InitStructure);
	}

	if(wbuf) DMA_Cmd(dma_ch_tx, ENABLE);
	if(rbuf) DMA_Cmd(dma_ch_rx, ENABLE);
	return 0;
}

static int spi_poll(void)
{
	return DMA_GetCurrDataCounter(dma_ch_rx);
}
#endif

const spi_bus_t spi2 = {
	.init  = spi_init,
	.send  = spi_send,
	.ioctl = spi_ioctl,

#if CONFIG_SPI_DMA == 1
	.wbuf  = spi_wbuf,
	.poll  = spi_poll,
#endif
};
