/*
 * 	miaofng@2013/7/22 initial version
 */

#ifndef __ULP_ULIB_H_
#define __ULP_ULIB_H_

#define LIST_SIZE(x) (sizeof(x)/sizeof(x[0]))

static inline void swap_i(int *x, int *y) {
	int temp = *y;
	*y = *x;
	*x = temp;
}

/*note: it is not thread safe!!!*/
char *_xstr(const char *fmt, ...);

/* htoi:  convert hexdicimal string s to integer, such as 0x1B, 1b .. */
int htoi(const char *s);
/*auto convert str to int with %d or %x*/
int xtoi(const char *s, int *result); //ok return 0
int xtof(const char *s, float *presult);

int hex2bin(const char *hex, void *bin, int *bytes);
int bitcount(int n); //return how many 1 in para n
void hexdump(const char *prefix, const void *data, int nbytes);

#define NOT_IN_LIST -1
int in_list_int(int key, const int list[], int sz);
int in_list_float(float key, const float list[], int sz);
int in_list_str(const char *key, const char *const list[], int sz);

#endif /*__ULP_ULIB_H_*/
