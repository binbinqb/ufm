/* for missed header declarations when transplanting
linux based algos like list/hashtable/.. to ulp platform
*/
#ifndef __LINUX_ULP_H__
#define __LINUX_ULP_H__

#define __KERNEL__ 1
#define __always_inline inline
#define __inline__ inline
#define fallthrough
#define __builtin_constant_p(x) 0

typedef unsigned long long __u64;
#define ARRAY_SIZE(x) (sizeof(x) / sizeof(x[0]))

#endif
