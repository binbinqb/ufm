/*
*	miaofng@2021-06-26 initial version
*/

#include "ulp/sys.h"
#include "ulp/spi.h"
#include "stm32f1xx.h"
#include "stm32f1xx_ll_rcc.h"
#include "stm32f1xx_ll_bus.h"
#include "stm32f1xx_ll_spi.h"
#include "stm32f1xx_hal_spi.h"

#define SPIx SPI1
#define DMAx DMA1
#define dma_ch_tx LL_DMA_CHANNEL_3 //shared with UART3_RX
#define dma_ch_rx LL_DMA_CHANNEL_2 //shared with UART3_TX

static uint8_t spi_bits = 0;

static int spi_ioctl(int cmd, int arg);
static void spi_init(const spi_cfg_t *spi_cfg)
{
	LL_SPI_InitTypeDef SPI_InitStruct = {0};
	__HAL_RCC_SPI1_CLK_ENABLE();
	sys_assert((spi_cfg->bits == 8) || (spi_cfg->bits == 16));
	spi_bits = spi_cfg->bits;

	LL_SPI_DeInit(SPIx);
	SPI_InitStruct.TransferDirection = LL_SPI_FULL_DUPLEX;
	SPI_InitStruct.Mode = LL_SPI_MODE_MASTER;
	SPI_InitStruct.DataWidth = (spi_cfg->bits > 8) ? LL_SPI_DATAWIDTH_16BIT : LL_SPI_DATAWIDTH_8BIT;
	SPI_InitStruct.ClockPolarity = (spi_cfg->cpol) ? LL_SPI_POLARITY_HIGH : LL_SPI_POLARITY_LOW;
	SPI_InitStruct.ClockPhase = (spi_cfg->cpha) ? LL_SPI_PHASE_2EDGE : LL_SPI_PHASE_1EDGE;
	SPI_InitStruct.NSS = LL_SPI_NSS_SOFT;
	SPI_InitStruct.BaudRate = SPI_BAUDRATEPRESCALER_8; //default=pclk1(72MHz)/8=9MHz
	SPI_InitStruct.BitOrder = (spi_cfg->bseq) ? LL_SPI_MSB_FIRST : LL_SPI_LSB_FIRST;
	SPI_InitStruct.CRCCalculation = LL_SPI_CRCCALCULATION_DISABLE;
	SPI_InitStruct.CRCPoly = 7;
	LL_SPI_Init(SPIx, &SPI_InitStruct);
	LL_SPI_Enable(SPIx);

	if(spi_cfg -> freq != 0) {
		spi_ioctl(SPI_IOCTL_SPEED, spi_cfg -> freq);
	}
}

static int spi_send(int data)
{
	if(spi_bits <= 8) *((__IO uint8_t *)&SPIx->DR) = data;
	else SPIx->DR = data;

	while(LL_SPI_IsActiveFlag_TXE(SPIx) == 0);
	while(LL_SPI_IsActiveFlag_RXNE(SPIx) == 0);
	data = SPIx->DR;
	return data;
}

static int spi_ioctl(int cmd, int arg)
{
	int ecode = -1;
	switch(cmd) {
	case SPI_IOCTL_SPEED:
		{
			int br;
			int pclk = HAL_RCC_GetPCLK2Freq();
			for(br = 0; br < 8; br ++) {
				uint32_t hz = pclk >> (br + 1);
				if(hz <= arg) break;
			}

			MODIFY_REG(
				SPIx->CR1,
				SPI_CR1_BR_Msk,
				br << SPI_CR1_BR_Pos
			);
		}
		break;
	default:
		sys_verify(1 == 0);
	}

	ecode = 0;
error:
	return ecode;
}

#if CONFIG_SPI1_DMA == 1
static int spi_wbuf(const void *wbuf, void *rbuf, int nbytes)
{
	LL_DMA_InitTypeDef DMA_InitStructure;
	__HAL_RCC_DMA1_CLK_ENABLE();

	int ntrans, pdata_type, mdata_type;
	switch(spi_bits) {
	case 8:
		ntrans = nbytes;
		pdata_type = LL_DMA_PDATAALIGN_BYTE;
		mdata_type = LL_DMA_MDATAALIGN_BYTE;
		break;
	case 16:
		ntrans = nbytes >> 1;
		pdata_type = LL_DMA_PDATAALIGN_HALFWORD;
		mdata_type = LL_DMA_MDATAALIGN_HALFWORD;
		break;
	default:
		//stm32f10x spi only support 8bit/16bit mode
		sys_assert(1 == 0);
	}

	//setup rx dma
	if(rbuf) {
		sys_assert(1 == 0); //not implemented yet
	}

	//setup tx dma
	if(wbuf) {
		LL_DMA_DisableChannel(DMAx, dma_ch_tx);
		LL_DMA_DeInit(DMAx, dma_ch_tx);
		DMA_InitStructure.PeriphOrM2MSrcAddress = (int)(&SPIx->DR);
		DMA_InitStructure.MemoryOrM2MDstAddress = (uint32_t)p;
		DMA_InitStructure.Direction = LL_DMA_DIRECTION_MEMORY_TO_PERIPH;
		DMA_InitStructure.NbData = ntrans;
		DMA_InitStructure.PeriphOrM2MSrcIncMode = LL_DMA_PERIPH_NOINCREMENT;
		DMA_InitStructure.MemoryOrM2MDstIncMode = LL_DMA_MEMORY_INCREMENT;
		DMA_InitStructure.PeriphOrM2MSrcDataSize = pdata_type;
		DMA_InitStructure.MemoryOrM2MDstDataSize = mdata_type;
		DMA_InitStructure.Mode = LL_DMA_MODE_NORMAL;
		DMA_InitStructure.Priority = LL_DMA_PRIORITY_LOW;
		LL_DMA_Init(DMAx, dma_ch_tx, &DMA_InitStructure);
		LL_DMA_EnableChannel(DMAx, dma_ch_tx);
		LL_SPI_EnableDMAReq_TX(SPIx);
	}

	return 0;
}

static int spi_poll(void)
{
	return DMA_GetCurrDataCounter(dma_ch_tx);
}
#else
static int spi_wbuf(const void *wbuf, void *rbuf, int nbytes)
{
	int txdata = CONFIG_SPI_TXDAT_DUMMY;
	int rxdata;
	int ntrans;
	switch(spi_bits) {
	case 8:
		ntrans = nbytes;
		for(int i = 0; i < ntrans; i ++) {
			if(wbuf) txdata = *((uint8_t *) wbuf + i);
			rxdata = spi_send(txdata);
			if(rbuf) *((uint8_t *) rbuf + i) = rxdata;
		}
		break;
	case 16:
		ntrans = nbytes >> 1;
		for(int i = 0; i < ntrans; i ++) {
			if(wbuf) txdata = *((uint16_t *) wbuf + i);
			rxdata = spi_send(txdata);
			if(rbuf) *((uint16_t *) rbuf + i) = rxdata;
		}
		break;
	default:
		sys_assert(1 == 0);
	}

	return 0;
}

static int spi_poll(void)
{
	/*without DMA, spi_wbuf() will be blocked until all data be sent
	so spi_poll should always return 0*/
	return 0;
}
#endif

const spi_bus_t spi1 = {
	.init = spi_init,
	.send = spi_send,
	.ioctl = spi_ioctl,

	.wbuf = spi_wbuf,
	.poll = spi_poll,
};
