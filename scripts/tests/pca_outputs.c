/** @file pca_outputs.c
 * @brief Exercise the real PCA9555 adapter against a byte-addressed fake bus.
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ulp/gpio.h"
#include "ulp/pca955x.h"

static uint8_t regs[8], last_reg, previous_reg;
static int fail_reg = -1;
static unsigned reads, inits;
static int bus_init(uint32_t hz) { ++inits; return hz != PCA9555_BPS_MAX; }
static int bus_poll(uint8_t addr) { return addr != 0x40; }
static int write_reg(uint8_t addr, uint32_t reg, uint8_t n, const void *value, int len)
{
    assert(addr == 0x40 && reg < 8 && n == 1 && len == 1);
    previous_reg = last_reg;
    last_reg = (uint8_t)reg;
    if ((int)reg == fail_reg)
        return -1;
    regs[reg] = *(const uint8_t *)value;
    return 0;
}
static int read_reg(uint8_t addr, uint32_t reg, uint8_t n, void *value, int len)
{
    assert(addr == 0x40 && reg < 8 && n == 1 && len == 1);
    ++reads;
    if ((int)reg == fail_reg)
        return -1;
    *(uint8_t *)value = regs[reg];
    return 0;
}
int main(void)
{
    static const i2c_bus_t bus = {.init=bus_init,.poll=bus_poll,.wbuf=write_reg,.rbuf=read_reg};
    static const gpio_t input = {.bind="PCA9555#0:P00",.mode=GPIO_IPU};
    static const gpio_t out0 = {.bind="PCA9555#0:P00",.mode=GPIO_PP0};
    static const gpio_t out1 = {.bind="PCA9555#0:P01",.mode=GPIO_PP0};
    static const gpio_t out15 = {.bind="PCA9555#0:P17",.mode=GPIO_PP0,.invt=1};
    gpio_pca9555_init(&bus);
    fail_reg = 6;
    assert(gpio_pca9555.config(&input) < 0 && !gpio_pca9555_chip_get(0));
    fail_reg = -1;
    assert(gpio_pca9555.config(&input) == 0 && inits == 2);
    regs[0] = 1;
#if CONFIG_GPIO_PCA955X_IRQ
    assert(gpio_pca9555.get(&input) < 0);
    assert(gpio_pca9555_on_update() == 0);
#endif
    assert(gpio_pca9555.get(&input) == 1 && reads != 0);
    fail_reg = 0;
#if CONFIG_GPIO_PCA955X_IRQ
    assert(gpio_pca9555_on_update() < 0);
#endif
    assert(gpio_pca9555.get(&input) < 0);
    fail_reg = 3;
    assert(gpio_pca9555.config(&out15) < 0 && regs[7] == 0xff);
    fail_reg = -1;
    assert(gpio_pca9555.config(&out15) == 0);
    assert(previous_reg == 3 && last_reg == 7 && regs[3] == 0x80 && regs[7] == 0x7f);
    assert(gpio_pca9555.config(&out0) == 0 && gpio_pca9555.config(&out1) == 0);
    fail_reg = 2;
    assert(gpio_pca9555.set(&out0, 1) < 0 && gpio_pca9555.get(&out0) == 0);
    fail_reg = -1;
    assert(gpio_pca9555.set(&out1, 1) == 0 && regs[2] == 2);
    fail_reg = 6;
    assert(gpio_pca9555.config(&input) < 0);
    assert(!(gpio_pca9555_chip_get(0)->dir & 1) && !(regs[6] & 1));
    puts("PCA9555: init, input/error, preload, failed write isolation, direction rollback OK");
    return 0;
}
