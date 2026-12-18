#ifndef __BYTEORDER_H_
#define __BYTEORDER_H_

#define SWAP16(x) ((((x) & 0xFF) << 8) | (((x) >> 8) & 0xFF))

static inline uint32_t swab32(uint32_t x) {
	uint32_t y;
	char *src = (char *) &x;
	char *dst = (char *) &y;
	dst[0] = src[3];
	dst[1] = src[2];
	dst[2] = src[1];
	dst[3] = src[0];
	return y;
}

static inline uint16_t swab16(uint16_t x) {
	uint16_t y;
	char *src = (char *) &x;
	char *dst = (char *) &y;
	dst[0] = src[1];
	dst[1] = src[0];
	return y;
}

static inline int host_is_big_endian(void) {
	uint16_t x = 0x1234;
	char *p = (char *) &x;
	return (p[0] == 0x12) ? 1 : 0;
}

#endif
