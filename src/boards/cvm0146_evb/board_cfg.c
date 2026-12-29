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
 * A2 probe: CHECK -> pin/bus identity only; START -> startup snapshot + POR policy + standby pad + controller.
 * ENABLE checks normal pad and actual status; CanSM then qualifies the new epoch.
 * After owned failure, CONTAIN -> one standby request + checked pad (not stop proof).
 */
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "ulp/adc.h"
#include "ulp/can.h"
#if CONFIG_TASK_EVB_BODY_DEMO == 1 || CONFIG_TASK_TURN_LAMP == 1 || \
	(CONFIG_TASK_CVM0146_EVB == 1 && CONFIG_CANIF == 1 && CONFIG_DBC == 1 && CONFIG_EVB_RTE == 1)
#define EVB_PRODUCT_FILTERS 1
#include "can_cfg.h"
#endif
#include "ulp/can_trcv.h"
#include "ulp/can_trcv_tja1042.h"
#include "board_cfg.h"
#if CONFIG_CAN_MANAGED == 1
#include "ulp/can_sm.h"
#endif
#if CONFIG_EVB_BODY_DEMO_COLD_PROBE == 1
#include <stdio.h>
#include "ulp/rst.h"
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
	return adc_init(&adc0, &adc0_cfg);
}
#endif

#if CONFIG_DRIVER_ADC1 == 1
int board_adc1_init(void)
{
	return adc_init(&adc1, &adc1_cfg);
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
	cantrcv_tja1042_t *trcv, gpio_t *stb, int rx_pin, int tx_pin)
{
	can_status_t status;
	evb_can_start_t failure = EVB_CAN_PIN_ERROR;

	/* Configure the transceiver first; it stays in standby until the controller is ready. */
	if (cantrcv_cfg(&trcv->base) != CAN_TRCV_OK)
		goto failed;
	if (cantrcv_tja1042_check_stb(trcv, gpio_read_checked(stb)) != CAN_TRCV_OK)
		goto failed;
	if (gpio_cfg_h(rx_pin) != 0)
		goto failed;
	if (gpio_cfg_h(tx_pin) != 0)
		goto failed;
	if (bus->init(cfg) != 0) {
		failure = EVB_CAN_CONTROLLER_ERROR;
		goto failed;
	}
#if EVB_PRODUCT_FILTERS == 1
	/* Install product filters while the transceiver is still in standby. */
	if (can_cfg_install_filters(bus) != 0) {
		failure = EVB_CAN_CONTROLLER_ERROR;
		goto failed;
	}
#endif
	if (bus->status(&status) != 0) {
		failure = EVB_CAN_CONTROLLER_ERROR;
		goto failed;
	}
	/* 配置期间 STB 必须仍为高。切换后只确认 MCU 引脚，不推断总线状态。 */
	if (cantrcv_tja1042_check_stb(trcv, gpio_read_checked(stb)) != CAN_TRCV_OK)
		goto failed;
	if (cantrcv_set(&trcv->base, CAN_TRCV_STATE_NORMAL) != CAN_TRCV_OK)
		goto failed;
	if (cantrcv_tja1042_check_stb(trcv, gpio_read_checked(stb)) != CAN_TRCV_OK)
		goto failed;
	return EVB_CAN_READY;

failed:
	/* CVM0146 init(NULL) masks IRQs and drops previous callbacks, not a hardware reset. */
	(void)bus->init(NULL);
	if (trcv_force_standby(&trcv->base) != 0)
		return EVB_CAN_STANDBY_UNCONFIRMED;
	if (cantrcv_tja1042_check_stb(trcv, gpio_read_checked(stb)) != CAN_TRCV_OK)
		return EVB_CAN_STANDBY_UNCONFIRMED;
	return failure;
}
#endif

int evb_can_init(unsigned required_ports)
{
	unsigned ready_ports = 0;
#if CONFIG_DRIVER_CAN0 == 1 || CONFIG_DRIVER_CAN1 == 1 || CONFIG_DRIVER_CAN2 == 1 || CONFIG_DRIVER_CAN3 == 1
	/* 生成配置只覆盖产品拥有的通道，原始调试口保留板级默认值。 */
#if !defined(CAN0_CONTROLLER_CFG) || (CONFIG_DRIVER_CAN1 == 1 && !defined(CAN1_CONTROLLER_CFG)) || \
	CONFIG_DRIVER_CAN2 == 1 || CONFIG_DRIVER_CAN3 == 1
	can_cfg_t cfg = CAN_CFG_DEF;
	cfg.baud = 500000U;
#endif
#if CONFIG_DRIVER_CAN0 == 1
#ifdef CAN0_CONTROLLER_CFG
	static const can_cfg_t controller0 = CAN0_CONTROLLER_CFG;
	const can_cfg_t *cfg0 = &controller0;
#else
	const can_cfg_t *cfg0 = &cfg;
#endif
	(void)cantrcv_tja1042_init(&can_trcv[0], GPIO_HANDLE(CAN0_STB));
	can_init_status[0] = start_can_port(&can0, cfg0, &can_trcv[0],
		&gpio_CAN0_STB, GPIO_HANDLE(CAN0_RX), GPIO_HANDLE(CAN0_TX));
#endif
#if CONFIG_DRIVER_CAN1 == 1
#ifdef CAN1_CONTROLLER_CFG
	static const can_cfg_t controller1 = CAN1_CONTROLLER_CFG;
	const can_cfg_t *cfg1 = &controller1;
#else
	const can_cfg_t *cfg1 = &cfg;
#endif
	(void)cantrcv_tja1042_init(&can_trcv[1], GPIO_HANDLE(CAN1_STB));
	can_init_status[1] = start_can_port(&can1, cfg1, &can_trcv[1],
		&gpio_CAN1_STB, GPIO_HANDLE(CAN1_RX), GPIO_HANDLE(CAN1_TX));
#endif
#if CONFIG_DRIVER_CAN2 == 1
	(void)cantrcv_tja1042_init(&can_trcv[2], GPIO_HANDLE(CAN2_STB));
	can_init_status[2] = start_can_port(&can2, &cfg, &can_trcv[2],
		&gpio_CAN2_STB, GPIO_HANDLE(CAN2_RX), GPIO_HANDLE(CAN2_TX));
#endif
#if CONFIG_DRIVER_CAN3 == 1
	(void)cantrcv_tja1042_init(&can_trcv[3], GPIO_HANDLE(CAN3_STB));
	can_init_status[3] = start_can_port(&can3, &cfg, &can_trcv[3],
		&gpio_CAN3_STB, GPIO_HANDLE(CAN3_RX), GPIO_HANDLE(CAN3_TX));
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
static bool managed_identity(const can_sm_cfg_t *cfg)
{
	if (cfg == NULL || cfg->bus == NULL)
		return false;
	switch (cfg->channel) {
#if CONFIG_DRIVER_CAN0 == 1
	case 0: return cfg->bus == &can0;
#endif
#if CONFIG_DRIVER_CAN1 == 1
	case 1: return cfg->bus == &can1;
#endif
#if CONFIG_DRIVER_CAN2 == 1
	case 2: return cfg->bus == &can2;
#endif
#if CONFIG_DRIVER_CAN3 == 1
	case 3: return cfg->bus == &can3;
#endif
	default: return false;
	}
}

#if CONFIG_EVB_BODY_DEMO_COLD_PROBE == 1 || CONFIG_EVB_BODY_DEMO_NM_PROBE == 1
typedef struct {
	gpio_t *stb;
	int stb_handle, rx, tx;
} probe_pins_t;

#if CONFIG_EVB_BODY_DEMO_COLD_PROBE == 1
typedef struct {
	bool attempted; /**< @brief Consumed before first side effect; never retried. */
	bool owned;     /**< @brief COLD_PROVEN returned; CanSM owns later cleanup. */
	bool contained; /**< @brief One cleanup attempt, even on failure. */
} probe_port_t;

static probe_port_t cold_ports[2];
#endif

static bool probe_pins(const can_sm_cfg_t *cfg, probe_pins_t *pins)
{
	if (!managed_identity(cfg))
		return false;
	switch (cfg->channel) {
#if CONFIG_DRIVER_CAN0 == 1
	case 0:
		*pins = (probe_pins_t){&gpio_CAN0_STB, GPIO_HANDLE(CAN0_STB),
			GPIO_HANDLE(CAN0_RX), GPIO_HANDLE(CAN0_TX)};
		return true;
#endif
#if CONFIG_DRIVER_CAN1 == 1
	case 1:
		*pins = (probe_pins_t){&gpio_CAN1_STB, GPIO_HANDLE(CAN1_STB),
			GPIO_HANDLE(CAN1_RX), GPIO_HANDLE(CAN1_TX)};
		return true;
#endif
	default:
		return false;
	}
}

#endif

#if CONFIG_EVB_BODY_DEMO_NM_PROBE == 1
/* 独立台架只接收本地唤醒，不把冻结当成低功耗或远程唤醒能力。 */
static bool stopped[2];

static bool bench_standby(unsigned ch, const probe_pins_t *pins)
{
	cantrcv_tja1042_t *trcv = &can_trcv[ch];
	if (trcv_force_standby(&trcv->base) != CAN_TRCV_OK)
		return false;
	return cantrcv_tja1042_check_stb(trcv, gpio_read_checked(pins->stb)) == CAN_TRCV_OK;
}

static can_sm_prepare_result_t bench_start(const can_sm_cfg_t *cfg)
{
	probe_pins_t pins;
	if (!probe_pins(cfg, &pins))
		return CAN_SM_PREPARE_FAILED;
	unsigned ch = cfg->channel;
	cantrcv_tja1042_t *trcv = &can_trcv[ch];
	const can_bus_t *bus = cfg->bus;
	can_status_t status;
	can_sm_prepare_result_t result = CAN_SM_PREPARE_BENCH_ISOLATED;

	if (stopped[ch]) {
		/* 重开沿用冻结的控制器及原滤波，不能重新初始化掩盖旧邮箱。 */
		if (bus->ioctl(CAN_IOCTL_CHECK_FROZEN) != 0)
			goto failed;
		result = CAN_SM_PREPARE_OLD_ISOLATED;
	} else {
		if (cantrcv_tja1042_init(trcv, pins.stb_handle) != CAN_TRCV_OK)
			return CAN_SM_PREPARE_FAILED;
		if (!bench_standby(ch, &pins))
			goto failed;
		if (gpio_cfg_h(pins.rx) != 0 || gpio_cfg_h(pins.tx) != 0)
			goto failed;
		if (bus->init(&cfg->can_cfg) != 0 || can_cfg_install_filters(bus) != 0)
			goto failed;
		if (bus->ioctl(CAN_IOCTL_FREEZE_IDLE) != 0)
			goto failed;
	}
	if (trcv->base.state != CAN_TRCV_STATE_STANDBY)
		goto failed;
	if (cantrcv_tja1042_check_stb(trcv, gpio_read_checked(pins.stb)) != CAN_TRCV_OK)
		goto failed;
	if (bus->ioctl(CAN_IOCTL_RESUME) != 0)
		goto failed;
	if (bus->status(&status) != 0 || status.state != CAN_NODE_ERROR_ACTIVE)
		goto failed;
	stopped[ch] = false;
	return result;

failed:
	(void)bench_standby(ch, &pins);
	return CAN_SM_PREPARE_FAILED;
}

static can_sm_quiesce_result_t bench_stop(const can_sm_cfg_t *cfg,
	can_sm_quiesce_action_t action, const can_sm_stop_guard_t *guard)
{
	probe_pins_t pins;
	if (!probe_pins(cfg, &pins))
		return CAN_SM_QUIESCE_UNKNOWN;
	unsigned ch = cfg->channel;
	const can_bus_t *bus = cfg->bus;
	canif_managed_obs_t obs;
	can_status_t status;

	if (action == CAN_SM_QUIESCE_CONTAIN) {
		if (bench_standby(ch, &pins))
			return CAN_SM_QUIESCE_STANDBY_PAD_HIGH;
		return CAN_SM_QUIESCE_UNKNOWN;
	}
	if (action == CAN_SM_QUIESCE_ABORT)
		return CAN_SM_QUIESCE_RESTORED; /* PREPARE 不动硬件，活动分支已恢复。 */
	if (action == CAN_SM_QUIESCE_PREPARE)
		return CAN_SM_QUIESCE_READY;
	if (action != CAN_SM_QUIESCE_COMMIT || !guard)
		return CAN_SM_QUIESCE_UNKNOWN;
	if (guard->wake_pending || (guard->allowed && guard->requested))
		return CAN_SM_QUIESCE_ACTIVITY;

	/* 先冻结再复核软件队列，避免快照到冻结之间的最后一帧被漏掉。 */
	int idle = bus->ioctl(CAN_IOCTL_FREEZE_IDLE);
	if (idle < 0 || canif_managed_observe(ch, &obs) != 0)
		goto failed;
	if (bus->status(&status) != 0 || status.state != CAN_NODE_ERROR_ACTIVE)
		goto failed;
	if (status.bus_off_generation != obs.bus_off_generation || (status.events & CAN_ERR_OVERFLOW))
		goto failed;
	if (idle != 0 || obs.rx_pending || obs.rx_loss || obs.tx_pending) {
		if (bus->ioctl(CAN_IOCTL_RESUME) != 0)
			goto failed;
		return CAN_SM_QUIESCE_ACTIVITY;
	}
	if (!bench_standby(ch, &pins))
		return CAN_SM_QUIESCE_UNKNOWN;
	if (bus->ioctl(CAN_IOCTL_CHECK_FROZEN) != 0)
		return CAN_SM_QUIESCE_UNKNOWN;
	stopped[ch] = true;
	return CAN_SM_QUIESCE_STOP_CONFIRMED;

failed:
	(void)bench_standby(ch, &pins);
	return CAN_SM_QUIESCE_UNKNOWN;
}
#endif

#if CONFIG_EVB_BODY_DEMO_COLD_PROBE == 1
static bool cold_reset(uint16_t flags)
{
	/* RM V2.5 pp249-250 and the existing EVB reset-image policy.
	 * This UFM recent mask contains SDK-supported sources, not a raw register,
	 * sticky history or mailbox proof. */
	const uint16_t por = 1U << RST_CAUSE_POR;
	const uint16_t power_on_image = por | (1U << RST_CAUSE_LVR)
		| (1U << RST_CAUSE_PIN);
	return flags == por || flags == power_on_image;
}

static void probe_log(unsigned ch, const char *stage, unsigned result, int pad,
	const can_status_t *status)
{
	if (status == NULL) {
		printf("A2 ch=%u %s result=%u pad=%d status=unknown\n", ch, stage, result, pad);
		return;
	}
	printf("A2 ch=%u %s result=%u pad=%d state=%u generation=%lu\n",
		ch, stage, result, pad, (unsigned)status->state,
		(unsigned long)status->bus_off_generation);
}

/* One attempt only. A cached STANDBY command cannot stand in for actual pad HIGH. */
static can_sm_quiesce_result_t probe_contain(unsigned ch, const probe_pins_t *pins)
{
	probe_port_t *port = &cold_ports[ch];
	if (!port->attempted || port->contained)
		return CAN_SM_QUIESCE_UNKNOWN;
	port->contained = true;
	cantrcv_t *trcv = &can_trcv[ch].base;
	int rc;
	if (trcv->state == CAN_TRCV_STATE_UNINIT || trcv->state == CAN_TRCV_STATE_UNKNOWN)
		rc = cantrcv_cfg(trcv);
	else
		rc = cantrcv_set(trcv, CAN_TRCV_STATE_STANDBY);
	int pad = gpio_read_checked(pins->stb);
	can_sm_quiesce_result_t result = CAN_SM_QUIESCE_UNKNOWN;
	if (rc == CAN_TRCV_OK && cantrcv_tja1042_check_stb(&can_trcv[ch], pad) == CAN_TRCV_OK)
		result = CAN_SM_QUIESCE_STANDBY_PAD_HIGH;
	probe_log(ch, "contain", (unsigned)result, pad, NULL);
	return result;
}

static can_sm_prepare_result_t probe_start(const can_sm_cfg_t *cfg, const probe_pins_t *pins)
{
	unsigned ch = cfg->channel;
	probe_port_t *port = &cold_ports[ch];
	rst_snapshot_t snapshot;
	if (!rst_get_snapshot(&snapshot)) {
		printf("A2 ch=%u reset_snapshot=unavailable\n", ch);
		probe_log(ch, "prepare", CAN_SM_PREPARE_UNPROVEN, -1, NULL);
		return CAN_SM_PREPARE_UNPROVEN;
	}
	printf("A2 ch=%u reset_sources=%08lx\n", ch, (unsigned long)snapshot.recent_mask);
	printf("A2 ch=%u reset_sticky=%08lx reset_primary=%u\n", ch,
		(unsigned long)snapshot.sticky_mask, (unsigned)rst_primary(snapshot.recent_mask));

	/* The isolated firmware owns this path from sys_init to comm_init;
	 * a prior board attempt or already consumed proof cannot be reused. */
	if (!cold_reset(snapshot.recent_mask) || can_init_status[ch] != EVB_CAN_NOT_STARTED || port->attempted) {
		probe_log(ch, "prepare", CAN_SM_PREPARE_UNPROVEN, -1, NULL);
		return CAN_SM_PREPARE_UNPROVEN;
	}
	port->attempted = true;
	cantrcv_tja1042_t *trcv = &can_trcv[ch];
	int pad = -1;
	can_status_t status;
	const can_status_t *sample = NULL;
	if (cantrcv_tja1042_init(trcv, pins->stb_handle) != CAN_TRCV_OK) {
		probe_log(ch, "trcv_init", CAN_SM_PREPARE_FAILED, pad, NULL);
		return CAN_SM_PREPARE_FAILED;
	}
	const char *stage = "trcv_cfg";
	if (cantrcv_cfg(&trcv->base) != CAN_TRCV_OK)
		goto failed;
	stage = "standby_pad";
	pad = gpio_read_checked(pins->stb);
	if (cantrcv_tja1042_check_stb(trcv, pad) != CAN_TRCV_OK)
		goto failed;
	stage = "rx_pin";
	if (gpio_cfg_h(pins->rx) != 0)
		goto failed;
	stage = "tx_pin";
	if (gpio_cfg_h(pins->tx) != 0)
		goto failed;
	/* The original Configure sequence clears CAN RAM; POR alone does not. */
	stage = "controller_init";
	if (cfg->bus->init(&cfg->can_cfg) != 0)
		goto failed;
#if CONFIG_TASK_EVB_BODY_DEMO == 1
	stage = "controller_filters";
	if (can_cfg_install_filters(cfg->bus) != 0)
		goto failed;
#endif
	stage = "controller_status";
	if (cfg->bus->status(&status) != 0)
		goto failed;
	sample = &status;
	stage = "standby_pad_after_config";
	pad = gpio_read_checked(pins->stb);
	if (cantrcv_tja1042_check_stb(trcv, pad) != CAN_TRCV_OK)
		goto failed;
	stage = "controller_active";
	if (status.state != CAN_NODE_ERROR_ACTIVE)
		goto failed;
	port->owned = true;
	probe_log(ch, "prepare", CAN_SM_PREPARE_COLD_PROVEN, pad, &status);
	return CAN_SM_PREPARE_COLD_PROVEN;

failed:
	/* START has not transferred ownership. The board cleans up exactly once. */
	probe_log(ch, stage, CAN_SM_PREPARE_FAILED, pad, sample);
	(void)probe_contain(ch, pins);
	return CAN_SM_PREPARE_FAILED;
}
#endif /* CONFIG_EVB_BODY_DEMO_COLD_PROBE */

can_sm_prepare_result_t can_sm_port_prepare(const can_sm_cfg_t *cfg, can_sm_prepare_action_t action)
{
	if (!managed_identity(cfg))
		return CAN_SM_PREPARE_FAILED;
#if CONFIG_EVB_BODY_DEMO_COLD_PROBE == 1
	probe_pins_t pins;
	if (!probe_pins(cfg, &pins))
		return CAN_SM_PREPARE_FAILED;
#endif
	/* CHECK performs no CAN hardware operation, even on rejected POR. */
	if (action == CAN_SM_PREPARE_CHECK)
		return CAN_SM_PREPARE_CHECK_OK;
	if (action != CAN_SM_PREPARE_START)
		return CAN_SM_PREPARE_FAILED;
#if CONFIG_EVB_BODY_DEMO_COLD_PROBE == 1
	return probe_start(cfg, &pins);
#elif CONFIG_EVB_BODY_DEMO_NM_PROBE == 1
	return bench_start(cfg);
#else
	return CAN_SM_PREPARE_UNPROVEN;
#endif
}

can_sm_enable_result_t can_sm_port_enable(const can_sm_cfg_t *cfg)
{
#if CONFIG_EVB_BODY_DEMO_COLD_PROBE == 1
	probe_pins_t pins;
	if (!probe_pins(cfg, &pins))
		return CAN_SM_ENABLE_FAILED;
	unsigned ch = cfg->channel;
	probe_port_t *port = &cold_ports[ch];
	if (!port->owned || port->contained)
		return CAN_SM_ENABLE_FAILED;
	/* After COLD_PROVEN only CanSM may request CONTAIN after failure. */
	if (cantrcv_set(&can_trcv[ch].base, CAN_TRCV_STATE_NORMAL) != CAN_TRCV_OK) {
		probe_log(ch, "enable", CAN_SM_ENABLE_FAILED, -1, NULL);
		return CAN_SM_ENABLE_FAILED;
	}
	int pad = gpio_read_checked(pins.stb);
	int pad_result = cantrcv_tja1042_check_stb(&can_trcv[ch], pad);
	can_status_t status;
	if (cfg->bus->status(&status) != 0) {
		probe_log(ch, "enable", CAN_SM_ENABLE_FAILED, pad, NULL);
		return CAN_SM_ENABLE_FAILED;
	}
	can_sm_enable_result_t result = CAN_SM_ENABLE_FAILED;
	if (pad_result == CAN_TRCV_OK && status.state == CAN_NODE_ERROR_ACTIVE)
		result = CAN_SM_ENABLE_OK;
	probe_log(ch, "enable", (unsigned)result, pad, &status);
	return result;
#elif CONFIG_EVB_BODY_DEMO_NM_PROBE == 1
	probe_pins_t pins;
	can_status_t status;
	if (!probe_pins(cfg, &pins))
		return CAN_SM_ENABLE_FAILED;
	cantrcv_tja1042_t *trcv = &can_trcv[cfg->channel];
	if (cantrcv_set(&trcv->base, CAN_TRCV_STATE_NORMAL) != CAN_TRCV_OK)
		return CAN_SM_ENABLE_FAILED;
	if (cantrcv_tja1042_check_stb(trcv, gpio_read_checked(pins.stb)) != CAN_TRCV_OK)
		return CAN_SM_ENABLE_FAILED;
	if (cfg->bus->status(&status) != 0 || status.state != CAN_NODE_ERROR_ACTIVE)
		return CAN_SM_ENABLE_FAILED;
	return CAN_SM_ENABLE_OK;
#else
	(void)cfg;
	return CAN_SM_ENABLE_FAILED;
#endif
}

can_sm_quiesce_result_t can_sm_port_quiesce(const can_sm_cfg_t *cfg,
	can_sm_quiesce_action_t action, const can_sm_stop_guard_t *guard)
{
#if CONFIG_EVB_BODY_DEMO_NM_PROBE == 1
	return bench_stop(cfg, action, guard);
#endif
	(void)guard;
	if (action == CAN_SM_QUIESCE_CONTAIN) {
#if CONFIG_EVB_BODY_DEMO_COLD_PROBE == 1
		probe_pins_t pins;
		if (!probe_pins(cfg, &pins))
			return CAN_SM_QUIESCE_UNKNOWN;
		if (!cold_ports[cfg->channel].owned)
			return CAN_SM_QUIESCE_UNKNOWN;
		return probe_contain(cfg->channel, &pins);
#else
		(void)cfg;
		return CAN_SM_QUIESCE_UNSUPPORTED;
#endif
	}
	(void)cfg;
	if (action == CAN_SM_QUIESCE_PREPARE)
		return CAN_SM_QUIESCE_UNSUPPORTED;
	/* No actual stop or preparation has begun. Never assert restoration. */
	return CAN_SM_QUIESCE_UNKNOWN;
}
#endif
