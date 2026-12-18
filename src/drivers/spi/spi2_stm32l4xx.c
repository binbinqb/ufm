/**
 *  \file spi2_stm32l4xx.c
 *  \brief
 *  2019-05-02 initial version by miaofng
 */
#include "ulp/sys.h"
#include "ulp/spi.h"

#if CONFIG_CPU_STM32L4XX == 1
#include "stm32l4xx_ll_spi.h"
#include "stm32l4xx_ll_rcc.h"
#include "stm32l4xx_ll_bus.h"
#endif

#if CONFIG_CPU_STM32G0XX == 1
#include "stm32g0xx_ll_spi.h"
#include "stm32g0xx_ll_rcc.h"
#include "stm32g0xx_ll_bus.h"
#include "stm32g0xx_ll_dma.h"

#if CONFIG_SPI_DMA == 1
	#define DMAx DMA1
	static int32_t dma_ch_tx;
#endif

#endif /*CONFIG_CPU_STM32G0XX == 1*/

#define SPIx SPI2
static uint8_t spi_bits = 0;

static int spi_ioctl(int cmd, int arg);
static void spi_init(const spi_cfg_t *spi_cfg)
{
	LL_SPI_InitTypeDef SPI_InitStruct = {0};
	LL_APB1_GRP1_EnableClock(LL_APB1_GRP1_PERIPH_SPI2);
	spi_bits = spi_cfg->bits;

	LL_SPI_DeInit(SPIx);
	SPI_InitStruct.TransferDirection = LL_SPI_FULL_DUPLEX;
	SPI_InitStruct.Mode = LL_SPI_MODE_MASTER;
	SPI_InitStruct.DataWidth = (spi_cfg->bits - 1) << 8; //LL_SPI_DATAWIDTH_8BIT;
	SPI_InitStruct.ClockPolarity = (spi_cfg->cpol) ? LL_SPI_POLARITY_HIGH : LL_SPI_POLARITY_LOW;
	SPI_InitStruct.ClockPhase = (spi_cfg->cpha) ? LL_SPI_PHASE_2EDGE : LL_SPI_PHASE_1EDGE;
	SPI_InitStruct.NSS = LL_SPI_NSS_SOFT;
	SPI_InitStruct.BaudRate = SPI_BAUDRATEPRESCALER_8; //default=pclk2/8=10MHz
	SPI_InitStruct.BitOrder = (spi_cfg->bseq) ? LL_SPI_MSB_FIRST : LL_SPI_LSB_FIRST;
	SPI_InitStruct.CRCCalculation = LL_SPI_CRCCALCULATION_DISABLE;
	SPI_InitStruct.CRCPoly = 7;
	LL_SPI_Init(SPIx, &SPI_InitStruct);
	LL_SPI_SetStandard(SPIx, LL_SPI_PROTOCOL_MOTOROLA);
	LL_SPI_DisableNSSPulseMgt(SPIx);
	if(spi_cfg->bits == 8) LL_SPI_SetRxFIFOThreshold(SPIx, LL_SPI_RX_FIFO_TH_QUARTER); //8bit mode
	else LL_SPI_SetRxFIFOThreshold(SPIx, LL_SPI_RX_FIFO_TH_HALF);
	LL_SPI_Enable(SPIx);

	if(spi_cfg -> freq != 0) {
		spi_ioctl(SPI_IOCTL_SPEED, spi_cfg -> freq);
	}

#if CONFIG_CPU_STM32G0XX == 1
	#if CONFIG_SPI2_DMA == 1
	{
		dma_ch_tx = sys_resource_malloc("DMA1", "SPI2_TX");
		sys_assert(dma_ch_tx >= 0);
		__HAL_RCC_DMA1_CLK_ENABLE();
	}
	#endif
#endif
}

/*
method1: SPIx->DR=data
method2: *((__IO uint8_t *)&SPIx->DR) = data;
according to experiment:
- method1: send 1time@spi=8bit, sclk=16 pulse
- method2: send 1time@spi=8bit, sclk=8 pulse
- method1: send 1time@spi=12bit, sclk=12 pulse
- method2: send 1time@spi=12bit, sclk=12 pulse
*/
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
			int pclk = HAL_RCC_GetPCLK1Freq();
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
	case SPI_IOCTL_BITS:
		{
			spi_bits = (uint8_t) arg;
			LL_SPI_SetDataWidth(SPIx, ((arg - 1) & 0x0F) << 8);
		}
		break;
	default:
		sys_verify(1 == 0);
	}

	ecode = 0;
error:
	return ecode;
}

#if CONFIG_SPI_HALT == 1
static void on_halt_enter(void)
{
	LL_SPI_Disable(SPIx);
	LL_APB1_GRP1_DisableClock(LL_APB1_GRP1_PERIPH_SPI2);
}
static void on_halt_exit(void)
{
	LL_APB1_GRP1_EnableClock(LL_APB1_GRP1_PERIPH_SPI2);
	LL_SPI_Enable(SPIx);
}
#endif

#if CONFIG_SPI_DMA == 1
#if CONFIG_CPU_STM32G0XX == 1
//static int spi_data_to_send;
static int spi_wbuf(const void *wbuf, void *rbuf, int nbytes)
{
	uint32_t ntrans, pdata_type, mdata_type;
	uint32_t dma_mode = LL_DMA_MODE_NORMAL;
	int meminc = 1;
	if(nbytes < 0)  {
		meminc = 0;
		nbytes = - nbytes;
	}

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
		/*
		if(wbuf == NULL) {
			spi_data_to_send = *(int *) rbuf;
			wbuf = &spi_data_to_send;
			dma_mode = LL_DMA_MODE_CIRCULAR;
		}
		else */
		sys_assert(1 == 0); //not implemented yet
	}

	//setup tx dma
	if(wbuf) {
		LL_DMA_InitTypeDef DMA_InitStructure;
		LL_DMA_DisableChannel(DMAx, dma_ch_tx);
		LL_DMA_DeInit(DMAx, dma_ch_tx);
		DMA_InitStructure.PeriphOrM2MSrcAddress = (int)(&SPIx->DR);
		DMA_InitStructure.MemoryOrM2MDstAddress = (uint32_t) wbuf;
		DMA_InitStructure.Direction = LL_DMA_DIRECTION_MEMORY_TO_PERIPH;
		DMA_InitStructure.NbData = ntrans;
		DMA_InitStructure.PeriphOrM2MSrcIncMode = LL_DMA_PERIPH_NOINCREMENT;
		DMA_InitStructure.MemoryOrM2MDstIncMode = \
			meminc ? LL_DMA_MEMORY_INCREMENT : LL_DMA_MEMORY_NOINCREMENT;
		DMA_InitStructure.PeriphOrM2MSrcDataSize = pdata_type;
		DMA_InitStructure.MemoryOrM2MDstDataSize = mdata_type;
		DMA_InitStructure.Mode = LL_DMA_MODE_NORMAL;
		DMA_InitStructure.Priority = LL_DMA_PRIORITY_LOW;
		DMA_InitStructure.PeriphRequest = LL_DMAMUX_REQ_SPI2_TX;
		LL_DMA_Init(DMAx, dma_ch_tx, &DMA_InitStructure);
		LL_DMA_EnableChannel(DMAx, dma_ch_tx);
		//enable spi dma_tx request
		LL_SPI_EnableDMAReq_TX(SPIx);
	}

	return 0;
}
#endif

//return remaining bytes to be transmitted
static int spi_poll(void)
{
	int trans_left = LL_DMA_GetDataLength(DMAx, dma_ch_tx);
	//if(!trans_left) LL_SPI_DisableDMAReq_TX(SPIx);
	return trans_left;
}
#endif

const spi_bus_t spi2 = {
	.init = spi_init,
	.send = spi_send,
	.ioctl = spi_ioctl,

#if CONFIG_SPI_HALT == 1
	.on_halt_enter = on_halt_enter,
	.on_halt_exit = on_halt_exit,
#endif

#if CONFIG_SPI_DMA == 1
	.wbuf = spi_wbuf,
	.poll = spi_poll,
#endif
};

