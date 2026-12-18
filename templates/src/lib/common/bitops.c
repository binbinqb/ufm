/*
 *
 * miaofng@2021-06-08 initial version
 *
 */

#include "ulp/sys.h"
#include "common/bitops.h"
#include <string.h>
#include <ctype.h>

static uint8_t table_nr_of_ones[] = {
	0, 1, 1, 2, 1, 2, 2, 3, 1, 2, 2, 3, 2, 3, 3, 4, //0.00-15 0000
	1, 2, 2, 3, 2, 3, 3, 4, 2, 3, 3, 4, 3, 4, 4, 5, //1.00-15 0001
	1, 2, 2, 3, 2, 3, 3, 4, 2, 3, 3, 4, 3, 4, 4, 5, //2.00-15 0020
	2, 3, 3, 4, 3, 4, 4, 5, 3, 4, 4, 5, 4, 5, 5, 6, //3.00-15 0021
	1, 2, 2, 3, 2, 3, 3, 4, 2, 3, 3, 4, 3, 4, 4, 5, //4.00-15 0400
	2, 3, 3, 4, 3, 4, 4, 5, 3, 4, 4, 5, 4, 5, 5, 6, //5.00-15 0401
	2, 3, 3, 4, 3, 4, 4, 5, 3, 4, 4, 5, 4, 5, 5, 6, //6.00-15 0420
	3, 4, 4, 5, 4, 5, 5, 6, 4, 5, 5, 6, 5, 6, 6, 7, //7.00-15 0421
	1, 2, 2, 3, 2, 3, 3, 4, 2, 3, 3, 4, 3, 4, 4, 5, //8.00-15 8000
	1, 2, 2, 3, 2, 3, 3, 4, 2, 3, 3, 4, 3, 4, 4, 5, //9.00-15 8001
	1, 2, 2, 3, 2, 3, 3, 4, 2, 3, 3, 4, 3, 4, 4, 5, //A.00-15 8020
	3, 4, 4, 5, 4, 5, 5, 6, 4, 5, 5, 6, 5, 6, 6, 7, //B.00-15 8021
	2, 3, 3, 4, 3, 4, 4, 5, 3, 4, 4, 5, 4, 5, 5, 6, //C.00-15 8400
	3, 4, 4, 5, 4, 5, 5, 6, 4, 5, 5, 6, 5, 6, 6, 7, //D.00-15 8401
	3, 4, 4, 5, 4, 5, 5, 6, 4, 5, 5, 6, 5, 6, 6, 7, //E.00-15 8420
	4, 5, 5, 6, 5, 6, 6, 7, 5, 6, 6, 7, 6, 7, 7, 8, //E.00-15 8421
};

/*calculate nr of ones inside byte memory*/
int ones(int nbytes, const void *addr)
{
	int nr_of_ones = 0;
	const uint8_t *pval = addr;
	for(int i = 0; i < nbytes; i ++) {
		nr_of_ones += table_nr_of_ones[*pval ++];
	}
	return nr_of_ones;
}

int bit_ones(int nbits, const void *addr)
{
	int nr_of_ones = 0;
	for(int i = 0; i < nbits; i ++) {
		if(bit_get(i, addr)) {
			nr_of_ones ++;
		}
	}
	return nr_of_ones;
}

int bit_zeros(int n, const void *addr)
{
	int nr_of_ones = bit_ones(n, addr);
	return n - nr_of_ones;
}

int ints_lshift(void *image, int ints, int bits)
{
	int *pint = image;
	int msbs = 0;
	for(int i = 0; i < ints; i ++) {
		int saved = pint[i];
		pint[i] <<= bits;
		pint[i] |= msbs;

		//msbs shift from low word to high word
		unsigned mask = ((1 << bits) - 1);
		msbs = mask & (saved >> (31 - bits));
	}
	return msbs;
}
