/**
 *  \file spi1_stm32l4xx.c
 *  \brief
 *  2019-05-02 initial version by miaofng
 *  2022-03-13 port to hc32f460
 */

#include "ulp/sys.h"
#include "ulp/spi.h"
#include "hc32_ddl.h"

#define SPIx M4_SPI4
//static uint8_t spi_bits = 0;

static int spi_ioctl(int cmd, int arg);
static void spi_init(const spi_cfg_t *spi_cfg)
{
	//spi_bits = spi_cfg->bits;
	stc_spi_init_t stcSpiInit;
	MEM_ZERO_STRUCT(stcSpiInit);
	PWC_Fcg1PeriphClockCmd(PWC_FCG1_PERIPH_SPI4, Enable);

	stcSpiInit.enClkDiv = SpiClkDiv8; //default = 100/8=12MHZ
	stcSpiInit.enFrameNumber = SpiFrameNumber1;

	{
		int bits_val = spi_cfg->bits - 4;
		switch(spi_cfg->bits) {
		case 20: bits_val = 13; break;
		case 24: bits_val = 14; break;
		case 32: bits_val = 15; break;
		default:
			sys_assert((spi_cfg->bits <= 16) && (spi_cfg->bits >= 4));
		}
		stcSpiInit.enDataLength = (en_spi_data_length_t) bits_val;
	}

	stcSpiInit.enFirstBitPosition = (spi_cfg->bseq) ? SpiFirstBitPositionMSB : SpiFirstBitPositionLSB;
	stcSpiInit.enSckPolarity = (spi_cfg->cpol) ? SpiSckIdleLevelHigh : SpiSckIdleLevelLow;
	stcSpiInit.enSckPhase = (spi_cfg->cpha) ? SpiSckOddChangeEvenSample : SpiSckOddSampleEvenChange;
	stcSpiInit.enReadBufferObject = SpiReadReceiverBuffer;
	stcSpiInit.enWorkMode = SpiWorkMode3Line;
	stcSpiInit.enTransMode = SpiTransFullDuplex;
	stcSpiInit.enCommAutoSuspendEn = Disable;
	stcSpiInit.enModeFaultErrorDetectEn = Disable;
	stcSpiInit.enParitySelfDetectEn = Disable;
	stcSpiInit.enParityEn = Disable;
	stcSpiInit.enParity = SpiParityEven;
	
	stcSpiInit.enMasterSlaveMode = SpiModeMaster;
	stcSpiInit.stcDelayConfig.enSsSetupDelayOption = SpiSsSetupDelayCustomValue;
	stcSpiInit.stcDelayConfig.enSsSetupDelayTime = SpiSsSetupDelaySck1;
	stcSpiInit.stcDelayConfig.enSsHoldDelayOption = SpiSsHoldDelayCustomValue;
	stcSpiInit.stcDelayConfig.enSsHoldDelayTime = SpiSsHoldDelaySck1;
	stcSpiInit.stcDelayConfig.enSsIntervalTimeOption = SpiSsIntervalCustomValue;
	stcSpiInit.stcDelayConfig.enSsIntervalTime = SpiSsIntervalSck6PlusPck2;
	stcSpiInit.stcSsConfig.enSsValidBit = SpiSsValidChannel0;
	stcSpiInit.stcSsConfig.enSs0Polarity = SpiSsLowValid;

	SPI_Init(SPIx, &stcSpiInit);
	SPI_Cmd(SPIx, Enable);

	if(spi_cfg -> freq != 0) {
		spi_ioctl(SPI_IOCTL_SPEED, spi_cfg -> freq);
	}
}

static int spi_send(int data)
{
	SPIx->DR = data;
	while(SPIx->SR_f.TDEF == 0); //tx buffer empty
	while(SPIx->SR_f.RDFF == 0); //rx buffer full
	return SPIx->DR;
}

static int spi_ioctl(int cmd, int arg)
{
	int ecode = -1;
	switch(cmd) {
	case SPI_IOCTL_SPEED:
		{
			stc_clk_freq_t clks;
			CLK_GetClockFreq(&clks);
			int pclk = clks.pclk1Freq; //not clk@apb2, refer to page 116 of ref manual
			int br, hz;
			for(br = 0; br < 8; br ++) {
				hz = pclk >> (br + 1);
				if(hz <= arg) break;
			}

			SPI_SetClockDiv(SPIx, (en_spi_clk_div_t) br);
		}
		break;
	default:
		sys_verify(1 == 0);
	}

	ecode = 0;
error:
	return ecode;
}

const spi_bus_t spi4 = {
	.init = spi_init,
	.send = spi_send,
	.ioctl = spi_ioctl,

#if CONFIG_SPI_HALT == 1
	.on_halt_enter = NULL,
	.on_halt_exit = NULL,
#endif
};

