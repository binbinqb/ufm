#include "app_signals.h"
#include "board_cfg.h"
#include "comm.h"
#include "hsd_sim.h"
#include "lamp_signals.h"
#include "turn_lamp.h"
#include "ulp/gpio.h"
#include "ulp/sys.h"


extern const gpio_t gpio_S2, gpio_S3, gpio_S4;

int main(void) {
  sys_init();
  hsd_init();
  app_signal_init();
  bool connected = false;
  if (evb_can_init() == 0)
    connected = comm_init();

  uint32_t last = time_get(0);
  for (;;) {
    sys_update();
    uint32_t now = time_get(0);
    uint32_t elapsed = now - last;
    last = now;
    if (connected)
      comm_rx_run(elapsed);

    /* 即使通信初始化失败，按键、灯和采样也要继续工作。 */
    if (elapsed > 0) {
      hsd_update(now);
      request_t request = button_step(now, gpio_get_fast(S2), gpio_get_fast(S3),
                                      gpio_get_fast(S4));
      turn_step(now, request);
      lamp_signals_publish();
    }
    if (connected)
      comm_tx_run(elapsed);
    sys_feed();
  }
}
