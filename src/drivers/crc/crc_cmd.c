#include "ulp/sys.h"
#include "ulp/crc.h"
#include "shell/cmd.h"
#include <string.h>

static const char *const names[] = {"XMODEM", "CCITT-FALSE", "ISO-HDLC", "RAW32"};
static const uint32_t check[] = {0x31c3, 0x29b1, 0xcbf43926, 0x2dfd2d88};

static int compare(const void *data, size_t n, int selftest)
{
	int failed = 0;
	for (unsigned i = 0; i < CRC_PROFILE_COUNT; ++i) {
		uint32_t sw, hw, automatic;
		if (crc_compute(i, CRC_SOFTWARE, data, n, &sw))
			return -1;
		failed |= crc_compute(i, CRC_AUTO, data, n, &automatic) || automatic != sw;
		printf("%s sw=%08X", names[i], sw);
		if (!crc_compute(i, CRC_HARDWARE, data, n, &hw)) {
			printf(" hw=%08X", hw);
			failed |= hw != sw;
		} else {
			printf(" hw=off");
#if CONFIG_CRC_HW == 1
			failed = 1;
#endif
		}
		if (selftest)
			failed |= sw != check[i];
		printf("\n");
	}
	printf("%s\n", failed ? "FAIL" : "PASS");
	return failed ? -1 : 0;
}

#if CONFIG_CRC_HW == 1
static int bench(void)
{
	static uint8_t buf[1025];
	for (unsigned i = 0; i < sizeof(buf); ++i)
		buf[i] = i * 37 + 11;
	for (unsigned i = 0; i < CRC_PROFILE_COUNT; ++i) {
		for (unsigned n = 0; n <= 65; ++n) {
			uint32_t sw, hw, automatic;
			if (crc_compute(i, CRC_SOFTWARE, buf+1, n, &sw) ||
			    crc_compute(i, CRC_HARDWARE, buf+1, n, &hw) || sw != hw ||
			    crc_compute(i, CRC_AUTO, buf+1, n, &automatic) || automatic != sw) {
				printf("FAIL %s len=%u\n", names[i], n);
				return -1;
			}
		}
	}
	printf("PASS 264 comparisons\n");
	uint32_t demcr = CoreDebug->DEMCR;
	CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
	uint32_t ctrl = DWT->CTRL;
	DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
	const unsigned sizes[] = {8, 64, 1024};
	int failed = 0;
	for (unsigned i = 0; i < 3; ++i) {
		uint32_t cycles[2], value[2] = {0};
		for (int j = 0; j < 2; ++j) {
			uint32_t start = DWT->CYCCNT;
			for (int k = 0; k < 64; ++k)
				failed |= crc_compute(CRC32_ISO_HDLC, j ? CRC_HARDWARE : CRC_SOFTWARE,
					buf, sizes[i], &value[j]);
			cycles[j] = (DWT->CYCCNT - start) / 64;
		}
		failed |= value[0] != value[1] || !cycles[0] || !cycles[1];
		printf("%u bytes sw=%u hw=%u cycles\n", sizes[i], cycles[0], cycles[1]);
	}
	DWT->CTRL = ctrl;
	CoreDebug->DEMCR = demcr;
	printf("%s\n", failed ? "FAIL" : "PASS");
	return failed ? -1 : 0;
}
#endif

static int crc_cmd(int argc, char **argv)
{
	if (argc == 1)
		return compare("123456789", 9, 1);
#if CONFIG_CRC_HW == 1
	if (argc == 2 && !strcmp(argv[1], "bench"))
		return bench();
#endif
	if (argc == 2)
		return compare(argv[1], strlen(argv[1]), 0);
	return -1;
}
DECLARE_CMD(entry_crc) = {"CRC", crc_cmd, "CRC [text|bench], default 123456789"};
