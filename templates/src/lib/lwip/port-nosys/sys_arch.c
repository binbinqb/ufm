#include "lwip/debug.h"
#include "lwip/def.h"
#include "lwip/sys.h"
#include "lwip/mem.h"
#include "lwip/stats.h"
#include "ulp/sys.h"

u32_t sys_now(void)
{
	return time_get(0);
}
