/** @file gpio_checked.c
 * @brief Verify error propagation and logical polarity without touching a port.
 */
#include <assert.h>
#include "ulp/sys.h"
#include "ulp/gpio.h"

/* The production linker supplies these section boundaries on target. */
static const gpio_t unused;
#define GPIO_HEAD (&unused)
#define GPIO_TAIL (&unused)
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
    return 0;
}
