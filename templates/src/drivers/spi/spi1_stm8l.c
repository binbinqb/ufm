/**
 *  \file spi1_stm8l.c
 *  \brief
 *  2018-11-27 initial version by miaofng
 */
#include "sys.h"
#include "spi.h"

static void spi_init(const spi_cfg_t *spi_cfg)
{
	//default setting: br=0 => hz=sysclk/2=8MHz
	char br = 0;
	if(spi_cfg -> freq != 0) {
		br = 0;
		uint32_t sysclk = CLK_GetClockFreq();
		uint32_t hz = sysclk / (0x02 << br);
		for(br = 0; hz > spi_cfg -> freq; br ++) {
			hz = sysclk / (0x02 << br);
		}
	}

	SPI_BaudRatePrescaler_TypeDef SPI_BaudRatePrescaler = (SPI_BaudRatePrescaler_TypeDef)(br << 3);
	SPI_FirstBit_TypeDef SPI_FirstBit = (spi_cfg->bseq) ? SPI_FirstBit_MSB : SPI_FirstBit_LSB;
	SPI_CPOL_TypeDef SPI_CPOL = (spi_cfg->cpol) ? SPI_CPOL_High : SPI_CPOL_Low;;
	SPI_CPHA_TypeDef SPI_CPHA = (spi_cfg->cpha) ? SPI_CPHA_2Edge : SPI_CPHA_1Edge;

	/* pin map:	SPI1
		NSS		PB4
		SCK		PB5
		MOSI	PB6
		MISO	PB7
	*/
	GPIO_Init(GPIOB, GPIO_Pin_4, GPIO_Mode_Out_PP_High_Fast);
	GPIO_Init(GPIOB, GPIO_Pin_5, GPIO_Mode_Out_PP_High_Fast);
	GPIO_Init(GPIOB, GPIO_Pin_6, GPIO_Mode_Out_PP_High_Fast);
	GPIO_Init(GPIOB, GPIO_Pin_7, GPIO_Mode_In_PU_No_IT);

	//SPI_DeInit(SPI1);
	CLK_PeripheralClockConfig(CLK_Peripheral_SPI1, ENABLE);
	SPI_Init(
		SPI1,
		SPI_FirstBit,
		SPI_BaudRatePrescaler,
		SPI_Mode_Master,
		SPI_CPOL,
		SPI_CPHA,
		SPI_Direction_2Lines_FullDuplex,
		SPI_NSS_Soft,
		0x07
	);

	SPI_Cmd(SPI1, ENABLE);
}

static char spi_send(char data)
{
#if 1
	while (SPI_GetFlagStatus(SPI1, SPI_FLAG_TXE) == RESET);
	SPI_SendData(SPI1, data);
	while (SPI_GetFlagStatus(SPI1, SPI_FLAG_RXNE) == RESET);
	data = SPI_ReceiveData(SPI1);
#else
	SPI1->DR = data;
	while(SPI1->SR & 0x01 == 0);
	data = SPI1->DR;
#endif
	return data;
}

static void spi_csel(char high)
{
#if 0
	GPIO_WriteBit(GPIOB, GPIO_Pin_4, high ? SET : RESET);
#else
	if(high) GPIOB->ODR |= (1 << 4);
	else GPIOB->ODR &= ~(1 << 4);
#endif
}

const spi_bus_t spi1 = {
	.init = spi_init,
	.send = spi_send,
	.csel = spi_csel,
};
