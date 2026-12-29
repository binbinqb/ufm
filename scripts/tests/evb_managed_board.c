/**
 * @file    evb_managed_board.c
 * @brief   Exercise the real EVB managed role and TJA1042 with a synthetic reset source and pins.
 * @details Fake GPIO pad reads and CAN status are independent from request acceptance.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-25
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "ulp/can_sm.h"
#include "board_cfg.h"
#if CONFIG_EVB_BODY_DEMO_COLD_PROBE == 1
#include "ulp/rst.h"
#endif

typedef char reset_enum_count_check[1 / (RESETDRV_SOURCE_NUM == 14)];
typedef char reset_enum_por_check[1 / (RESETDRV_SOURCE_POR == 13)];
typedef char reset_enum_lvr_check[1 / (RESETDRV_SOURCE_LVR == 12)];
typedef char reset_enum_pin_check[1 / (RESETDRV_SOURCE_PIN == 3)];

#define SOURCE_BIT(source) (1U << (unsigned)(source))

typedef struct {
    unsigned cfg, high, low, reads, rx, tx, init, status;
    int level, read_override;
    bool fail_cfg, fail_high, fail_low, fail_rx, fail_tx, fail_init, fail_filter, fail_status;
    can_node_state_t state;
} pin_model_t;

static pin_model_t model[2];
static uint32_t sources, sticky_sources;
static unsigned reset_reads[RESETDRV_SOURCE_NUM];
static unsigned sticky_reads[RESETDRV_SOURCE_NUM];
McuType cvm_mcu;

bool ResetDrv_IsResetCaused(const ResetDrvType *obj, ResetDrv_SourceType source)
{
    assert(obj == &cvm_mcu.resetDrv);
    assert((unsigned)source < RESETDRV_SOURCE_NUM);
    ++reset_reads[source];
    return (sources & SOURCE_BIT(source)) != 0U;
}

bool ResetDrv_IsResetSticky(const ResetDrvType *obj, ResetDrv_SourceType source)
{
    assert(obj == &cvm_mcu.resetDrv);
    assert((unsigned)source < RESETDRV_SOURCE_NUM);
    ++sticky_reads[source];
    return (sticky_sources & SOURCE_BIT(source)) != 0U;
}

static void check_reads(unsigned expected)
{
    for (unsigned i = 0; i < RESETDRV_SOURCE_NUM; ++i) {
        assert(reset_reads[i] == expected);
        assert(sticky_reads[i] == expected);
    }
}

int gpio_cfg_h(int handle)
{
    assert(handle >= 0 && handle < 6);
    unsigned ch = (unsigned)handle / 3U;
    pin_model_t *p = &model[ch];
    switch ((unsigned)handle % 3U) {
    case 0:
        ++p->cfg;
        if (p->fail_cfg)
            return -1;
        p->level = 1;
        break;
    case 1:
        ++p->rx;
        assert(p->level == 1);
        if (p->fail_rx)
            return -1;
        break;
    case 2:
        ++p->tx;
        assert(p->level == 1);
        if (p->fail_tx)
            return -1;
        break;
    }
    return 0;
}

int gpio_set_h(int handle, int high)
{
    assert(handle == ID_CAN0_STB || handle == ID_CAN1_STB);
    pin_model_t *p = &model[(unsigned)handle / 3U];
    if (high != 0) {
        ++p->high;
        if (p->fail_high)
            return -1;
    } else {
        ++p->low;
        if (p->fail_low)
            return -1;
    }
    p->level = high;
    return 0;
}

int gpio_read_checked(gpio_t *pin)
{
    assert(pin != NULL);
    assert(pin->handle == ID_CAN0_STB || pin->handle == ID_CAN1_STB);
    pin_model_t *p = &model[(unsigned)pin->handle / 3U];
    ++p->reads;
    if (p->read_override != -2)
        return p->read_override;
    return p->level;
}

static int init_port(unsigned ch, const can_cfg_t *cfg)
{
    assert(cfg != NULL && cfg->baud == 500000U);
    assert(model[ch].level == 1 && model[ch].cfg && model[ch].high);
    assert(model[ch].rx && model[ch].tx);
    ++model[ch].init;
    if (model[ch].fail_init)
        return CAN_INIT_FREEZE;
    return CAN_INIT_OK;
}

static int status_port(unsigned ch, can_status_t *out)
{
    assert(model[ch].init == 1U);
    ++model[ch].status;
    if (model[ch].fail_status)
        return -1;
    *out = (can_status_t){.state = model[ch].state, .bus_off_generation = 7U};
    return 0;
}

static int filter_port(unsigned ch, const can_filter_t *filters, int count)
{
    pin_model_t *p = &model[ch];
    assert(p->level == 1 && p->init == 1U && p->status == 0U);
    assert(filters != NULL && count == (int)ch + 1);
    assert(filters[0].cid == 0x120U + ch * 0x100U);
    if (ch == 1U)
        assert(filters[1].cid == 0x221U);
    for (int i = 0; i < count; ++i)
        assert(filters[i].msk == (CAN_MSK_IDE | CAN_MSK_RTR | CAN_MSK_SID));
    if (p->fail_filter)
        return -1;
    return 0;
}

static int filter0(const can_filter_t *f, int n) { return filter_port(0, f, n); }
static int filter1(const can_filter_t *f, int n) { return filter_port(1, f, n); }
static int init0(const can_cfg_t *cfg) { return init_port(0, cfg); }
static int init1(const can_cfg_t *cfg) { return init_port(1, cfg); }
static int status0(can_status_t *out) { return status_port(0, out); }
static int status1(can_status_t *out) { return status_port(1, out); }

const can_bus_t can0 = {.init = init0, .filt = filter0, .status = status0};
const can_bus_t can1 = {.init = init1, .filt = filter1, .status = status1};

static const can_sm_cfg_t cfg[] = {
    {.channel = 0, .bus = &can0, .can_cfg = CAN_CFG_DEF, .stop_budget_ms = 50},
    {.channel = 1, .bus = &can1, .can_cfg = CAN_CFG_DEF, .stop_budget_ms = 50}
};

static unsigned traffic(unsigned ch)
{
    pin_model_t *p = &model[ch];
    return p->cfg + p->high + p->low + p->reads + p->rx + p->tx + p->init + p->status;
}

static void setup(void)
{
    sources = SOURCE_BIT(RESETDRV_SOURCE_POR);
    sticky_sources = SOURCE_BIT(RESETDRV_SOURCE_POR) | SOURCE_BIT(RESETDRV_SOURCE_FLS_INITIAL);
    model[0].read_override = -2;
    model[1].read_override = -2;
}

static void test_mask(uint32_t mask)
{
    sources = mask;
    const uint32_t por = SOURCE_BIT(RESETDRV_SOURCE_POR);
    const uint32_t triple = por | SOURCE_BIT(RESETDRV_SOURCE_LVR) | SOURCE_BIT(RESETDRV_SOURCE_PIN);
    bool allowed = mask == por || mask == triple;
#if CONFIG_EVB_BODY_DEMO_COLD_PROBE == 1
    rst_capture_startup();
#else
    allowed = false;
#endif
    can_sm_cfg_t wrong = cfg[0];
    wrong.bus = &can1;
    assert(can_sm_port_prepare(&wrong, CAN_SM_PREPARE_CHECK) != CAN_SM_PREPARE_CHECK_OK);
    assert(can_sm_port_prepare(&wrong, CAN_SM_PREPARE_START) != CAN_SM_PREPARE_COLD_PROVEN);
    assert(can_sm_port_prepare(&cfg[0], CAN_SM_PREPARE_CHECK) == CAN_SM_PREPARE_CHECK_OK);
    assert(can_sm_port_enable(&cfg[0]) == CAN_SM_ENABLE_FAILED);
    assert(can_sm_port_quiesce(&wrong, CAN_SM_QUIESCE_CONTAIN, NULL) != CAN_SM_QUIESCE_STANDBY_PAD_HIGH);
    assert(can_sm_port_quiesce(&cfg[0], CAN_SM_QUIESCE_CONTAIN, NULL) != CAN_SM_QUIESCE_STANDBY_PAD_HIGH);
    assert(!traffic(0) && !traffic(1));

    can_sm_prepare_result_t r = can_sm_port_prepare(&cfg[0], CAN_SM_PREPARE_START);
    if (!allowed) {
        assert(r == CAN_SM_PREPARE_UNPROVEN);
        assert(can_sm_port_prepare(&cfg[1], CAN_SM_PREPARE_START) == CAN_SM_PREPARE_UNPROVEN);
        assert(!traffic(0) && !traffic(1));
        return;
    }
    assert(r == CAN_SM_PREPARE_COLD_PROVEN);
    check_reads(1U);
    assert(model[0].init == 1U && model[0].level == 1 && !traffic(1));
    const unsigned before = traffic(0);
    assert(can_sm_port_prepare(&cfg[0], CAN_SM_PREPARE_START) != CAN_SM_PREPARE_COLD_PROVEN);
    assert(traffic(0) == before);
    assert(can_sm_port_prepare(&cfg[1], CAN_SM_PREPARE_START) == CAN_SM_PREPARE_COLD_PROVEN);
    assert(can_sm_port_enable(&cfg[1]) == CAN_SM_ENABLE_OK && model[1].level == 0);
    const can_sm_stop_guard_t guard = {.status_known = true};
    assert(can_sm_port_quiesce(&cfg[0], CAN_SM_QUIESCE_PREPARE, &guard) == CAN_SM_QUIESCE_UNSUPPORTED);
}

static void test_start_failure(const char *which)
{
    pin_model_t *p = &model[0];
    if (strcmp(which, "cfg") == 0)
        p->fail_cfg = true;
    else if (strcmp(which, "high") == 0)
        p->fail_high = true;
    else if (strcmp(which, "pad-low") == 0)
        p->read_override = 0;
    else if (strcmp(which, "pad-error") == 0)
        p->read_override = -1;
    else if (strcmp(which, "rx") == 0)
        p->fail_rx = true;
    else if (strcmp(which, "tx") == 0)
        p->fail_tx = true;
    else if (strcmp(which, "init") == 0)
        p->fail_init = true;
    else if (strcmp(which, "filter") == 0)
        p->fail_filter = true;
    else if (strcmp(which, "status") == 0)
        p->fail_status = true;
    else if (strcmp(which, "passive") == 0)
        p->state = CAN_NODE_ERROR_PASSIVE;
    else
        assert(false);
    assert(can_sm_port_prepare(&cfg[0], CAN_SM_PREPARE_START) != CAN_SM_PREPARE_COLD_PROVEN);
    assert(p->low == 0U && !traffic(1));
    if (p->fail_init || p->fail_filter)
        assert(p->init == 1U && p->status == 0U);
    /* At most the initial attempt and one internal recovery of the STB request. */
    assert(p->cfg <= 2U && p->high <= 2U && p->init <= 1U);
    const unsigned before = traffic(0);
    assert(can_sm_port_prepare(&cfg[0], CAN_SM_PREPARE_START) != CAN_SM_PREPARE_COLD_PROVEN);
    assert(can_sm_port_enable(&cfg[0]) == CAN_SM_ENABLE_FAILED);
    assert(can_sm_port_quiesce(&cfg[0], CAN_SM_QUIESCE_CONTAIN, NULL) == CAN_SM_QUIESCE_UNKNOWN);
    assert(traffic(0) == before);
    assert(can_sm_port_prepare(&cfg[1], CAN_SM_PREPARE_START) == CAN_SM_PREPARE_COLD_PROVEN);
    assert(can_sm_port_enable(&cfg[1]) == CAN_SM_ENABLE_OK);
}

static void test_contain(const char *which)
{
    pin_model_t *p = &model[0];
    assert(can_sm_port_prepare(&cfg[0], CAN_SM_PREPARE_START) == CAN_SM_PREPARE_COLD_PROVEN);
    if (strcmp(which, "cached-low") == 0 || strcmp(which, "cached-error") == 0 ||
        strcmp(which, "cached-high") == 0) {
        p->read_override = 0;
        if (strcmp(which, "cached-error") == 0)
            p->read_override = -1;
        if (strcmp(which, "cached-high") == 0)
            p->read_override = 1;
        unsigned writes = p->high;
        can_sm_quiesce_result_t result = can_sm_port_quiesce(&cfg[0], CAN_SM_QUIESCE_CONTAIN, NULL);
        if (p->read_override == 1)
            assert(result == CAN_SM_QUIESCE_STANDBY_PAD_HIGH);
        else
            assert(result == CAN_SM_QUIESCE_UNKNOWN);
        assert(p->high == writes);
    } else {
        if (strcmp(which, "enable-write-fail") == 0)
            p->fail_low = true;
        else if (strcmp(which, "enable-pad-fail") == 0)
            p->read_override = 1;
        else if (strcmp(which, "enable-status-fail") == 0)
            p->fail_status = true;
        else if (strcmp(which, "enable-passive") == 0)
            p->state = CAN_NODE_ERROR_PASSIVE;
        unsigned high = p->high;
        bool success = strcmp(which, "normal") == 0 || strcmp(which, "contain-fail") == 0;
        assert((can_sm_port_enable(&cfg[0]) == CAN_SM_ENABLE_OK) == success);
        assert(p->high == high); /* enable never contains internally after transfer */
        p->read_override = -2;
        if (strcmp(which, "contain-fail") == 0)
            p->fail_high = true;
        can_sm_quiesce_result_t r = can_sm_port_quiesce(&cfg[0], CAN_SM_QUIESCE_CONTAIN, NULL);
        assert(p->high == high + 1U);
        if (p->fail_high)
            assert(r == CAN_SM_QUIESCE_UNKNOWN);
        else
            assert(r == CAN_SM_QUIESCE_STANDBY_PAD_HIGH && p->level == 1);
    }
    unsigned before = traffic(0);
    assert(can_sm_port_quiesce(&cfg[0], CAN_SM_QUIESCE_CONTAIN, NULL) == CAN_SM_QUIESCE_UNKNOWN);
    assert(traffic(0) == before && !traffic(1));
}

static void test_legacy_owned(void)
{
    assert(evb_can_init(3U) == 0);
    unsigned before0 = traffic(0);
    unsigned before1 = traffic(1);
    assert(can_sm_port_prepare(&cfg[0], CAN_SM_PREPARE_START) != CAN_SM_PREPARE_COLD_PROVEN);
    assert(can_sm_port_prepare(&cfg[1], CAN_SM_PREPARE_START) != CAN_SM_PREPARE_COLD_PROVEN);
    assert(traffic(0) == before0 && traffic(1) == before1);
}

#if CONFIG_EVB_BODY_DEMO_COLD_PROBE == 1
/* Test-only function from the actual board translation unit; no duplicated predicate. */
bool fixture_cold_reset(uint16_t mask);

static void test_cold_policy(void)
{
    for (uint16_t mask = 0; mask < 0x4000U; ++mask) {
        bool expected = mask == 0x2000U || mask == 0x3008U;
        assert(fixture_cold_reset(mask) == expected);
    }
    check_reads(0U);
    assert(!traffic(0) && !traffic(1));
}

static void test_snapshot(const char *scenario)
{
    const uint32_t ambiguous = SOURCE_BIT(RESETDRV_SOURCE_FLS_INITIAL) |
        SOURCE_BIT(RESETDRV_SOURCE_PIN);
    if (strcmp(scenario, "unavailable") == 0) {
        assert(can_sm_port_prepare(&cfg[0], CAN_SM_PREPARE_START) == CAN_SM_PREPARE_UNPROVEN);
        assert(can_sm_port_prepare(&cfg[1], CAN_SM_PREPARE_START) == CAN_SM_PREPARE_UNPROVEN);
        assert(!traffic(0) && !traffic(1));
        check_reads(0U);
        /* Rejection without capture must not consume a channel's one attempt. */
        rst_capture_startup();
        assert(can_sm_port_prepare(&cfg[0], CAN_SM_PREPARE_START) == CAN_SM_PREPARE_COLD_PROVEN);
        assert(can_sm_port_prepare(&cfg[1], CAN_SM_PREPARE_START) == CAN_SM_PREPARE_COLD_PROVEN);
        return;
    }
    if (strcmp(scenario, "reject") == 0) {
        sources = ambiguous;
        rst_capture_startup();
        sources = SOURCE_BIT(RESETDRV_SOURCE_POR);
        assert(can_sm_port_prepare(&cfg[0], CAN_SM_PREPARE_START) == CAN_SM_PREPARE_UNPROVEN);
        assert(can_sm_port_prepare(&cfg[1], CAN_SM_PREPARE_START) == CAN_SM_PREPARE_UNPROVEN);
        assert(!traffic(0) && !traffic(1));
        return;
    }

    assert(strcmp(scenario, "shared") == 0);
    rst_capture_startup();
    assert(can_sm_port_prepare(&cfg[0], CAN_SM_PREPARE_START) == CAN_SM_PREPARE_COLD_PROVEN);
    sources = ambiguous;
    sticky_sources = 0U;
    rst_capture_startup();
    assert(can_sm_port_prepare(&cfg[1], CAN_SM_PREPARE_START) == CAN_SM_PREPARE_COLD_PROVEN);
    assert(model[0].init == 1U && model[1].init == 1U);
}
#endif

int main(int argc, char **argv)
{
    assert(argc == 3);
    setup();
#if CONFIG_EVB_BODY_DEMO_COLD_PROBE == 1
    if (strcmp(argv[1], "policy") == 0) {
        test_cold_policy();
        return 0;
    }
#endif
    if (strcmp(argv[1], "mask") == 0) {
        test_mask((uint32_t)strtoul(argv[2], NULL, 0));
    } else {
#if CONFIG_EVB_BODY_DEMO_COLD_PROBE == 1
        if (strcmp(argv[1], "snapshot") == 0) {
            test_snapshot(argv[2]);
            check_reads(1U);
            return 0;
        }
        rst_capture_startup();
#endif
        if (strcmp(argv[1], "start") == 0)
            test_start_failure(argv[2]);
        else if (strcmp(argv[1], "contain") == 0)
            test_contain(argv[2]);
        else if (strcmp(argv[1], "legacy") == 0)
            test_legacy_owned();
        else
            return 1;
    }
#if CONFIG_EVB_BODY_DEMO_COLD_PROBE == 1
    check_reads(1U);
#else
    check_reads(0U);
#endif
    return 0;
}
