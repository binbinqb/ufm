#include "hsd_sim.h"
#include "board_cfg.h"
#include "ulp/adc.h"
#include "ulp/gpio.h"
#include "ulp/led.h"
#include "ulp/sys.h"

extern const gpio_t gpio_LED_R, gpio_LED_G;

enum { SAMPLE_MS = 10, MAX_AGE_MS = 20 };

typedef struct {
  hsd_channel_t output;
  uint32_t scan;
  int rank;
} channel_t;

static channel_t channels[HSD_COUNT];
static bool ready;
static uint32_t last_read;

/* 系统灯和两路模拟负载共用引脚。此产品禁止系统灯服务改写输出。 */
void led_hwSetStatus(led_t led, led_status_t status) {
  (void)led;
  (void)status;
}

void hsd_init(void) {
  channels[HSD_CH1] = (channel_t){.rank = -1};
  channels[HSD_CH2] = (channel_t){.rank = -1};
  channels[HSD_CH1].output.write_fault = true;
  channels[HSD_CH2].output.write_fault = true;
  ready = true;
  (void)hsd_set(HSD_CH1, false, 0);
  (void)hsd_set(HSD_CH2, false, 0);
  if (board_adc0_init() == 0)
    channels[HSD_CH1].rank = adc0.rank("AN_POT_1");
  if (board_adc1_init() == 0)
    channels[HSD_CH2].rank = adc1.rank("AN_POT_2");
}

const hsd_channel_t *hsd_channel(unsigned channel) {
  if (!ready || channel >= HSD_COUNT)
    return NULL;
  return &channels[channel].output;
}

static bool write_output(unsigned channel, bool on, uint32_t now) {
  hsd_channel_t *out = &channels[channel].output;
  int rc;
  if (channel == HSD_CH1)
    rc = gpio_set_fast(LED_R, on);
  else
    rc = gpio_set_fast(LED_G, on);

  out->write_fault = rc != 0;
  if (out->write_fault)
    return false;
  out->on = on;
  if (on)
    out->on_since = now;
  return true;
}

bool hsd_set(unsigned channel, bool on, uint32_t now) {
  if (!ready || channel >= HSD_COUNT)
    return false;
  hsd_channel_t *out = &channels[channel].output;
  if (out->write_fault && on) {
    /* Unknown latch -> a confirmed OFF before a new ON. */
    if (!write_output(channel, false, now))
      return false;
  }
  if (!out->write_fault && out->on == on)
    return true;
  return write_output(channel, on, now);
}

static void sample(channel_t *ch, const adc_t *adc, uint32_t now) {
  hsd_channel_t *out = &ch->output;
  if (ch->rank < 0)
    return;
  uint32_t scan;
  if (adc->ioctl(ADC_IOCTL_GET_DMA_SCANS, &scan) != 0) {
    out->valid = false;
    return;
  }
  /* 旋钮不动时电压不变。用扫描次数识别新样本。 */
  if (scan == ch->scan)
    return;
  int raw = adc->read_fast(ch->rank);
  if (raw < 0 || raw > 4095) {
    out->valid = false;
    return;
  }
  ch->scan = scan;
  const uint32_t ref_mv = (uint32_t)(EVB_ADC_VREF * 1000.0f);
  out->mv = (uint16_t)((raw * ref_mv + 2048u) / 4096u);
  out->sampled_at = now;
  out->fresh = true;
  out->valid = true;
}

void hsd_update(uint32_t now) {
  if (!ready)
    return;
  for (unsigned i = 0; i < HSD_COUNT; ++i) {
    hsd_channel_t *out = &channels[i].output;
    out->fresh = false;
    if (now - out->sampled_at > MAX_AGE_MS)
      out->valid = false;
    out->interrupted = !out->valid;
  }
  if (now - last_read < SAMPLE_MS)
    return;
  last_read = now;
  sample(&channels[HSD_CH1], &adc0, now);
  sample(&channels[HSD_CH2], &adc1, now);
}
