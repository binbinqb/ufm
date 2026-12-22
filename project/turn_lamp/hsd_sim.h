#ifndef TURN_HSD_SIM_H
#define TURN_HSD_SIM_H

#include <stdbool.h>
#include <stdint.h>

enum { HSD_CH1, HSD_CH2, HSD_COUNT };

typedef struct {
  uint32_t on_since;
  uint32_t sampled_at;
  uint16_t mv;
  bool on;          /**< Last accepted command, not a physical readback. */
  bool write_fault; /**< No confirmed command since startup or the last failure. */
  bool valid;
  bool fresh;
  bool interrupted; /* 本轮新样本到达前，旧数据已超时 */
} hsd_channel_t;

void hsd_init(void);
void hsd_update(uint32_t now);
bool hsd_set(unsigned channel, bool on, uint32_t now);
/* 返回设备内部只读数据，非法通道或未初始化返回空指针。 */
const hsd_channel_t *hsd_channel(unsigned channel);

#endif
