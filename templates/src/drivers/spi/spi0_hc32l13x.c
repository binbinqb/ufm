/**
 *  2021-03-25 initial version by miaofng
 */
#include "ulp/sys.h"
#include "ulp/spi.h"
#include "spi.h"
#include "gpio.h"
#include "sysctrl.h"
#include "dmac.h"
#include "ddl.h"
#include "ulp/console.h"

#define SPIx M0P_SPI0
#define dma M0P_DMAC
#define dma_ch_tx DmaCh1
#define dma_ch_rx DmaCh0

static void spi_init(const spi_cfg_t *spi_cfg)
{
	stc_spi_cfg_t  SpiInitStruct;
	sys_assert(spi_cfg->bits == 8); //only support 8bit mode
	sys_assert(spi_cfg->freq <= 16000000); //max 16MHZ
	sys_assert(spi_cfg->bseq == 1); //always msb first

	int pclk = Sysctrl_GetPClkFreq();
	const en_spi_clk_div_t div_list[] = {
		SpiClkMskDiv2,
		SpiClkMskDiv4,
		SpiClkMskDiv8,
		SpiClkMskDiv16,
		SpiClkMskDiv32,
		SpiClkMskDiv64,
		SpiClkMskDiv128
	};

	int spi_clk;
	en_spi_clk_div_t div_option;
	for(int i = 0; i < sizeof(div_list) / sizeof(div_list[0]); i ++) {
		div_option = div_list[i];
		spi_clk = pclk >> (i + 1);
		if(spi_clk <= spi_cfg->freq)
			break;
	}

#if CONFIG_DRIVER_CONSOLE == 1
	printf("SPI0 = %10.6f MHz\n", spi_clk / 1e6);
#endif

	Sysctrl_SetPeripheralGate(SysctrlPeripheralSpi0,TRUE);
	SpiInitStruct.enSpiMode = SpiMskMaster;
	SpiInitStruct.enPclkDiv = div_option;
	SpiInitStruct.enCPHA    = spi_cfg->cpha ? SpiMskCphasecond : SpiMskCphafirst;
	SpiInitStruct.enCPOL    = spi_cfg->cpol ? SpiMskcpolhigh : SpiMskcpollow;
	Spi_Init(SPIx, &SpiInitStruct);
	Spi_SetCS(M0P_SPI0, FALSE);
}

static char spi_send(char data)
{
	//SPI1->DR = data;
	while(Spi_GetStatus(SPIx, SpiTxe) == FALSE);
	Spi_SendData(SPIx, data);
	//while(Spi_GetStatus(SPIx, SpiRxne) == FALSE);
	data = Spi_ReceiveData(SPIx);
	return data;
}

static void spi_csel(char high)
{
}

static int spi_wbuf(const char *wbuf, char *rbuf, int nbytes)
{
#ifdef CONFIG_SPI0_DMA
	stc_dma_cfg_t stcDmaCfg;
	DDL_ZERO_STRUCT(stcDmaCfg);
	Sysctrl_SetPeripheralGate(SysctrlPeripheralDma, TRUE);
	Dma_Enable();

	//setup rx dma
	if(rbuf) {
	}

	//setup tx dma
	if(wbuf) {
		Spi_FuncDisable(SPIx, SpiMskDmaTxEn);
		stcDmaCfg.u32SrcAddress = (uint32_t) wbuf;
		stcDmaCfg.u32DstAddress = (uint32_t) (&SPIx->DATA);
		stcDmaCfg.enSrcAddrReloadCtl = DmaMskSrcAddrReloadDisable;
		stcDmaCfg.enSrcBcTcReloadCtl = DmaMskBcTcReloadDisable;
		stcDmaCfg.enDestAddrReloadCtl = DmaMskDstAddrReloadDisable;
		stcDmaCfg.enTransferMode = DmaMskOneTransfer; //???
		stcDmaCfg.enDstAddrMode = DmaMskDstAddrFix;
		stcDmaCfg.enSrcAddrMode = DmaMskSrcAddrInc;
		stcDmaCfg.u16BlockSize = 1;
		stcDmaCfg.u16TransferCnt = nbytes;
		stcDmaCfg.enMode = DmaMskBlock;
		stcDmaCfg.enTransferWidth = DmaMsk8Bit;
		stcDmaCfg.enRequestNum = DmaSPI0TXTrig; //!!!
		stcDmaCfg.enPriority = DmaMskPriorityFix;
		Dma_InitChannel(dma_ch_tx, &stcDmaCfg);
		Dma_EnableChannel(dma_ch_tx);
		Spi_FuncEnable(SPIx, SpiMskDmaTxEn);
	}
#else
	//note: hc32l13x only support 8bit mode!!!
	char txdata = 0x00;
	char rxdata;
	for(int i = 0; i < nbytes; i ++) {
		if(wbuf) txdata = wbuf[i];
		rxdata = spi_send(txdata);
		if(rbuf) rbuf[i] = rxdata;
	}
#endif
	return 0;
}

static int spi_poll(void)
{
	return 0;
}

#if CONFIG_SPI_HALT == 1
static void on_halt_enter(void)
{
}
static void on_halt_exit(void)
{
}
#endif

const spi_bus_t spi0 = {
	.init = spi_init,
	.send = spi_send,
	.csel = spi_csel,
	.wbuf = spi_wbuf,
	.poll = spi_poll,
#if CONFIG_SPI_HALT == 1
	.on_halt_enter = on_halt_enter,
	.on_halt_exit = on_halt_exit,
#endif
};
