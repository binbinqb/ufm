/**
 * @file time_cm4.c
 * @brief Maintain the Cortex-M4 millisecond counter and legacy deadlines.
 * @details The CVM0146 requires a confirmed 1 ms SysTick configuration before
 * product startup.
 * @author  binbina <qingbinjia@qq.com>
 * @par Original implementation
 * miaofng, 2020-10-08.
 * @date 2020-10-08
 */

#include "intrinsics.h"
#include "ulp/sys.h"


#if CONFIG_CPU_CM32M10X == 1
#include "cm32m101a.h"
#include "cm32m101a_rcc.h"
#endif

static volatile uint32_t jiffies;

#if CONFIG_CPU_CVM0146 == 1
/** @brief Current-boot debugger reason; ordinary RAM, not a retained fault
 * record. */
enum systick_start_error {
  SYSTICK_CLOCK_QUERY = 1,
  SYSTICK_CORE_FREQUENCY,
  SYSTICK_IRQ_MASKED,
  SYSTICK_CONFIG_REJECTED,
  SYSTICK_REGISTER_MISMATCH
};

static volatile uint32_t systick_start_failure;

static void stop_systick_start(enum systick_start_error cause) {
  __disable_irq();
  SysTick->CTRL = 0U;
  SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk;
  systick_start_failure = (uint32_t)cause;
  /* No trustworthy tick, console or application watchdog yet. Remain here
   * for debugger inspection instead of returning to product initialization. */
  for (;;) {
    __NOP();
  }
}

/** @brief Establish the configured 1 ms timebase, or stop before product I/O.
 */
void time_init(void) {
  const uint32_t run_bits = SysTick_CTRL_CLKSOURCE_Msk |
                            SysTick_CTRL_TICKINT_Msk | SysTick_CTRL_ENABLE_Msk;
  uint32_t core_hz = 0U;
  uint32_t period_counts;
  uint32_t irq_masks;

  if (!ClockDrv_GetFreq(&cvm_mcu.clockDrv, CLOCKDRV_CORE, &core_hz)) {
    stop_systick_start(SYSTICK_CLOCK_QUERY);
  }
  /* The SDK derives nominal Hz from the selected clock tree, not a measurement.
   */
  if (core_hz < 1000U || core_hz != (CONFIG_CORE_MHZ * 1000000ULL)) {
    stop_systick_start(SYSTICK_CORE_FREQUENCY);
  }
  /* CMSIS puts SysTick at the lowest priority: any active mask blocks it. */
  irq_masks = __get_PRIMASK() | __get_BASEPRI() | __get_FAULTMASK();
  if (irq_masks != 0U) {
    stop_systick_start(SYSTICK_IRQ_MASKED);
  }
  period_counts = core_hz / 1000U;
  jiffies = 0U;
  if (SysTick_Config(period_counts) != 0U) {
    stop_systick_start(SYSTICK_CONFIG_REJECTED);
  }
  /* LOAD is counts minus one. VAL moves immediately; do not wait for an IRQ. */
  if (SysTick->LOAD != period_counts - 1U ||
      (SysTick->CTRL & run_bits) != run_bits) {
    stop_systick_start(SYSTICK_REGISTER_MISMATCH);
  }
}
#else
void time_init(void) {
  uint32_t sys_hz = 0;
#if CONFIG_CPU_CM32M10X == 1
  {
    RCC_ClocksType clks;
    RCC_GetClocksFreqValue(&clks);
    sys_hz = clks.SysclkFreq;
  }
#endif
  jiffies = 0;
  if (SysTick_Config(sys_hz / 1000))
    while (1) {
    }
}
#endif

void time_on_halt_enter(void) {}

void time_on_halt_exit(void) {}

void time_isr(void) { jiffies++; }

void time_on_sync(int32_t ms_elapsed) {
  /*
  jiffies         count the mS when cpu is alive
  jiffies_sync    count the mS when cpu in halt State

  - if not waked up by RTC, mcu must halt asap, such as
  just set a flag then go to halt again
  - when waked up from STOP2 mode, HSE and PLL must
  re-init or SPI/UART/... can not be used
  */

  // jiffies = 0;
  jiffies += ms_elapsed;
}

#if CONFIG_CPU_CVM0146 == 1
uint32_t time_now_ms(void) { return jiffies; }
#endif

time_t time_get(int32_t ms) {
  const time_t deadline = (time_t)(jiffies + ms);
  if (deadline == 0)
    return 1;
  return deadline;
}

int32_t time_left(time_t deadline) {
  int32_t ms = deadline - jiffies;
  // do not exceed 10s, or dangerous
  // sys_assert(ms < 30000 || ms > -30000);
  return ms;
}

void mdelay(int16_t ms) {
#if 1
  time_t deadline = time_get(ms);
  while (time_left(deadline) > 0)
    ;
#else
  while (ms-- > 0) {
    udelay(1000);
  }
#endif
}

/* sys core clock = 80MHz, each loop takes up 5 cycles
so nloops = us / ((1/80mhz)*5) = us * 80 / 5
*/
void udelay(int16_t us) {
#if CONFIG_CPU_CVM0146 == 1
  if (us <= 0)
    return;
  uint32_t period = SysTick->LOAD + 1;
  uint32_t remaining = (period / 1000) * us;
  uint32_t prev = SysTick->VAL;
  while (remaining) {
    uint32_t now = SysTick->VAL;
    uint32_t elapsed = prev >= now ? prev - now : prev + period - now;
    if (elapsed >= remaining)
      break;
    remaining -= elapsed;
    prev = now;
  }
#else
  us -= 5;
  int nloops = us * (80 / 5);
  while (nloops-- > 0)
    ;
#endif
}
