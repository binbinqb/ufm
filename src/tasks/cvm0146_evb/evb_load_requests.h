#ifndef EVB_LOAD_REQUESTS_H
#define EVB_LOAD_REQUESTS_H
#include "bcm_lamp.h"

/* 只在当前一轮使用。实际输出状态由 IO 写入后回读。 */
typedef struct {
    bool load0;
    bool load1;
    bool load2;
} evb_load_outputs_t;

evb_load_outputs_t load_requests_run(bcm_lamp_t *lamp, uint32_t now_ms, bool s2_pressed);
uint8_t red_duty_pct(bool local, bool pot_valid, uint32_t pot_permille);
#endif
