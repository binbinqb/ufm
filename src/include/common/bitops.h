#ifndef __BITOPS_H_
#define __BITOPS_H_

#define BITOPS_MASK_BE(n)		(0x80 >> ((n) % 8))
#define BITOPS_MASK_LE(n)		(0x01 << ((n) % 8))
#define BITOPS_WORD(n)		((n) / 8)

static inline void bit_set(int n, void *addr)
{
	unsigned char mask = BITOPS_MASK_LE(n);
	unsigned char *p = ((unsigned char *)addr) + BITOPS_WORD(n);

	*p  |= mask;
}

static inline void bit_set_be(int n, void *addr)
{
	unsigned char mask = BITOPS_MASK_BE(n);
	unsigned char *p = ((unsigned char *)addr) + BITOPS_WORD(n);

	*p  |= mask;
}

static inline void bit_clr(int n, void *addr)
{
	unsigned char mask = BITOPS_MASK_LE(n);
	unsigned char *p = ((unsigned char *)addr) + BITOPS_WORD(n);

	*p &= ~mask;
}

static inline void bit_clr_be(int n, void *addr)
{
	unsigned char mask = BITOPS_MASK_BE(n);
	unsigned char *p = ((unsigned char *)addr) + BITOPS_WORD(n);

	*p &= ~mask;
}

static inline int bit_get(int n, const void *addr)
{
	unsigned char mask = BITOPS_MASK_LE(n);
	unsigned char *p = ((unsigned char *)addr) + BITOPS_WORD(n);

	return (*p & mask) ? 1 : 0;
}

static inline int bit_get_be(int n, const void *addr)
{
	unsigned char mask = BITOPS_MASK_BE(n);
	unsigned char *p = ((unsigned char *)addr) + BITOPS_WORD(n);

	return (*p & mask) ? 1 : 0;
}

int ones(int nbytes, const void *addr);

int bit_ones(int nbits, const void *addr);
int bit_zeros(int nbits, const void *addr);
int ints_lshift(void *image, int ints, int bits);
#endif
