/*
 * CVM0146 I2C0 driver (classic 7bit master, polling)
 *
 * The ULP i2c_bus_t chip argument is the 8bit write address (bit0 = 0),
 * e.g. 0xA0 for an AT24Cxx EEPROM. The hardware target address register
 * wants the 7bit address, so it is shifted right by one.
 *
 * Only one I2C controller (I2C0) exists on CVM0146.
 */

#include "ulp/sys.h"
#include "ulp/i2c.h"

#define I2C_TIMEOUT 100

static I2cDrv_InitCfgType i2c_cfg;

static int i2c_aborted(I2cRegType *reg)
{
	return I2cReg_GetInterruptRawStatus(reg, I2C_INTR_STAT_TX_ABRT_MASK) ? 1 : 0;
}

/*
 * Wait until the previous transfer is finished, then program the target
 * address and re-enable the controller. I2C_TAR can only be written while
 * the module is disabled, which I2cDrv_SetConfig() handles for us.
 */
static void i2c_setup(uint8_t chip)
{
	I2cRegType *reg = cvm_mcu.i2cDrv0.reg;
	time_t deadline = time_get(I2C_TIMEOUT);

	while(I2cReg_GetICStatus(reg, I2C_STAUTS_MST_ACTIVITY_MASK)) {
		if(time_left(deadline) <= 0)
			break;
	}

	i2c_cfg.basicParameters.targetAddress = chip >> 1;
	I2cDrv_SetConfig(&cvm_mcu.i2cDrv0, &i2c_cfg);
}

static int init(uint32_t bps)
{
	if((bps == 0) || (bps > 1000000))
		return -1;

	ClockDrv_ModuleClkConfigType clock = {
		.gating = true, .source = CLOCKDRV_PLL, .div = 1
	};
	if(!ClockDrv_ConfigureClock(&cvm_mcu.clockDrv, CLOCKDRV_PLL_DIV2, &clock))
		return -1;
	clock.source = CLOCKDRV_PLL_DIV2;
	if(!ClockDrv_ConfigureClock(&cvm_mcu.clockDrv, CLOCKDRV_I2C, &clock))
		return -1;

	uint32_t freq = 0;
	if(!ClockDrv_GetFreq(&cvm_mcu.clockDrv, CLOCKDRV_I2C, &freq) || (freq == 0))
		return -1;

	I2cDrv_GetDefaultConfig(&i2c_cfg);
	i2c_cfg.basicParameters.busClockFreq = freq;
	i2c_cfg.basicParameters.sclFreq = bps;
	i2c_cfg.basicParameters.nodeMode = I2CDRV_NODE_MODE_AS_MASTER;
	i2c_cfg.basicParameters.addressMode = I2CDRV_ADDR_MODE_7BIT;
	i2c_cfg.basicParameters.restartBitEn = true;
	i2c_cfg.basicParameters.targetAddress = 0;
	i2c_cfg.basicParameters.speedMode = (bps <= 100000)
		? I2CDRV_SPEED_MODE_STANDARD_100KBIT
		: I2CDRV_SPEED_MODE_FAST_400KBIT_1000KBIT;

	I2cDrv_SetConfig(&cvm_mcu.i2cDrv0, &i2c_cfg);
	NVIC_DisableIRQ(I2C0_IRQn);
	return 0;
}

static void stop(void)
{
	I2cDrv_DeInit(&cvm_mcu.i2cDrv0);
}

/* address write phase + data write phase, all in write direction */
static int wbuf(uint8_t chip, uint32_t addr, uint8_t alen, const void *data, int len)
{
	I2cRegType *reg = cvm_mcu.i2cDrv0.reg;
	const uint8_t *buf = data;

	if(len < 0)
		return -1;
	if((alen == 0) && (len == 0))
		return 0;

	i2c_setup(chip);

	time_t deadline = time_get(I2C_TIMEOUT);
	int asent = 0;
	int dsend = 0;
	while((asent < alen) || (dsend < len)) {
		if(i2c_aborted(reg))
			goto error;
		if(!I2cReg_GetICStatus(reg, I2C_STAUTS_TFNF_MASK)) {
			if(time_left(deadline) <= 0)
				goto error;
			continue;
		}
		if(asent < alen) {
			int shift = (alen - asent - 1) * 8;
			I2cReg_SetDataAndCmd(reg, (uint8_t)(addr >> shift), false);
			asent ++;
		}
		else {
			I2cReg_SetDataAndCmd(reg, buf[dsend], false);
			dsend ++;
		}
	}

	/* an empty TX FIFO triggers STOP; wait until it is seen on the bus */
	while(!I2cReg_GetInterruptRawStatus(reg, I2C_INTR_STAT_STOP_DET_MASK)) {
		if(i2c_aborted(reg))
			goto error;
		if(time_left(deadline) <= 0)
			goto error;
	}
	if(i2c_aborted(reg))
		goto error;
	return 0;

error:
	return -1;
}

/* address write phase + repeated START + data read phase */
static int rbuf(uint8_t chip, uint32_t addr, uint8_t alen, void *data, int len)
{
	I2cRegType *reg = cvm_mcu.i2cDrv0.reg;
	uint8_t *buf = data;

	if(len < 0)
		return -1;
	if(len == 0)
		return 0;

	i2c_setup(chip);

	time_t deadline = time_get(I2C_TIMEOUT);
	int asent = 0;
	int rsent = 0;
	int rgot = 0;
	while(rgot < len) {
		if(i2c_aborted(reg))
			goto error;

		/* drain the RX FIFO first */
		while((I2cReg_GetRxFifoLevel(reg) > 0) && (rgot < len))
			buf[rgot ++] = (uint8_t)I2cReg_GetData(reg);

		if(I2cReg_GetICStatus(reg, I2C_STAUTS_TFNF_MASK)) {
			if(asent < alen) {
				int shift = (alen - asent - 1) * 8;
				I2cReg_SetDataAndCmd(reg, (uint8_t)(addr >> shift), false);
				asent ++;
			}
			else if((rsent < len) && ((rsent - rgot) < 8)) {
				/* keep the TX FIFO fed, but limit in-flight reads
				   so the 16-byte RX FIFO can not overflow */
				I2cReg_SetDataAndCmd(reg, 0, true);
				rsent ++;
			}
		}

		if(time_left(deadline) <= 0)
			goto error;
	}

	/* wait for the STOP condition of the read phase */
	while(!I2cReg_GetInterruptRawStatus(reg, I2C_INTR_STAT_STOP_DET_MASK)) {
		if(i2c_aborted(reg))
			goto error;
		if(time_left(deadline) <= 0)
			goto error;
	}
	if(i2c_aborted(reg))
		goto error;
	return 0;

error:
	return -1;
}

/* return 0 if the chip acknowledges its address, non-zero if it is busy */
static int poll(uint8_t chip)
{
	uint8_t dummy;

	/* a 1-byte read probe: ACK -> read succeeds, no ACK -> TX_ABRT */
	return rbuf(chip, 0, 0, &dummy, 1);
}

const i2c_bus_t i2c0 = {
	.init = init,
	.stop = stop,
	.poll = poll,
	.wbuf = wbuf,
	.rbuf = rbuf,
};
