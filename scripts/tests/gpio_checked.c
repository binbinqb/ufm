/** @file gpio_checked.c
 * @brief Verify error propagation and logical polarity without touching a port.
 */
#include <assert.h>
#include "ulp/sys.h"
#include "ulp/gpio.h"

/* The production linker supplies these section boundaries on target. */
static struct gpio_s pins[] = {
    {.name = "LED_R", .alias = "RED", .bind = "PD01"},
    {.name = "123456789012345", .bind = "PA02"},
};
#define GPIO_HEAD pins
#define GPIO_TAIL (pins + 2)
#include "src/drivers/gpio/gpio_ulp.c"
static int raw;
static int get_pin(const gpio_t *gpio) { (void)gpio; return raw; }
static int starts, configured, fail_start, fail_config;

static int start_driver(void)
{
    ++starts;
    return fail_start;
}

static int configure_pin(const gpio_t *gpio)
{
    assert(gpio->mode == GPIO_DIN);
    ++configured;
    return fail_config;
}

const gpio_drv_t gpio_def = {
    .name = "CVM0146", .get = get_pin, .init = start_driver, .config = configure_pin
};

static void check_startup(void)
{
    pins[0].mode = GPIO_DIN;
    pins[1].mode = GPIO_DIN;
    pins[1].bind = "PTD1";
    assert(gpio_init() == GPIO_INIT_CONFLICT);
    pins[1].bind = "PD1";
    assert(gpio_init() == GPIO_INIT_CONFLICT);
    const char *invalid[] = {NULL, "", "PA32", "PF0", "PA", "PA1x", "PA001"};
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        pins[1].bind = invalid[i];
        assert(gpio_init() == GPIO_INIT_INVALID);
    }
    pins[1].bind = "PTE31";
    pins[1].alias = "RED";
    assert(gpio_init() == GPIO_INIT_CONFLICT);
    pins[1].alias = "LED_R";
    assert(gpio_init() == GPIO_INIT_CONFLICT);
    pins[1].alias = NULL;
    assert(starts == 0 && configured == 0);

    fail_start = -1;
    assert(gpio_init() == GPIO_INIT_DRIVER);
    assert(starts == 1 && configured == 0);
    fail_start = 0;
    fail_config = -1;
    assert(gpio_init() == GPIO_INIT_CONFIG);
    assert(configured == 1);
    fail_config = 0;
    assert(gpio_init() == 0);
    assert(configured == 3);
    pins[1].bind = "PA02";
}

int main(void)
{
    check_startup();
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
#if CONFIG_LIB_SHELL == 1 && CONFIG_GPIO_CMD == 1
    assert(gpio_cfg_mode(NULL, "DIN") < 0);
    assert(gpio_cfg_mode("LED_R", NULL) < 0);
#endif
    return 0;
}
