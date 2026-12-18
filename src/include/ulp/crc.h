#ifndef ULP_CRC_H
#define ULP_CRC_H

#include "ulp/config.h"
#include <stdint.h>
#include <stddef.h>

typedef enum {
	CRC16_XMODEM,       /* poly 1021, init 0000 */
	CRC16_CCITT_FALSE,  /* poly 1021, init FFFF */
	CRC32_ISO_HDLC,     /* reflected, init and xorout FFFFFFFF */
	CRC32_RAW,          /* reflected, init and xorout zero (cyg_crc32) */
	CRC_PROFILE_COUNT
} crc_profile_t;

typedef enum { CRC_AUTO, CRC_SOFTWARE, CRC_HARDWARE } crc_backend_t;

/* One complete message. Returns 0 on success, -1 on invalid input or
 * unavailable backend. AUTO uses software below 64 bytes or if HW is busy/off. */
int crc_compute(crc_profile_t profile, crc_backend_t backend,
		const void *data, size_t len, uint32_t *result);

#endif
