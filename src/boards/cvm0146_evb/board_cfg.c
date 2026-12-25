/**
 * @file    board_cfg.c
 * @brief   Configure CVM0146 EVB pins, ADC channels and Classic CAN startup.
 * @author  binbina <qingbinjia@qq.com>
 */
/*
 * Product startup -> evb_can_init -> start_can_port (one compiled controller)
 *   transceiver standby -> RX/TX pin mux -> controller init -> status
 *   -> transceiver normal.
 *   Returned failure -> discard software ownership and request standby.
 * Product policy selects required ports; optional failures stay inspectable.
 */
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "ulp/adc.h"
#include "ulp/can.h"
#include "ulp/can_trcv.h"
#include "ulp/can_trcv_tja1042.h"
#include "board_cfg.h"
#if CONFIG_CAN_MANAGED == 1
#include "ulp/can_sm.h"
#endif

#if CONFIG_DRIVER_GPIO != 1
#error "CVM0146 EVB requires CONFIG_DRIVER_GPIO"
#endif

/* CVA-CVM014x-EVK-003 v2.0, tables 1 and 3. Logical zero leaves LEDs off. */
GPIO_DECLARE_INV(GPIO_PP0, PD01, LED_R)
GPIO_DECLARE_INV(GPIO_PP0, PD03, LED_G)
GPIO_DECLARE_INV(GPIO_PP0, PA17, LED_B)
GPIO_DECLARE_INV(GPIO_DIN, PA12, S2)
GPIO_DECLARE_INV(GPIO_DIN, PA13, S3)
GPIO_DECLARE_INV(GPIO_DIN, PA14, S4)

#if CONFIG_DRIVER_UART2 == 1
GPIO_DECLARE_AF3(GPIO_AFIN, PD17, UART2_RX)
GPIO_DECLARE_AF3(GPIO_AFPP, PE12, UART2_TX)
#endif

/* CAN transceivers TJA1042: STB 0 = active, 1 = standby */
#if CONFIG_DRIVER_CAN0 == 1
GPIO_DECLARE_AF5(GPIO_AFIN, PE04, CAN0_RX)
GPIO_DECLARE_AF5(GPIO_AFPP, PE05, CAN0_TX)
GPIO_DECLARE(GPIO_PP1, PC01, CAN0_STB)
#endif

#if CONFIG_DRIVER_CAN1 == 1
GPIO_DECLARE_AF3(GPIO_AFIN, PC06, CAN1_RX)
GPIO_DECLARE_AF3(GPIO_AFPP, PC07, CAN1_TX)
GPIO_DECLARE(GPIO_PP1, PE13, CAN1_STB)
#endif

#if CONFIG_DRIVER_CAN2 == 1
GPIO_DECLARE_AF3(GPIO_AFIN, PE25, CAN2_RX)
GPIO_DECLARE_AF3(GPIO_AFPP, PE24, CAN2_TX)
GPIO_DECLARE(GPIO_PP1, PE23, CAN2_STB)
#endif

#if CONFIG_DRIVER_CAN3 == 1
GPIO_DECLARE_AF3(GPIO_AFIN, PA10, CAN3_RX)
GPIO_DECLARE_AF3(GPIO_AFPP, PA11, CAN3_TX)
GPIO_DECLARE(GPIO_PP1, PE00, CAN3_STB)
#endif

/* EVB EEPROM (AT24C128): PTA2=SDA, PTA3=SCL, PTE14=WP (0=write enable) */
#if CONFIG_DRIVER_ADC0 == 1
GPIO_DECLARE(GPIO_AIN, PC15, I_AN_VBAT)
GPIO_DECLARE(GPIO_AIN, PC14, AN_POT_1)

static const adc_ch_t adc0_channels[] = {
	{ .ainx = AIN13, .gain = 1.0f / 0.23f, .name = "I_AN_VBAT" },
	{ .ainx = AIN12, .gain = 1.0f, .name = "AN_POT_1" },
};
static const adc_cfg_t adc0_cfg = {
	.vref = EVB_ADC_VREF, .gain = 1,
	.nr_of_ch = sizeof(adc0_channels) / sizeof(adc0_channels[0]),
	.ch_list = adc0_channels,
};
#endif

#if CONFIG_DRIVER_ADC1 == 1
GPIO_DECLARE(GPIO_AIN, PD02, AN_POT_2)

static const adc_ch_t adc1_channels[] = {
	{ .ainx = AIN02, .gain = 1.0f, .name = "AN_POT_2" },
};
static const adc_cfg_t adc1_cfg = {
	.vref = EVB_ADC_VREF,
	.nr_of_ch = sizeof(adc1_channels) / sizeof(adc1_channels[0]),
	.ch_list = adc1_channels,
};
#endif

#if CONFIG_DRIVER_ADC0 == 1
int board_adc0_init(void)
{
	return adc0.init(&adc0_cfg);
}
#endif

#if CONFIG_DRIVER_ADC1 == 1
int board_adc1_init(void)
{
	return adc1.init(&adc1_cfg);
}
#endif

#if CONFIG_DRIVER_CAN0 == 1 || CONFIG_DRIVER_CAN1 == 1 || CONFIG_DRIVER_CAN2 == 1 || CONFIG_DRIVER_CAN3 == 1
/** @brief Result of the last board startup attempt, indexed by hardware channel. */
typedef enum {
	EVB_CAN_NOT_STARTED = 0,
	EVB_CAN_READY,
	EVB_CAN_PIN_ERROR,
	EVB_CAN_CONTROLLER_ERROR,
	EVB_CAN_STANDBY_UNCONFIRMED
} evb_can_start_t;
static volatile evb_can_start_t can_init_status[4];
static cantrcv_tja1042_t can_trcv[4];

/** @brief Restore TJA1042 standby after startup failure without enabling the bus. */
static int trcv_force_standby(cantrcv_t *trcv)
{
	if (cantrcv_set(trcv, CAN_TRCV_STATE_STANDBY) == CAN_TRCV_OK)
		return 0;

	/* Only UNKNOWN and UNINIT allow one configuration attempt to restore STB high. */
	return cantrcv_cfg(trcv);
}

/** @brief Bring up one EVB port; a failure never publishes a usable port. */
static evb_can_start_t start_can_port(const can_bus_t *bus, const can_cfg_t *cfg,
	cantrcv_tja1042_t *trcv, int rx_pin, int tx_pin)
{
	can_status_t status;
	evb_can_start_t failure = EVB_CAN_PIN_ERROR;

	/* Configure the transceiver first; it stays in standby until the controller is ready. */
	if (cantrcv_cfg(&trcv->base) != CAN_TRCV_OK)
		goto failed;
	if (gpio_cfg_h(rx_pin) != 0)
		goto failed;
	if (gpio_cfg_h(tx_pin) != 0)
		goto failed;
	bus->init(cfg);
	if (bus->status(&status) != 0) {
		failure = EVB_CAN_CONTROLLER_ERROR;
		goto failed;
	}
	/* Controller is ready; now let the transceiver drive the bus. */
	if (cantrcv_set(&trcv->base, CAN_TRCV_STATE_NORMAL) != CAN_TRCV_OK)
		goto failed;
	return EVB_CAN_READY;

failed:
	/* CVM0146 init(NULL) masks IRQs and drops previous callbacks, not a hardware reset. */
	bus->init(NULL);
	if (trcv_force_standby(&trcv->base) != 0)
		return EVB_CAN_STANDBY_UNCONFIRMED;
	return failure;
}
#endif

int evb_can_init(unsigned required_ports)
{
	unsigned ready_ports = 0;
#if CONFIG_DRIVER_CAN0 == 1 || CONFIG_DRIVER_CAN1 == 1 || CONFIG_DRIVER_CAN2 == 1 || CONFIG_DRIVER_CAN3 == 1
	can_cfg_t cfg = CAN_CFG_DEF;
	cfg.baud = 500000U;
#if CONFIG_DRIVER_CAN0 == 1
	(void)cantrcv_tja1042_init(&can_trcv[0], GPIO_HANDLE(CAN0_STB));
	can_init_status[0] = start_can_port(&can0, &cfg, &can_trcv[0],
		GPIO_HANDLE(CAN0_RX), GPIO_HANDLE(CAN0_TX));
#endif
#if CONFIG_DRIVER_CAN1 == 1
	(void)cantrcv_tja1042_init(&can_trcv[1], GPIO_HANDLE(CAN1_STB));
	can_init_status[1] = start_can_port(&can1, &cfg, &can_trcv[1],
		GPIO_HANDLE(CAN1_RX), GPIO_HANDLE(CAN1_TX));
#endif
#if CONFIG_DRIVER_CAN2 == 1
	(void)cantrcv_tja1042_init(&can_trcv[2], GPIO_HANDLE(CAN2_STB));
	can_init_status[2] = start_can_port(&can2, &cfg, &can_trcv[2],
		GPIO_HANDLE(CAN2_RX), GPIO_HANDLE(CAN2_TX));
#endif
#if CONFIG_DRIVER_CAN3 == 1
	(void)cantrcv_tja1042_init(&can_trcv[3], GPIO_HANDLE(CAN3_STB));
	can_init_status[3] = start_can_port(&can3, &cfg, &can_trcv[3],
		GPIO_HANDLE(CAN3_RX), GPIO_HANDLE(CAN3_TX));
#endif
	for (unsigned channel = 0; channel < 4; ++channel) {
		if (can_init_status[channel] == EVB_CAN_READY)
			ready_ports |= 1U << channel;
	}
#endif
	if ((required_ports & ready_ports) != required_ports)
		return -1;
	return 0;
}

#if CONFIG_CAN_MANAGED == 1
/* No approved cold-reset or old-mailbox isolation proof is available on this
 * board yet. CHECK validates the physical identity without touching any GPIO,
 * transceiver or controller; START must remain fail closed until A2. */
can_sm_prepare_result_t can_sm_port_prepare(const can_sm_cfg_t *cfg, can_sm_prepare_action_t action)
{
	if (cfg == NULL)
		return CAN_SM_PREPARE_FAILED;
	const can_bus_t *actual = NULL;
	switch (cfg->channel) {
#if CONFIG_DRIVER_CAN0 == 1
	case 0: actual = &can0; break;
#endif
#if CONFIG_DRIVER_CAN1 == 1
	case 1: actual = &can1; break;
#endif
#if CONFIG_DRIVER_CAN2 == 1
	case 2: actual = &can2; break;
#endif
#if CONFIG_DRIVER_CAN3 == 1
	case 3: actual = &can3; break;
#endif
	default: return CAN_SM_PREPARE_FAILED;
	}
	if (actual != cfg->bus)
		return CAN_SM_PREPARE_FAILED;
	if (action == CAN_SM_PREPARE_CHECK)
		return CAN_SM_PREPARE_CHECK_OK;
	if (action == CAN_SM_PREPARE_START)
		return CAN_SM_PREPARE_UNPROVEN;
	return CAN_SM_PREPARE_FAILED;
}

can_sm_enable_result_t can_sm_port_enable(const can_sm_cfg_t *cfg)
{
	(void)cfg;
	/* No successful preparation exists on the real EVB in A1. */
	return CAN_SM_ENABLE_FAILED;
}

can_sm_quiesce_result_t can_sm_port_quiesce(const can_sm_cfg_t *cfg,
	can_sm_quiesce_action_t action, const can_sm_stop_guard_t *guard)
{
	(void)cfg;
	(void)guard;
	if (action == CAN_SM_QUIESCE_PREPARE)
		return CAN_SM_QUIESCE_UNSUPPORTED;
	/* No actual stop or preparation has begun. Never assert restoration. */
	return CAN_SM_QUIESCE_UNKNOWN;
}
#endif
