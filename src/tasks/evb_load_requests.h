#ifndef EVB_LOAD_REQUESTS_H
#define EVB_LOAD_REQUESTS_H
#include "bcm_lamp.h"
void evb_load_requests_run(bcm_lamp_t *lamp, uint32_t now_ms, bool s2_pressed);
#endif
