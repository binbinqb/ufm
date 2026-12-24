/**
 * @file main.c
 * @brief Run TurnLamp communication and local controls from one foreground clock.
 */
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
  /* Only CAN0 serves this product; optional EVB ports are not dependencies. */
  if (evb_can_init(1U << 0) == 0)
    connected = comm_init();

  uint32_t last_ms = time_now_ms();
  for (;;) {
    sys_update();
    const uint32_t now_ms = time_now_ms();
    const uint32_t elapsed = now_ms - last_ms;
    last_ms = now_ms;
    if (connected)
      comm_rx_run(elapsed);

    /* 即使通信初始化失败，按键、灯和采样也要继续工作。 */
    if (elapsed > 0) {
      hsd_update(now_ms);//adc
      request_t request = button_step(now_ms, gpio_read_fast(S2), gpio_read_fast(S3),
                                     gpio_read_fast(S4)); //行为
      turn_step(now_ms, request);//行为会产生生么事情
      lamp_signals_publish();//
    }
    if (connected)
      comm_tx_run(elapsed);
    sys_feed();
  }
}
