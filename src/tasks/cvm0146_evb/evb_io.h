#ifndef EVB_IO_H
#define EVB_IO_H

#if CONFIG_CANIF == 1 && CONFIG_DBC == 1 && CONFIG_EVB_RTE == 1
#define EVB_RTE_ACTIVE 1
#include "evb_load_requests.h"
bool evb_s2_pressed(void);
void rte_io_run(uint32_t now_ms, bool s2_pressed, evb_load_outputs_t outputs);
#else
#define EVB_RTE_ACTIVE 0

enum {
	EVB_S2 = 1 << 0,
	EVB_S3 = 1 << 1,
	EVB_S4 = 1 << 2,
};

unsigned evb_buttons(void);
#endif

#endif
