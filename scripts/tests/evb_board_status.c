/**
 * @file    evb_board_status.c
 * @brief   Exercise the real board startup against deterministic pin and CAN backends.
 * @author  binbina <qingbinjia@qq.com>
 */
#include <assert.h>
#include <stddef.h>
#include <string.h>

#define CONFIG_DRIVER_GPIO 1
#define CONFIG_DRIVER_CAN0 (TEST_CAN_COUNT > 0)
#define CONFIG_DRIVER_CAN1 (TEST_CAN_COUNT > 1)
#define CONFIG_DRIVER_CAN2 (TEST_CAN_COUNT > 2)
#define CONFIG_DRIVER_CAN3 (TEST_CAN_COUNT > 3)
#define GPIO_DECLARE_INV(...)
#define GPIO_DECLARE_AF3(...)
#define GPIO_DECLARE_AF5(...)
typedef const struct { int handle; } gpio_t;
#define GPIO_DECLARE(mode, bind, name) enum { INITIAL_##name = mode }; gpio_t gpio_##name = {ID_##name};
#define GPIO_HANDLE(name) ID_##name
#define GPIO_PP1 1
#define GPIO_PP0 0
#define CAN_CFG_DEF {0}

#if TEST_CAN_COUNT > 0
enum {
    ID_CAN0_STB, ID_CAN0_RX, ID_CAN0_TX,
    ID_CAN1_STB, ID_CAN1_RX, ID_CAN1_TX,
    ID_CAN2_STB, ID_CAN2_RX, ID_CAN2_TX,
    ID_CAN3_STB, ID_CAN3_RX, ID_CAN3_TX
};

typedef struct { unsigned baud; } can_cfg_t;
typedef int can_status_t;
typedef struct {
    int (*init)(const can_cfg_t *);
    int (*status)(can_status_t *);
} can_bus_t;

enum fault { NO_FAULT, STB_CFG, RX_MUX, TX_MUX, ACTIVATE, INIT_FAILED, CONTROLLER };
enum ev {
    EV_STB_CFG = 1,
    EV_STB_STANDBY,
    EV_RX_CFG,
    EV_TX_CFG,
    EV_INIT,
    EV_INIT_NULL,
    EV_STATUS,
    EV_STB_NORMAL,
};

static enum fault inject;
static unsigned fault_channel, fallback_fails;
static unsigned starts[4], discards[4], standby_requests[4], checked[4];
static int level[4];
static unsigned pad_reads[4], bad_read;
static int bad_level;

static int gpio_read_checked(gpio_t *pin)
{
    unsigned ch = (unsigned)pin->handle / 3U;
    assert(ch < TEST_CAN_COUNT && pin->handle % 3 == 0);
    ++pad_reads[ch];
    if (ch == fault_channel && pad_reads[ch] == bad_read)
        return bad_level;
    return level[ch];
}
static unsigned events[4][16], nevents[4];

static void log_event(unsigned ch, enum ev event)
{
    assert(nevents[ch] < 16U);
    events[ch][nevents[ch]++] = (unsigned)event;
}

int gpio_cfg_h(int pin)
{
    const unsigned ch = (unsigned)pin / 3U;
    const unsigned role = (unsigned)pin % 3U;

    assert(ch < TEST_CAN_COUNT);
    if (role == 0U) {
        ++standby_requests[ch];
        log_event(ch, EV_STB_CFG);
        if (inject == STB_CFG && ch == fault_channel && standby_requests[ch] == 1U)
            return -1;
        if (discards[ch] > 0U && fallback_fails && ch == fault_channel)
            return -1;
        level[ch] = 1;
        return 0;
    }
    assert(level[ch] == 1); /* RX/TX mux only while the transceiver is in standby */
    if (role == 1U) {
        log_event(ch, EV_RX_CFG);
        if (inject == RX_MUX && ch == fault_channel)
            return -1;
    } else {
        log_event(ch, EV_TX_CFG);
        if (inject == TX_MUX && ch == fault_channel)
            return -1;
    }
    return 0;
}

int gpio_set_h(int pin, int high)
{
    const unsigned ch = (unsigned)pin / 3U;

    assert((unsigned)pin % 3U == 0U);
    if (high != 0) {
        log_event(ch, EV_STB_STANDBY);
        assert(level[ch] == 1);
        return 0;
    }
    log_event(ch, EV_STB_NORMAL);
    assert(level[ch] == 1);
    if (inject == ACTIVATE && ch == fault_channel)
        return -1;
    level[ch] = 0;
    return 0;
}

static int init_port(unsigned ch, const can_cfg_t *cfg)
{
    if (cfg == NULL) {
        log_event(ch, EV_INIT_NULL);
        ++discards[ch];
        return -1;
    }
    log_event(ch, EV_INIT);
    assert(level[ch] == 1 && cfg->baud == 500000U);
    ++starts[ch];
    if (ch == fault_channel && inject == INIT_FAILED)
        return -1;
    return 0;
}

static int read_status(unsigned ch, can_status_t *out)
{
    assert(out != NULL);
    log_event(ch, EV_STATUS);
    ++checked[ch];
    if (ch == fault_channel && inject == CONTROLLER)
        return -1;
    return 0;
}
#define BUS(n) \
    static int init##n(const can_cfg_t *cfg) { return init_port(n, cfg); } \
    static int status##n(can_status_t *out) { return read_status(n, out); } \
    static const can_bus_t can##n = {init##n, status##n}
BUS(0);
#if TEST_CAN_COUNT == 4
BUS(1);
BUS(2);
BUS(3);
#endif
#endif

#if TEST_CAN_COUNT > 0
#include "ulp/can_trcv.h"

/* UNKNOWN rejects NORMAL before it reaches GPIO. Observe requests as well as pins. */
static unsigned normal_requests;

static int observe_mode_request(cantrcv_t *trcv, cantrcv_state_t mode)
{
    if (mode == CAN_TRCV_STATE_NORMAL)
        ++normal_requests;
    return cantrcv_set(trcv, mode);
}

#define cantrcv_set observe_mode_request
#endif
#include "board_cfg.c"
#undef cantrcv_set

#if TEST_CAN_COUNT > 0
static void reset_observers(void)
{
    normal_requests = 0;
    memset(pad_reads, 0, sizeof(pad_reads));
    memset(starts, 0, sizeof(starts));
    memset(discards, 0, sizeof(discards));
    memset(standby_requests, 0, sizeof(standby_requests));
    memset(checked, 0, sizeof(checked));
    memset(level, 0, sizeof(level));
    memset(events, 0, sizeof(events));
    memset(nevents, 0, sizeof(nevents));
}

static void expect_events(unsigned ch, const unsigned *seq, unsigned n)
{
    assert(nevents[ch] == n);
    for (unsigned i = 0; i < n; ++i)
        assert(events[ch][i] == seq[i]);
}
#endif

int main(void)
{
#if TEST_CAN_COUNT > 0
    const unsigned available = (1U << TEST_CAN_COUNT) - 1U;
    static const unsigned ready_seq[] = {
        EV_STB_CFG, EV_STB_STANDBY, EV_RX_CFG, EV_TX_CFG,
        EV_INIT, EV_STATUS, EV_STB_NORMAL,
    };
    static const unsigned stb_cfg_seq[] = {
        EV_STB_CFG, EV_INIT_NULL, EV_STB_CFG, EV_STB_STANDBY,
    };
    static const unsigned rx_seq[] = {
        EV_STB_CFG, EV_STB_STANDBY, EV_RX_CFG, EV_INIT_NULL,
    };
    static const unsigned tx_seq[] = {
        EV_STB_CFG, EV_STB_STANDBY, EV_RX_CFG, EV_TX_CFG, EV_INIT_NULL,
    };
    static const unsigned activate_seq[] = {
        EV_STB_CFG, EV_STB_STANDBY, EV_RX_CFG, EV_TX_CFG,
        EV_INIT, EV_STATUS, EV_STB_NORMAL, EV_INIT_NULL,
        EV_STB_CFG, EV_STB_STANDBY,
    };
    static const unsigned controller_seq[] = {
        EV_STB_CFG, EV_STB_STANDBY, EV_RX_CFG, EV_TX_CFG,
        EV_INIT, EV_STATUS, EV_INIT_NULL,
    };

    assert(INITIAL_CAN0_STB == GPIO_PP1);
#if TEST_CAN_COUNT == 4
    assert(INITIAL_CAN1_STB == GPIO_PP1 && INITIAL_CAN2_STB == GPIO_PP1 && INITIAL_CAN3_STB == GPIO_PP1);
#endif
    for (fault_channel = 0; fault_channel < TEST_CAN_COUNT; ++fault_channel) {
        for (inject = NO_FAULT; inject <= CONTROLLER; ++inject) {
            for (unsigned required = 0; required < 16; ++required) {
                reset_observers();
                unsigned ready = available;
                if (inject != NO_FAULT)
                    ready &= ~(1U << fault_channel);
                assert((evb_can_init(required) == 0) == ((required & ready) == required));
                unsigned expected_normal = TEST_CAN_COUNT;
                if (inject != NO_FAULT && inject != ACTIVATE)
                    --expected_normal;
                assert(normal_requests == expected_normal);
                for (unsigned ch = 0; ch < TEST_CAN_COUNT; ++ch) {
                    if (ready & (1U << ch)) {
                        assert(can_init_status[ch] == EVB_CAN_READY);
                        assert(starts[ch] == 1 && checked[ch] == 1 && discards[ch] == 0);
                        assert(standby_requests[ch] == 1 && level[ch] == 0);
                        expect_events(ch, ready_seq, sizeof ready_seq / sizeof ready_seq[0]);
                    } else if (inject == INIT_FAILED) {
                        assert(can_init_status[ch] == EVB_CAN_CONTROLLER_ERROR);
                        assert(starts[ch] == 1 && checked[ch] == 0);
                        assert(discards[ch] == 1 && level[ch] == 1);
                    } else if (inject == CONTROLLER) {
                        assert(can_init_status[ch] == EVB_CAN_CONTROLLER_ERROR);
                        assert(starts[ch] == 1 && checked[ch] == 1);
                        /* The transceiver is already in STANDBY; no pin is rewritten. */
                        assert(discards[ch] == 1 && standby_requests[ch] == 1 && level[ch] == 1);
                        expect_events(ch, controller_seq, sizeof controller_seq / sizeof controller_seq[0]);
                    } else if (inject == ACTIVATE) {
                        /* Standby must be requested again after a failed normal switch. */
                        assert(can_init_status[ch] == EVB_CAN_PIN_ERROR);
                        assert(starts[ch] == 1 && checked[ch] == 1);
                        assert(discards[ch] == 1 && standby_requests[ch] == 2 && level[ch] == 1);
                        expect_events(ch, activate_seq, sizeof activate_seq / sizeof activate_seq[0]);
                    } else {
                        assert(can_init_status[ch] == EVB_CAN_PIN_ERROR);
                        assert(starts[ch] == 0 && checked[ch] == 0);
                        assert(discards[ch] == 1 && level[ch] == 1);
                        if (inject == STB_CFG)
                            assert(standby_requests[ch] == 2);
                        else /* RX/TX failure: the transceiver stayed in STANDBY. */
                            assert(standby_requests[ch] == 1);
                        if (inject == STB_CFG)
                            expect_events(ch, stb_cfg_seq, sizeof stb_cfg_seq / sizeof stb_cfg_seq[0]);
                        else if (inject == RX_MUX)
                            expect_events(ch, rx_seq, sizeof rx_seq / sizeof rx_seq[0]);
                        else
                            expect_events(ch, tx_seq, sizeof tx_seq / sizeof tx_seq[0]);
                    }
                }
            }
        }
    }
    /* First standby, standby after filters, then NORMAL. No failed pad admits CAN0. */
    fault_channel = 0;
    inject = NO_FAULT;
    for (bad_read = 1; bad_read <= 3; ++bad_read) {
        for (int mismatch = 0; mismatch < 2; ++mismatch) {
            reset_observers();
            bad_level = -1;
            if (mismatch)
                bad_level = (bad_read == 3U);
            assert(evb_can_init(1U) != 0);
            assert(can_init_status[0] == EVB_CAN_PIN_ERROR);
            assert(level[0] == 1 && discards[0] == 1 && standby_requests[0] == 2);
            assert(pad_reads[0] == bad_read + 1U);
            assert(starts[0] == (bad_read != 1U));
            assert(normal_requests == TEST_CAN_COUNT - (bad_read < 3U));
        }
    }
    reset_observers();
    inject = CONTROLLER;
    bad_read = 2U;
    bad_level = -1;
    assert(evb_can_init(1U) != 0);
    assert(can_init_status[0] == EVB_CAN_STANDBY_UNCONFIRMED);
    assert(can_trcv[0].base.state == CAN_TRCV_STATE_UNKNOWN);
    bad_read = 0;
    reset_observers();
    inject = ACTIVATE;
    fault_channel = 0;
    fallback_fails = 1;
    assert(evb_can_init(1U) != 0);
    /* One activation attempt per port. Never request NORMAL during cleanup. */
    assert(normal_requests == TEST_CAN_COUNT);
    assert(can_init_status[0] == EVB_CAN_STANDBY_UNCONFIRMED && level[0] == 1);
    reset_observers();
    inject = NO_FAULT;
    fallback_fails = 0;
    assert(evb_can_init(1U) == 0 && can_init_status[0] == EVB_CAN_READY);
#else
    assert(evb_can_init(0) == 0 && evb_can_init(1) != 0);
#endif
    return 0;
}
