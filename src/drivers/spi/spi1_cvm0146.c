#include "ulp/sys.h"
#include "ulp/spi.h"

/* GPIO chip select stays asserted across multiple 8-bit transfers. */
static int ready;

static void init(const spi_cfg_t *cfg)
{
	SpiDrv_InitCfgType c;
	uint32_t source_hz;
	ClockDrv_ModuleClkConfigType clk = {.gating = true, .source = CLOCKDRV_PLL_DIV2, .div = 1};
	ready = 0;
	if (!ClockDrv_GetFreq(&cvm_mcu.clockDrv, CLOCKDRV_PLL_DIV2, &source_hz) || !source_hz) {
		ClockDrv_ModuleClkConfigType pll = {.gating = true, .source = CLOCKDRV_PLL, .div = 1};
		if (!ClockDrv_ConfigureClock(&cvm_mcu.clockDrv, CLOCKDRV_PLL_DIV2, &pll))
			return;
	}
	if (!cfg || cfg->bits != 8 || !cfg->freq ||
	    !ClockDrv_ConfigureClock(&cvm_mcu.clockDrv, CLOCKDRV_SPI1, &clk))
		return;
	SpiDrv_GetDefaultConfig(&c);
	if (!ClockDrv_GetFreq(&cvm_mcu.clockDrv, CLOCKDRV_SPI1, &c.basicParameters.busClockFreq) ||
	    cfg->freq > c.basicParameters.busClockFreq / 2)
		return;
	c.basicParameters.isMasterNode = true;
	c.basicParameters.baudRate = cfg->freq;
	c.basicParameters.clockPhase = cfg->cpha;
	c.basicParameters.clockPolarity = cfg->cpol;
	c.basicParameters.dataShiftFirstBit = cfg->bseq ? SPIDRV_SHIFT_FIRST_BIT_MSB : SPIDRV_SHIFT_FIRST_BIT_LSB;
	SpiDrv_SetConfig(&cvm_mcu.spiDrv1, &c);
	ready = 1;
}

static int send(int data)
{
	SpiDrvType *spi = &cvm_mcu.spiDrv1;
	if (!ready || !SpiDrv_AsyncSingleFrameTransfer(spi, data, SPIDRV_FRAME_SIZE_BIT_TYPE_BYTE))
		return -1;
	time_t deadline = time_get(10);
	while (!SpiReg_GetRxFifoCounter(spi->reg)) {
		if (time_left(deadline) <= 0) {
			ready = 0;
			return -1;
		}
	}
	return SpiReg_GetRxFiFoData(spi->reg) & 0xff;
}

const spi_bus_t spi1 = {.init = init, .send = send};
