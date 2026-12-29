/**
 * @file    test_managed.c
 * @brief   Exercise A1 Demo foreground and managed CAN roles using Host I/O.
 * @details The role substitutes model proof and transaction outcomes; they
 *          do not prove a controller stop, old mailbox isolation, or wake.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-25
 */

/* Reuse the unchanged legacy I/O fixture and wire helpers in this test TU.
 * Renaming its entry point retains the original 26 scenarios independently. */
#define main legacy_fixture_main
#include "test_demo.c"
#undef main
#include "ulp/can_sm.h"
#include "ulp/com_m.h"
#include "body_app.h"
#include "board_io.h"
#include "demo_signals.h"

typedef struct {
    can_sm_prepare_result_t proof;
    can_sm_enable_result_t enable;
    can_sm_quiesce_result_t result[4];
    unsigned check, start, enables, action[4];
    unsigned contain_count;
    can_sm_quiesce_result_t contain_result;
    bool generation_on_enable;
    bool inject_prepare;
    bool inject_commit;
    bool wake_commit;
} role_t;

static role_t role[2];
static int late_release = -1;
static int late_disallow = -1;
static unsigned decisions, publishes, output_writes, event_publishes;
static body_state_t published;
static bool applied_level[3];
static uint8_t applied_duty[3];

static bool mapped(const can_sm_cfg_t *cfg)
{
    if (cfg->channel == 0)
        return cfg->bus == &can0;
    if (cfg->channel == 1)
        return cfg->bus == &can1;
    return false;
}

can_sm_prepare_result_t can_sm_port_prepare(const can_sm_cfg_t *cfg, can_sm_prepare_action_t action)
{
    if (!mapped(cfg))
        return CAN_SM_PREPARE_FAILED;
    role_t *p = &role[cfg->channel];
    if (action == CAN_SM_PREPARE_CHECK) {
        ++p->check;
        return CAN_SM_PREPARE_CHECK_OK;
    }

    ++p->start;
    can_sm_prepare_result_t evidence = p->proof;
    /* A cold token in the fake is one-shot; old isolation is a separate proof. */
    if (evidence == CAN_SM_PREPARE_COLD_PROVEN)
        p->proof = CAN_SM_PREPARE_UNPROVEN;
    return evidence;
}

can_sm_enable_result_t can_sm_port_enable(const can_sm_cfg_t *cfg)
{
    assert(mapped(cfg));
    role_t *p = &role[cfg->channel];
    ++p->enables;
    if (p->generation_on_enable)
        ++statuses[cfg->channel].bus_off_generation;
    return p->enable;
}

can_sm_quiesce_result_t can_sm_port_quiesce(const can_sm_cfg_t *cfg,
    can_sm_quiesce_action_t action, const can_sm_stop_guard_t *guard)
{
    assert(mapped(cfg));
    role_t *p = &role[cfg->channel];
    if (action == CAN_SM_QUIESCE_CONTAIN) {
        assert(guard == NULL);
        ++p->contain_count;
        return p->contain_result;
    }
    assert(guard && (unsigned)action < 4U);
    ++p->action[action];
    if (action == CAN_SM_QUIESCE_PREPARE && p->inject_prepare) {
        p->inject_prepare = false;
        const can_msg_t msg = lamp(1, 92);
        inject(cfg->channel, now_ms, &msg);
    }
    if (action == CAN_SM_QUIESCE_COMMIT) {
        assert(!guard->rx_pending && !guard->rx_loss && !guard->tx_pending);
        if (p->inject_commit) {
            p->inject_commit = false;
            const can_msg_t msg = lamp(1, 91);
            inject(cfg->channel, now_ms, &msg);
            canif_managed_obs_t actual;
            assert(canif_managed_observe(cfg->channel, &actual) == 0 && actual.rx_pending);
            return CAN_SM_QUIESCE_ACTIVITY;
        }
        /* The preliminary CanSM guard cannot exclude a late producer. */
        canif_managed_obs_t current;
        assert(canif_managed_observe(cfg->channel, &current) == 0);
        if (current.rx_pending || current.rx_loss || current.tx_pending)
            return CAN_SM_QUIESCE_ACTIVITY;
        if (p->wake_commit) {
            p->wake_commit = false;
            return CAN_SM_QUIESCE_ACTIVITY;
        }
    }
    return p->result[action];
}

const body_state_t *__real_body_app_step(uint32_t now);
const body_state_t *__wrap_body_app_step(uint32_t now)
{
    const body_state_t *state = __real_body_app_step(now);
    ++decisions;
    if (late_release >= 0) {
        assert(com_m_request((unsigned)late_release, COM_M_USER_APP, false) == 0);
        late_release = -1;
    }
    if (late_disallow >= 0) {
        assert(com_m_allow((unsigned)late_disallow, false) == 0);
        late_disallow = -1;
    }
    return state;
}

void __real_board_io_apply(const bool lamp_target[3], const uint8_t duty[3], uint32_t now);
void __wrap_board_io_apply(const bool lamp_target[3], const uint8_t duty[3], uint32_t now)
{
    ++output_writes;
    memcpy(applied_level, lamp_target, sizeof(applied_level));
    memcpy(applied_duty, duty, sizeof(applied_duty));
    __real_board_io_apply(lamp_target, duty, now);
}

void __real_demo_publish(const body_state_t *state, const body_io_t *io, uint32_t now);
void __wrap_demo_publish(const body_state_t *state, const body_io_t *io, uint32_t now)
{
    assert(memcmp(applied_level, state->level, sizeof(applied_level)) == 0);
    assert(memcmp(applied_duty, state->duty, sizeof(applied_duty)) == 0);
    published = *state;
    ++publishes;
    __real_demo_publish(state, io, now);
}

void __real_body_events_publish(uint32_t now);
void __wrap_body_events_publish(uint32_t now)
{
    ++event_publishes;
    __real_body_events_publish(now);
}

static can_sm_view_t lifecycle(unsigned ch)
{
    can_sm_view_t v;
    assert(can_sm_get(ch, &v) == 0);
    return v;
}

static void demand(unsigned ch, bool allowed, bool requested)
{
    assert(com_m_allow(ch, allowed) == 0);
    assert(com_m_request(ch, COM_M_USER_APP, requested) == 0);
}

static void defaults(void)
{
    for (unsigned ch = 0; ch < 2U; ++ch) {
        role[ch].proof = CAN_SM_PREPARE_COLD_PROVEN;
        role[ch].contain_result = CAN_SM_QUIESCE_UNSUPPORTED;
        role[ch].result[CAN_SM_QUIESCE_PREPARE] = CAN_SM_QUIESCE_UNSUPPORTED;
        role[ch].result[CAN_SM_QUIESCE_ABORT] = CAN_SM_QUIESCE_RESTORED;
        role[ch].result[CAN_SM_QUIESCE_COMMIT] = CAN_SM_QUIESCE_STOP_CONFIRMED;
        role[ch].result[CAN_SM_QUIESCE_POLL] = CAN_SM_QUIESCE_STOP_CONFIRMED;
    }
}

static void init_managed(void)
{
    pot1 = 2.5f;
    pot2 = 1.0f;
    vbat = 12.0f;
    body_demo_init();
    assert(can_init_calls == 0);
    for (unsigned ch = 0; ch < 2U; ++ch) {
        com_m_view_t m;
        assert(com_m_get(ch, &m) == 0);
        assert(!m.allowed && !m.requested && m.requested_users == 0U);
        assert(!can_receive[ch] && !role[ch].start && !status_count[ch]);
    }
}

static com_m_access_t access_of(unsigned ch)
{
    com_m_access_t access;
    assert(com_m_get_access(ch, &access) == 0);
    return access;
}

static void open_both(void)
{
    init_managed();
    com_m_access_t untouched = COM_M_FAULT;
    assert(com_m_get_access(7U, &untouched) != 0 && untouched == COM_M_FAULT);
    assert(com_m_get_access(0, NULL) != 0);
    demand(0, true, true);
    demand(1, true, true);
    assert(access_of(0) == COM_M_BLOCKED);
    step(1);
    assert(access_of(0) == COM_M_FULL && access_of(1) == COM_M_FULL);
    assert(lifecycle(0).gate == CANIF_GATE_FULL && lifecycle(0).epoch_valid);
    assert(lifecycle(1).gate == CANIF_GATE_FULL && lifecycle(1).epoch_valid);
}

static void remote_active(void)
{
    open_both();
    enter_remote();
    permit_baseline();
    lamp_rx(1, 21);
    rgb_rx(1, 10, 20, 30);
    step(1);
    endpoint(1, 0, 0);
    rgb_endpoint(10, 20, 30);
}

static void test_owners(void)
{
    open_both();
    uint32_t epoch = lifecycle(0).epoch;
    assert(com_m_request(0, COM_M_USER_POWER, true) == 0);
    assert(com_m_request(0, COM_M_USER_POWER, true) == 0);
    demand(0, true, false);
    step(1);
    assert(lifecycle(0).gate == CANIF_GATE_FULL);
    assert(access_of(0) == COM_M_FULL);
    assert(com_m_request(0, COM_M_USER_POWER, false) == 0);
    assert(access_of(0) == COM_M_BLOCKED);
    step(1);
    assert(access_of(0) == COM_M_RX_ONLY);
    can_sm_view_t m = lifecycle(0);
    assert(m.gate == CANIF_GATE_RX_ONLY && m.epoch_valid && m.epoch == epoch);
    assert(m.phase == CAN_SM_STOP_PENDING && m.reason == CAN_SM_REASON_UNSUPPORTED);
    assert(lifecycle(1).gate == CANIF_GATE_FULL);
    unsigned calls = role[0].action[CAN_SM_QUIESCE_PREPARE];
    step(0);
    assert(role[0].action[CAN_SM_QUIESCE_PREPARE] == calls);
    demand(0, true, true);
    step(1);
    assert(lifecycle(0).gate == CANIF_GATE_FULL && lifecycle(0).epoch == epoch);
    assert(role[0].start == 1U);
}

static void test_cold(unsigned condition)
{
    if (condition == 0U)
        role[0].proof = CAN_SM_PREPARE_UNPROVEN;
    else if (condition == 1U)
        role[0].enable = CAN_SM_ENABLE_FAILED;
    else if (condition == 2U)
        role[0].generation_on_enable = true;
    else
        statuses[0].state = CAN_NODE_ERROR_PASSIVE;
    init_managed();
    demand(0, true, true);
    demand(1, true, true);
    step(1);
    assert(lifecycle(0).gate == CANIF_GATE_CLOSED && !lifecycle(0).epoch_valid);
    assert(lifecycle(1).gate == CANIF_GATE_FULL);
    assert(access_of(0) == COM_M_FAULT && access_of(1) == COM_M_FULL);
    assert(lifecycle(0).contain_attempted == (role[0].contain_count != 0U));
    assert(!lifecycle(0).standby_pad_high);
    if (condition == 0U)
        assert(!can_receive[0] && !role[0].enables);
    unsigned n = role[0].start;
    step(0);
    assert(role[0].start == n);
}

static void test_late_gap(bool release)
{
    remote_active();
    uint32_t epoch = lifecycle(0).epoch;
    const unsigned before = decisions;
    const unsigned event_before = event_publishes;
    const size_t tx1 = count_frames(0x280, 1);
    if (release)
        late_release = 1;
    else
        late_disallow = 1;
    step(100);
    assert(decisions == before + 1U && event_publishes == event_before + 1U);
    endpoint(0, 0, 0);
    rgb_endpoint(0, 0, 0);
    assert(published.lamp_source == RTE_CONTROL_SOURCE_SAFE_OFF);
    assert(published.rgb_source == RTE_CONTROL_SOURCE_SAFE_OFF);
    /* CAN0 remains healthy: transport freshness is not execution permission. */
    uint32_t tag;
    app_signal_status_t stamp = lamp_status(&tag);
    assert(published.tag_valid == stamp.valid && published.generation == (uint8_t)stamp.generation);
    assert(!stamp.valid || published.tag == tag);
    assert(published.authority != RTE_AUTHORITY_ALLOW);
    assert(lifecycle(0).gate == CANIF_GATE_FULL && lifecycle(0).epoch == epoch);
    assert(lifecycle(1).gate == CANIF_GATE_RX_ONLY);
    assert(count_frames(0x280, 1) == tx1);

    /* Frames received while business permission is absent cannot become fresh on reopen. */
    auth_rx(2);
    lamp_rx(16, 31);
    rgb_rx(1, 90, 80, 70);
    step(0);
    assert(decisions == before + 1U);
    demand(1, true, true);
    step(1);
    endpoint(0, 0, 0);
    rgb_endpoint(0, 0, 0);
    auth_rx(2);
    step(1);
    endpoint(0, 0, 0);
    lamp_rx(16, 32);
    rgb_rx(1, 11, 22, 33);
    step(1);
    endpoint(0, 0, 1);
    rgb_endpoint(11, 22, 33);
}

static void test_late_policy(void)
{
    remote_active();
    can_msg_t invalid = lamp(0x16U, 60U);
    invalid.data[2] = 100U;
    invalid.data[3] = 0U;
    invalid.data[4] = 101U;
    inject(0, now_ms, &invalid);
    late_release = 1;
    step(1);
    endpoint(0, 0, 0);
    rgb_endpoint(0, 0, 0);
    assert(lifecycle(0).gate == CANIF_GATE_FULL && lifecycle(1).gate == CANIF_GATE_RX_ONLY);
    assert(published.lamp_source == RTE_CONTROL_SOURCE_SAFE_OFF);
    assert(published.lamp_quality == RTE_COMMAND_QUALITY_POLICY_INVALID);
    uint32_t tag;
    app_signal_status_t stamp = lamp_status(&tag);
    assert(stamp.valid && published.tag_valid && published.tag == 60U && tag == 60U);
    assert(published.generation == (uint8_t)stamp.generation);
    app_lamp_state_quality_t q;
    assert(app_signal_read_lamp_state_quality(&q, NULL));
    assert(q == APP_LAMP_STATE_QUALITY_POLICY_INVALID);
}

static void test_local(void)
{
    open_both();
    arm_keys();
    key_press(KEY_S2);
    endpoint(1, 0, 0);
    late_disallow = 1;
    step(1);
    endpoint(1, 0, 0);
    assert(published.lamp_source == RTE_CONTROL_SOURCE_LOCAL);
    const unsigned n = decisions;
    step(0);
    assert(decisions == n);
}

static void test_late_event(void)
{
    open_both();
    arm_keys();
    key_level[KEY_S2] = 1;
    step(1);
    unsigned old_decisions = decisions;
    uint8_t old_seq = published.seq;
    size_t old_events = count_frames(0x181, 0);
    uint16_t old_rejects = published.event_rejects;
    late_release = 0;
    step(20);
    assert(decisions == old_decisions + 1U);
    assert(published.seq == (uint8_t)(old_seq + 1U));
    assert(count_frames(0x181, 0) == old_events);
    assert(published.event_rejects == old_rejects + 1U);
    endpoint(1, 0, 0);
    step(0);
    assert(count_frames(0x181, 0) == old_events && published.seq == (uint8_t)(old_seq + 1U));
    demand(0, true, true);
    step(1);
    assert(count_frames(0x181, 0) == old_events);
}

static void test_zero_gap(void)
{
    remote_active();
    const unsigned n = decisions;
    const unsigned e = event_publishes;
    ++statuses[1].bus_off_generation;
    /* Explicit prior status observation models a fault already latched before this zero tick. */
    canif_status_run();
    step(0);
    assert(decisions == n && event_publishes == e);
    endpoint(0, 0, 0);
    rgb_endpoint(0, 0, 0);
    assert(published.lamp_source == RTE_CONTROL_SOURCE_SAFE_OFF);
    uint32_t tag;
    app_signal_status_t stamp = lamp_status(&tag);
    assert(published.tag_valid == stamp.valid && published.generation == (uint8_t)stamp.generation);
    assert(!stamp.valid || published.tag == tag);
    assert(published.authority != RTE_AUTHORITY_ALLOW);
    assert(lifecycle(0).gate == CANIF_GATE_FULL);
}

static void test_stop_overflow(void)
{
    open_both();
    role[0].result[CAN_SM_QUIESCE_PREPARE] = CAN_SM_QUIESCE_READY;
    statuses[0].events |= CAN_ERR_OVERFLOW;
    demand(0, true, false);
    step(1);
    assert(lifecycle(0).gate == CANIF_GATE_RX_ONLY);
    assert(!role[0].action[CAN_SM_QUIESCE_PREPARE] && !role[0].action[CAN_SM_QUIESCE_COMMIT]);
}

static void test_epoch_mismatch(void)
{
    open_both();
    /* 模拟两个所有者都认为轮次有效，但轮次号不同。 */
    canif_channel_t *port = canif_find(&can0);
    assert(port != NULL);
    ++port->managed.epoch;
    assert(!lifecycle(0).epoch_valid);
    assert(access_of(0) == COM_M_BLOCKED);
    step(1);
    assert(access_of(0) == COM_M_FAULT);
    assert(lifecycle(0).gate == CANIF_GATE_CLOSED);
    assert(access_of(1) == COM_M_FULL);
}

static void test_protocol_only(void)
{
    open_both();
    can_msg_t frame = lamp(1, 91);
    assert(canif_send(0U, &frame) == CANIF_TX_ACCEPTED);
    assert(canif_managed_limit_tx(0U, true, 0x510U) == 0);
    assert(access_of(0) == COM_M_BLOCKED);
    assert(canif_tx_pending(canif_find(&can0)) == 0U);
    assert(canif_send(0U, &frame) == CANIF_TX_OFFLINE);
    frame.id = 0x510U;
    assert(canif_send(0U, &frame) == CANIF_TX_ACCEPTED);
    assert(canif_managed_limit_tx(0U, true, 0x510U) == 0);
    assert(canif_tx_pending(canif_find(&can0)) == 1U);
    assert(canif_managed_limit_tx(0U, false, 0x510U) == 0);
    assert(access_of(0) == COM_M_FULL);
    assert(access_of(1) == COM_M_FULL);
}

static void test_generation(void)
{
    remote_active();
    ++statuses[0].bus_off_generation;
    step(1);
    assert(lifecycle(0).gate == CANIF_GATE_CLOSED && !lifecycle(0).epoch_valid);
    assert(lifecycle(1).gate == CANIF_GATE_FULL);
    endpoint(0, 0, 0);
    rgb_endpoint(10, 20, 30);
}

static void test_abort(bool failure)
{
    open_both();
    uint32_t epoch = lifecycle(0).epoch;
    role[0].result[CAN_SM_QUIESCE_PREPARE] = CAN_SM_QUIESCE_PREP_PENDING;
    demand(0, true, false);
    step(1);
    assert(lifecycle(0).gate == CANIF_GATE_RX_ONLY);
    assert(role[0].action[CAN_SM_QUIESCE_PREPARE] == 1U);
    role[0].result[CAN_SM_QUIESCE_ABORT] = CAN_SM_QUIESCE_ABORT_PENDING;
    demand(0, true, true);
    step(1);
    assert(lifecycle(0).gate != CANIF_GATE_FULL);
    assert(role[0].action[CAN_SM_QUIESCE_ABORT] == 1U);
    role[0].result[CAN_SM_QUIESCE_ABORT] = CAN_SM_QUIESCE_RESTORED;
    if (failure)
        role[0].result[CAN_SM_QUIESCE_ABORT] = CAN_SM_QUIESCE_UNKNOWN;
    step(1);
    can_sm_view_t view = lifecycle(0);
    if (failure) {
        assert(view.gate == CANIF_GATE_CLOSED && !view.epoch_valid);
        assert(view.phase == CAN_SM_FAULT_UNKNOWN);
    } else {
        assert(view.gate == CANIF_GATE_FULL && view.epoch == epoch);
    }
    assert(!role[0].action[CAN_SM_QUIESCE_COMMIT]);
}

static void test_commit(bool wake)
{
    open_both();
    uint32_t epoch = lifecycle(0).epoch;
    role[0].result[CAN_SM_QUIESCE_PREPARE] = CAN_SM_QUIESCE_READY;
    role[0].result[CAN_SM_QUIESCE_COMMIT] = CAN_SM_QUIESCE_COMMITTED_PENDING;
    role[0].inject_commit = !wake;
    role[0].wake_commit = wake;
    demand(0, true, false);
    step(1);
    assert(role[0].action[CAN_SM_QUIESCE_COMMIT] == 1U);
    assert(lifecycle(0).gate == CANIF_GATE_RX_ONLY && lifecycle(0).epoch == epoch);
    assert(lifecycle(0).phase == CAN_SM_STOP_PENDING);
    demand(0, true, true);
    step(1);
    assert(role[0].action[CAN_SM_QUIESCE_ABORT] == 1U);
    assert(lifecycle(0).gate == CANIF_GATE_FULL && lifecycle(0).epoch == epoch);
}

static void test_prepare_rx(void)
{
    open_both();
    uint32_t epoch = lifecycle(0).epoch;
    role[0].result[CAN_SM_QUIESCE_PREPARE] = CAN_SM_QUIESCE_READY;
    role[0].result[CAN_SM_QUIESCE_COMMIT] = CAN_SM_QUIESCE_STOP_CONFIRMED;
    role[0].inject_prepare = true;
    demand(0, true, false);
    step(1);
    assert(role[0].action[CAN_SM_QUIESCE_PREPARE] == 1U);
    assert(role[0].action[CAN_SM_QUIESCE_COMMIT] == 1U);
    assert(role[0].action[CAN_SM_QUIESCE_ABORT] == 1U);
    assert(lifecycle(0).phase == CAN_SM_STOP_PENDING);
    assert(lifecycle(0).gate == CANIF_GATE_RX_ONLY && lifecycle(0).epoch == epoch);
    demand(0, true, true);
    step(1);
    assert(lifecycle(0).gate == CANIF_GATE_FULL && lifecycle(0).epoch == epoch);
}

static void test_committed(void)
{
    open_both();
    uint32_t epoch = lifecycle(0).epoch;
    role[0].result[CAN_SM_QUIESCE_PREPARE] = CAN_SM_QUIESCE_READY;
    role[0].result[CAN_SM_QUIESCE_COMMIT] = CAN_SM_QUIESCE_COMMITTED_PENDING;
    role[0].result[CAN_SM_QUIESCE_POLL] = CAN_SM_QUIESCE_COMMITTED_PENDING;
    demand(0, true, false);
    step(1);
    assert(lifecycle(0).phase == CAN_SM_STOPPING && !lifecycle(0).epoch_valid);
    demand(0, true, true);
    step(1);
    assert(lifecycle(0).gate == CANIF_GATE_CLOSED);
    assert(role[0].action[CAN_SM_QUIESCE_COMMIT] == 1U);
    assert(!role[0].action[CAN_SM_QUIESCE_ABORT]);
    role[0].proof = CAN_SM_PREPARE_OLD_ISOLATED;
    role[0].result[CAN_SM_QUIESCE_POLL] = CAN_SM_QUIESCE_STOP_CONFIRMED;
    for (unsigned i = 0; i < 3U; ++i)
        step(1);
    assert(lifecycle(0).gate == CANIF_GATE_FULL && lifecycle(0).epoch != epoch);
    assert(role[0].action[CAN_SM_QUIESCE_COMMIT] == 1U && role[0].start == 2U);
}

static void test_committed_status(void)
{
    open_both();
    uint32_t epoch = lifecycle(0).epoch;
    role[0].result[CAN_SM_QUIESCE_PREPARE] = CAN_SM_QUIESCE_READY;
    role[0].result[CAN_SM_QUIESCE_COMMIT] = CAN_SM_QUIESCE_COMMITTED_PENDING;
    role[0].result[CAN_SM_QUIESCE_POLL] = CAN_SM_QUIESCE_COMMITTED_PENDING;
    demand(0, true, false);
    step(1);
    assert(lifecycle(0).phase == CAN_SM_STOPPING);
    status_always_fail[0] = true;
    demand(0, true, true);
    step(1);
    assert(role[0].action[CAN_SM_QUIESCE_POLL] == 1U);
    assert(lifecycle(0).phase == CAN_SM_STOPPING);
    assert(!lifecycle(0).epoch_valid && lifecycle(0).gate == CANIF_GATE_CLOSED);
    step(0);
    assert(role[0].action[CAN_SM_QUIESCE_POLL] == 1U);

    /* Only the independent fake board proof may now finish the stop. */
    role[0].result[CAN_SM_QUIESCE_POLL] = CAN_SM_QUIESCE_STOP_CONFIRMED;
    step(1);
    assert(role[0].action[CAN_SM_QUIESCE_POLL] == 2U);
    assert(lifecycle(0).phase == CAN_SM_STOPPED && !lifecycle(0).epoch_valid);
    status_always_fail[0] = false;
    role[0].proof = CAN_SM_PREPARE_OLD_ISOLATED;
    step(1);
    assert(lifecycle(0).gate == CANIF_GATE_FULL && lifecycle(0).epoch_valid);
    assert(lifecycle(0).epoch != epoch);
    assert(role[0].action[CAN_SM_QUIESCE_COMMIT] == 1U);
    assert(!role[0].action[CAN_SM_QUIESCE_ABORT]);
}

static void test_identity(void)
{
    static canif_channel_t channels[] = {
        {.bus = &can0, .channel = 0, .owner = CANIF_MANAGED},
        {.bus = &can1, .channel = 1, .owner = CANIF_MANAGED}
    };
    static can_sm_port_t sm[2];
    static com_m_port_t cm[2];
    static can_sm_cfg_t sm_cfg[] = {
        {.channel = 0, .bus = &can0, .can_cfg = CAN_CFG_DEF, .stop_budget_ms = 50},
        {.channel = 1, .bus = &can1, .can_cfg = CAN_CFG_DEF, .stop_budget_ms = 50}
    };
    static com_m_cfg_t cm_cfg[] = {{0, &can0}, {1, &can1}};
    assert(canif_bind_managed(channels, 2, NULL, 0) == 0);
    assert(can_sm_init(sm_cfg, sm, 1) < 0);
    sm_cfg[1].bus = &can0;
    assert(can_sm_init(sm_cfg, sm, 2) < 0);
    sm_cfg[1].bus = &can1;
    sm_cfg[1].channel = 0;
    assert(can_sm_init(sm_cfg, sm, 2) < 0);
    sm_cfg[1].channel = 1;
    assert(can_sm_init(sm_cfg, sm, 2) == 0);
    assert(com_m_init(cm_cfg, cm, 1) < 0);
    cm_cfg[1].bus = &can0;
    assert(com_m_init(cm_cfg, cm, 2) < 0);
    cm_cfg[1].bus = &can1;
    cm_cfg[1].channel = 0;
    assert(com_m_init(cm_cfg, cm, 2) < 0);
    cm_cfg[1].channel = 1;
    assert(com_m_init(cm_cfg, cm, 2) == 0);
    assert(!role[0].start && !role[1].start && !status_count[0] && !status_count[1]);
}

#ifdef TEST_COLD_PROBE_FIXTURE
#define main managed_fixture_main
#endif
#if CONFIG_EVB_BODY_DEMO_NM_PROBE == 1
#include "can_cfg.h"

static void test_nm_lifecycle(const char *which)
{
    role[0].proof = CAN_SM_PREPARE_BENCH_ISOLATED;
    role[1].proof = CAN_SM_PREPARE_BENCH_ISOLATED;
    role[0].result[CAN_SM_QUIESCE_PREPARE] = CAN_SM_QUIESCE_READY;
    body_demo_init();
    step(1);
    assert(access_of(0) == COM_M_FULL && lifecycle(0).epoch == 1U);
    assert(CAN0_NM_REPEAT_MS < 4000U);
    step(CAN0_NM_REPEAT_MS);
    if (strcmp(which, "nm-generation") == 0) {
        ++statuses[0].bus_off_generation;
        step(1);
        assert(access_of(0) == COM_M_FAULT && access_of(1) == COM_M_FULL);
        return;
    }
    if (strcmp(which, "nm-deny") == 0) {
        assert(com_m_allow(0U, false) == 0);
        step(1);
        assert(lifecycle(0).phase == CAN_SM_STOPPED);
        return;
    }
    step(4000U - CAN0_NM_REPEAT_MS);
    assert(access_of(0) == COM_M_BLOCKED && lifecycle(0).phase == CAN_SM_AVAILABLE);
    can_msg_t business = lamp(1, 91);
    assert(canif_send(0U, &business) == CANIF_TX_OFFLINE);
    can_msg_t peer = { .id = CAN0_NM_RX_ID, .dlc = 8U, .data = {CAN0_NM_PEER_NODE, 1U} };
    unsigned before = count_frames(CAN0_NM_TX_ID, 0);
    inject(0, now_ms, &peer);
    step(1);
    assert(count_frames(CAN0_NM_TX_ID, 0) == before + 1U);
    assert(last_frame(CAN0_NM_TX_ID, 0).data[0] == CAN0_NM_LOCAL_NODE);
    uint32_t hold = CAN0_NM_REPEAT_MS + CAN0_NM_QUIET_MS + CAN0_NM_PREPARE_MS;
    /* 台架在 9 秒重新请求。此用例需要完整停机窗口。 */
    assert(hold < 4999U);
    step(CAN0_NM_REPEAT_MS);
    step(CAN0_NM_QUIET_MS);
    step(CAN0_NM_PREPARE_MS);
    assert(lifecycle(0).phase == CAN_SM_STOPPED && !can_receive[0]);
    assert(access_of(1) == COM_M_FULL && lifecycle(1).epoch == 1U);
    if (strcmp(which, "nm-restart-fail") != 0)
        role[0].proof = CAN_SM_PREPARE_OLD_ISOLATED;
    step(5000U - hold);
    if (strcmp(which, "nm-restart-fail") == 0)
        assert(access_of(0) == COM_M_FAULT);
    else
        assert(access_of(0) == COM_M_FULL && lifecycle(0).epoch == 2U);
}
#endif

int main(int argc, char **argv)
{
    assert(argc == 2);
    defaults();
    const char *which = argv[1];
#if CONFIG_EVB_BODY_DEMO_NM_PROBE == 1
    if (strncmp(which, "nm-", 3) == 0) {
        test_nm_lifecycle(which);
        return 0;
    }
#endif
    if (strcmp(which, "identity") == 0)
        test_identity();
    else if (strcmp(which, "epoch-mismatch") == 0)
        test_epoch_mismatch();
    else if (strcmp(which, "protocol-only") == 0)
        test_protocol_only();
    else if (strcmp(which, "owners") == 0)
        test_owners();
    else if (strcmp(which, "cold") == 0)
        test_cold(0);
    else if (strcmp(which, "enable") == 0)
        test_cold(1);
    else if (strcmp(which, "open-race") == 0)
        test_cold(2);
    else if (strcmp(which, "passive") == 0)
        test_cold(3);
    else if (strcmp(which, "late-release") == 0)
        test_late_gap(true);
    else if (strcmp(which, "late-disallow") == 0)
        test_late_gap(false);
    else if (strcmp(which, "local") == 0)
        test_local();
    else if (strcmp(which, "late-policy") == 0)
        test_late_policy();
    else if (strcmp(which, "generation") == 0)
        test_generation();
    else if (strcmp(which, "late-event") == 0)
        test_late_event();
    else if (strcmp(which, "zero-gap") == 0)
        test_zero_gap();
    else if (strcmp(which, "stop-overflow") == 0)
        test_stop_overflow();
    else if (strcmp(which, "abort") == 0)
        test_abort(false);
    else if (strcmp(which, "abort-fail") == 0)
        test_abort(true);
    else if (strcmp(which, "commit-rx") == 0)
        test_commit(false);
    else if (strcmp(which, "commit-wake") == 0)
        test_commit(true);
    else if (strcmp(which, "prepare-rx") == 0)
        test_prepare_rx();
    else if (strcmp(which, "committed") == 0)
        test_committed();
    else if (strcmp(which, "committed-status") == 0)
        test_committed_status();
    else
        return 1;
    printf("A1 %s passed\n", which);
    return 0;
}
