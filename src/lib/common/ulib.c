/*
 * misc helper routines for ulp platform
 *
 * miaofng@2013-7-22 initial version
 *
 */

#include "ulp/sys.h"
#include "common/bitops.h"
#include <string.h>
#include <ctype.h>
#include "common/ulib.h"
#include <stdio.h>
#include <stdarg.h>

#if CONFIG_SYS_LINE_SIZE > 1
char sys_line[CONFIG_SYS_LINE_SIZE];

char *_xstr(const char *fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	vsnprintf(sys_line, sizeof(sys_line), fmt, args);
	va_end(args);
	return sys_line;
}
#endif

int htoi(const char *s)
{
	int v = -1;
	sscanf(s, "%x", &v); //support 0xhh,0XHH,hh or HH
	return v;
}

/*auto convert str to int with %d or %x
1234 => dec
0x12 => hex
0X12 => hex
123B => hex
*/
int xtoi(const char *s, int *presult)
{
	int ecode = -1;
	int result;
	if((s[1] == 'x') || (s[1] == 'X')) {
		sys_verify(sscanf(s, "%x", &result) == 1);
	}
	else {
		if(sscanf(s, "%d", &result) != 1) {
			sys_verify(sscanf(s, "%x", &result) == 1);
		}
	}

	*presult = result;
	ecode = 0;

error:
	return ecode;
}

int xtof(const char *s, float *presult)
{
	int ecode = -1;
	float result;
	sys_verify(sscanf(s, "%f", &result) == 1);

	*presult = result;
	ecode = 0;

error:
	return ecode;
}

int hex2bin(const char *hex, void *bin, int *bytes)
{
	int ecode = -1;
	int i, n, v;
	uint8_t *result = (uint8_t *) bin;
	char s[3] = {0, 0, 0};

	n = strlen(hex);
	sys_verify((n & 0x01) == 0);
	if(bytes && (n > *bytes)) n = *bytes;
	for(i = 0; i < (n >> 1); i ++) {
		s[0] = hex[(i << 1) + 0];
		s[1] = hex[(i << 1) + 1];
		sys_verify(sscanf(s, "%x", &v) == 1);
		result[i] = (uint8_t) v;
	}

	if(bytes) *bytes = i;
	ecode = 0;
error:
	return ecode;
}

//return how many 1 in para x
int bitcount(int x)
{
	const int nbits[] = {
		0, 1, 1, 2, /*0-3*/
		1, 2, 2, 3, /*4-7*/
		1, 2, 2, 3, /*8-11*/
		2, 3, 3, 4, /*12-15*/
	};

	int n = 0, subx;
	while(x > 0) {
		subx = x & 0xff;
		x >>= 4;
		n += nbits[subx];
	}
	return n;
}

int in_list_int(int key, const int list[], int sz)
{
	int idx = NOT_IN_LIST;
	for(int i = 0; i < sz; i ++) {
		if(key == list[i]) {
			idx = i;
			break;
		}
	}
	return idx;
}

int in_list_float(float key, const float list[], int sz)
{
	int idx = NOT_IN_LIST;
	for(int i = 0; i < sz; i ++) {
		if(key == list[i]) {
			idx = i;
			break;
		}
	}
	return idx;
}

#include <string.h>
int in_list_str(const char *key, const char * const list[], int sz)
{
	int idx = NOT_IN_LIST;
	for(int i = 0; i < sz; i ++) {
		if(!strcmp(key, list[i])) {
			idx = i;
			break;
		}
	}
	return idx;
}

#define HEXDUMP_LINE_CHARS 16

void hexdump(const char *prefix, const void *data, int nbytes)
{
	unsigned i, j, v;
	const char *p = (const char *) data;

	if(nbytes <= 0) {
		printf("%s %04X:\n", prefix, 0);
		return;
	}

	char *hex = (char *) sys_malloc(64);
	char *txt = (char *) sys_malloc(64);
	char *all = (char *) sys_malloc(128);

	for(i = 0; i < nbytes; i += HEXDUMP_LINE_CHARS) {
		hex[0] = '\0';
		txt[0] = '\0';
		for(j = 0; j < HEXDUMP_LINE_CHARS; j ++) {
			if(i + j < nbytes) {
				v = (unsigned) p[i + j];
				v &= 0xff;

				if(j == 8) sprintf(hex, "%s.. %02X ", hex, v);
				else sprintf(hex, "%s%02X ", hex, v);

				v = isprint(v) ? v : '.';
				sprintf(txt, "%s%c", txt, v);
			}

			else {
				if(j == 8) sprintf(hex, "%s%s ", hex, "     ");
				else sprintf(hex, "%s%s ", hex, "  ");
			}
		}

		prefix = (prefix == NULL) ? "" : prefix;
		if((i >= HEXDUMP_LINE_CHARS) || (nbytes > i + j)) { //multi line add addr counter
			sprintf(all, "%s %04X: %s", prefix, i, hex);
		}
		else { //single line
			sprintf(all, "%s: %s", prefix, hex);
		}

		printf("%s    %s\n", all, txt);
		//printf("%s%-28s%s\n", prefix, hex, txt);
	}

	sys_free(hex);
	sys_free(txt);
	sys_free(all);
}
