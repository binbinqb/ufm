#include "ulp/crc.h"
#include "common/crc.h"
#include <limits.h>

#if CONFIG_CRC_HW == 1 && CONFIG_CPU_CVM0146 == 1
int crc_cvm0146(crc_profile_t profile, const void *data, size_t len, uint32_t *result);
#endif

int crc_compute(crc_profile_t profile, crc_backend_t backend,
		const void *data, size_t len, uint32_t *result)
{
	if (!result || (!data && len) || len > INT_MAX ||
	    (unsigned)profile >= CRC_PROFILE_COUNT || (unsigned)backend > CRC_HARDWARE)
		return -1;
#if CONFIG_CRC_HW == 1 && CONFIG_CPU_CVM0146 == 1
	/* On the EVB, CRC32 setup costs more than a short table lookup. */
	if ((backend == CRC_HARDWARE || (backend == CRC_AUTO && len >= 64)) &&
	    !crc_cvm0146(profile, data, len, result))
		return 0;
#endif
	if (backend == CRC_HARDWARE)
		return -1;

	/* Legacy table functions take mutable pointers but only read the input. */
	unsigned char *p = (unsigned char *)data;
	switch (profile) {
	case CRC16_XMODEM: *result = cyg_crc16(p, len); break;
	case CRC16_CCITT_FALSE: *result = cyg_crc16_accumulate(0xffff, p, len); break;
	case CRC32_ISO_HDLC: *result = cyg_ether_crc32(p, len); break;
	case CRC32_RAW: *result = cyg_crc32(p, len); break;
	default: return -1;
	}
	return 0;
}
