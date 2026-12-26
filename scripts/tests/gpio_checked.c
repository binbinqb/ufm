/** @file gpio_checked.c
 * @brief Verify error propagation and logical polarity without touching a port.
 */
#include <assert.h>
#include "ulp/sys.h"
#include "ulp/gpio.h"

/* The production linker supplies these section boundaries on target. */
static gpio_t pins[] = {
    {.name = "LED_R", .alias = "RED", .bind = "PD01"},
    {.name = "123456789012345", .bind = "PA02"},
};
#define GPIO_HEAD pins
#define GPIO_TAIL (pins + 2)
#define NOT_IN_LIST (-1)
static int in_list_str(const char *s, const char **names, int count)
{
    (void)s; (void)names; (void)count;
    return -1;
}
#include "src/drivers/gpio/gpio_ulp.c"
static int raw;
static int get_pin(const gpio_t *gpio) { (void)gpio; return raw; }
const gpio_drv_t gpio_def = {.name="CVM0146",.get=get_pin};

int main(void)
{
    const gpio_t active_high = {.bind="PA01"};
    const gpio_t active_low = {.bind="PA02",.invt=1};
    for (raw = 0; raw <= 1; ++raw) {
        assert(gpio_read_checked(&active_high) == raw);
        assert(gpio_read_checked(&active_low) == !raw);
    }
    raw = -7;
    assert(gpio_read_checked(&active_high) == -7 && gpio_read_checked(&active_low) == -7);
    assert(gpio_read_checked(NULL) < 0);
    assert(gpio_handle("%s_R", "LED") == (int)&pins[0]);
    assert(gpio_handle("RED") == (int)&pins[0]);
    assert(gpio_handle("123456789012345") == (int)&pins[1]);
    assert(gpio_handle("1234567890123456") == GPIO_NONE);
    assert(gpio_handle(NULL) == GPIO_NONE);
    assert(gpio_cfg_h(GPIO_NONE) < 0);
    assert(gpio_set_h(GPIO_NONE, 1) < 0);
    assert(gpio_get_h(GPIO_NONE) < 0);
    assert(gpio_inv_h(GPIO_NONE) < 0);
    assert(gpio_cfg("UNKNOWN") < 0);
    assert(gpio_set(NULL, 1) < 0);
    assert(gpio_get("MISSING") < 0);
    assert(gpio_inv("UNKNOWN") < 0);
    assert(gpio_cfg_mode(NULL, "DIN") < 0);
    assert(gpio_cfg_mode("LED_R", NULL) < 0);
    return 0;
}
