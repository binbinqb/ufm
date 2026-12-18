#include "ulp/sys.h"
#include "ulp/crc.h"
#include <string.h>

/* Only the claim needs an interrupt mask. An ISR using AUTO can fall back
 * to software without disturbing a foreground transfer. */
static volatile bool busy;

int crc_cvm0146(crc_profile_t profile, const void *data, size_t len, uint32_t *result)
{
	uint32_t mask = __get_PRIMASK();
	__disable_irq();
	bool taken = busy;
	busy = true;
	__set_PRIMASK(mask);
	if (taken)
		return -1;

	ClockDrv_ModuleClkConfigType clk = {.gating = true};
	if (!ClockDrv_ConfigureClock(&cvm_mcu.clockDrv, CLOCKDRV_CRC, &clk)) {
		busy = false;
		return -1;
	}
	bool wide = profile == CRC32_ISO_HDLC || profile == CRC32_RAW;
	CrcDrv_ConfigType cfg = {
		.crcWidth = wide ? CRCDRV_BITWIDTH_32 : CRCDRV_BITWIDTH_16,
		.polynomial = wide ? 0x04c11db7 : 0x1021,
		.seed = profile == CRC32_ISO_HDLC ? UINT32_MAX :
			(profile == CRC16_CCITT_FALSE ? 0xffff : 0),
		.writeTranspose = wide ? CRCDRV_TRANSPOSE_BITS_AND_BYTES : CRCDRV_TRANSPOSE_BYTES,
		.readTranspose = wide ? CRCDRV_TRANSPOSE_BITS_AND_BYTES : CRCDRV_TRANSPOSE_NONE,
		.complementChecksum = profile == CRC32_ISO_HDLC,
	};
	CrcDrvType *crc = &cvm_mcu.crcDrv;
	CrcDrv_Configure(crc, &cfg);
	CrcDrv_CrcReset(crc);
	const uint8_t *p = data;
	/* Little-endian words, byte reversal in hardware. memcpy permits
	 * unaligned input without reading beyond the supplied message. */
	while (len >= 4) {
		uint32_t word;
		memcpy(&word, p, sizeof(word));
		while (CrcReg_GetDataNumInFifo(crc->reg) >= 4) {}
		CrcReg_SetDataReg(crc->reg, word);
		p += 4;
		len -= 4;
	}
	if (len)
		CrcDrv_WriteData8(crc, p, len);
	*result = CrcDrv_GetCrcResult(crc);
	busy = false;
	return 0;
}
