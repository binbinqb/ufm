/**
 * @file board_cfg.c
 * @brief CVM0146 EVB GPIO bindings and CAN0 controller startup.
 * @author binbina <qingbinjia@qq.com>
 */
/*
 * board_can_open -> board_can0_init -> TJA1042 standby -> pins -> controller
 *                -> status -> standby pad check -> normal -> pad check.
 * Failure discards driver ownership and requests/validates standby.
 */
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "ulp/can.h"
#include "ulp/can_trcv.h"
#include "ulp/can_trcv_tja1042.h"
#include "board_cfg.h"

#if CONFIG_DRIVER_GPIO != 1 || CONFIG_DRIVER_CAN0 != 1
#error "This product requires GPIO and CAN0"
#endif

/* CVA-CVM014x-EVK-003 v2.0, tables 1 and 3. Logical zero leaves LEDs off. */
GPIO_DECLARE_INV(GPIO_PP0, PD01, LED_R)
GPIO_DECLARE_INV(GPIO_PP0, PD03, LED_G)
GPIO_DECLARE_INV(GPIO_PP0, PA17, LED_B)
GPIO_DECLARE_INV(GPIO_DIN, PA12, S2)
GPIO_DECLARE_INV(GPIO_DIN, PA13, S3)
GPIO_DECLARE_INV(GPIO_DIN, PA14, S4)

/* TJA1042: STB 0 = normal, 1 = standby. */
GPIO_DECLARE_AF5(GPIO_AFIN, PE04, CAN0_RX)
GPIO_DECLARE_AF5(GPIO_AFPP, PE05, CAN0_TX)
GPIO_DECLARE(GPIO_PP1, PC01, CAN0_STB)

static cantrcv_tja1042_t can_trcv;

/** @brief Restore standby after startup failure. */
static int trcv_force_standby(cantrcv_t *trcv)
{
    if (cantrcv_set(trcv, CAN_TRCV_STATE_STANDBY) == CAN_TRCV_OK) {
        return 0;
    }
    /* Only UNKNOWN and UNINIT allow one configuration attempt. */
    return cantrcv_cfg(trcv);
}

bool board_can0_init(void)
{
    can_cfg_t cfg = CAN_CFG_DEF;
    cfg.baud = 500000U;
    can_status_t status;

    (void)cantrcv_tja1042_init(&can_trcv, GPIO_HANDLE(CAN0_STB));
    if (cantrcv_cfg(&can_trcv.base) != CAN_TRCV_OK) {
        goto failed;
    }
    if (cantrcv_tja1042_check_stb(&can_trcv, gpio_read_checked(&gpio_CAN0_STB)) != CAN_TRCV_OK) {
        goto failed;
    }
    if (gpio_cfg_h(GPIO_HANDLE(CAN0_RX)) != 0) {
        goto failed;
    }
    if (gpio_cfg_h(GPIO_HANDLE(CAN0_TX)) != 0) {
        goto failed;
    }
    if (can0.init(&cfg) != 0) {
        goto failed;
    }
    if (can0.status(&status) != 0) {
        goto failed;
    }
    /* Check the actual standby pad before and after changing the transceiver. */
    if (cantrcv_tja1042_check_stb(&can_trcv, gpio_read_checked(&gpio_CAN0_STB)) != CAN_TRCV_OK) {
        goto failed;
    }
    if (cantrcv_set(&can_trcv.base, CAN_TRCV_STATE_NORMAL) != CAN_TRCV_OK) {
        goto failed;
    }
    if (cantrcv_tja1042_check_stb(&can_trcv, gpio_read_checked(&gpio_CAN0_STB)) != CAN_TRCV_OK) {
        goto failed;
    }
    return true;

failed:
    /* init(NULL) clears software ownership, not a controller reset. */
    (void)can0.init(NULL);
    if (trcv_force_standby(&can_trcv.base) != 0) {
        return false;
    }
    if (cantrcv_tja1042_check_stb(&can_trcv, gpio_read_checked(&gpio_CAN0_STB)) != CAN_TRCV_OK) {
        return false;
    }
    return false;
}
