/**
 * @file    test_cold_probe.c
 * @brief   Exercise cold-probe foreground demand and post-transfer containment.
 * @details Fake board roles model explicit proofs, not physical mailbox cancellation.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-25
 */
#define TEST_COLD_PROBE_FIXTURE
#include "test_managed.c"
#undef main

static unsigned fail_close_once;
static unsigned failed_closes;
int __real_canif_managed_set_gate(unsigned channel, canif_gate_t gate);
int __wrap_canif_managed_set_gate(unsigned channel, canif_gate_t gate)
{
    if (channel == 0U && gate == CANIF_GATE_CLOSED && fail_close_once) {
        --fail_close_once;
        ++failed_closes;
        return CANIF_CTRL_IO;
    }
    return __real_canif_managed_set_gate(channel, gate);
}

static void probe_init(void)
{
    pot1 = 2.5f;
    pot2 = 1.0f;
    vbat = 12.0f;
    body_demo_init();
    assert(can_init_calls == 0U);
    for (unsigned ch = 0; ch < 2U; ++ch) {
        com_m_view_t demand_view;
        assert(com_m_get(ch, &demand_view) == 0);
        assert(demand_view.allowed && demand_view.requested && demand_view.requested_users == 1U);
        assert(!role[ch].start && !can_receive[ch]);
    }
}

static void probe_open(void)
{
    probe_init();
    step(1);
    assert(lifecycle(0).gate == CANIF_GATE_FULL && lifecycle(1).gate == CANIF_GATE_FULL);
    assert(lifecycle(0).epoch_valid && lifecycle(1).epoch_valid);
}

static void probe_remote(void)
{
    probe_open();
    enter_remote();
    permit_baseline();
    lamp_rx(1, 21);
    rgb_rx(1, 10, 20, 30);
    step(1);
    endpoint(1, 0, 0);
    rgb_endpoint(10, 20, 30);
}

static void test_probe_start(unsigned fault)
{
    if (fault == 1U)
        role[0].proof = CAN_SM_PREPARE_UNPROVEN;
    else if (fault == 2U)
        role[0].proof = CAN_SM_PREPARE_FAILED;
    else if (fault == 3U)
        status_always_fail[0] = true;
    else if (fault == 4U)
        role[0].enable = CAN_SM_ENABLE_FAILED;
    else if (fault == 5U)
        role[0].generation_on_enable = true;
    else if (fault == 6U) {
        role[0].generation_on_enable = true;
        role[0].contain_result = CAN_SM_QUIESCE_UNKNOWN;
    }
    probe_init();
    step(1);
    assert(role[0].start == 1U && role[1].start == 1U);
    assert(lifecycle(1).epoch_valid && lifecycle(1).gate == CANIF_GATE_FULL);
    if (fault == 0U) {
        assert(lifecycle(0).gate == CANIF_GATE_FULL);
    } else {
        assert(lifecycle(0).gate == CANIF_GATE_CLOSED && !lifecycle(0).epoch_valid);
        assert(lifecycle(0).phase == CAN_SM_FAULT_UNKNOWN);
    }
    unsigned expected = 0U;
    if (fault >= 3U)
        expected = 1U;
    assert(role[0].contain_count == expected && role[1].contain_count == 0U);
    status_always_fail[0] = false;
    step(1);
    step(0);
    assert(role[0].start == 1U && role[0].contain_count == expected);
}

static void test_probe_fault(bool tx_only, unsigned ch, bool generation)
{
    probe_remote();
    canif_managed_obs_t view;
    const can_msg_t submitted = {.id = 0x550U, .dlc = 1U, .data = {0xAAU}};
    const can_msg_t queued = {.id = 0x551U, .dlc = 1U, .data = {0xBBU}};
    assert(canif_send(ch, &submitted) == CANIF_TX_ACCEPTED);
    step(0);
    assert(count_frames(0x550U, ch) == 1U);
    /* One accepted controller submission is not proof of delivery or cancellation. */
    assert(canif_send(ch, &queued) == CANIF_TX_ACCEPTED);
    if (tx_only) {
        if (generation)
            status_epoch_call[ch] = status_count[ch] + 1U;
        else
            status_fail_call[ch] = status_count[ch] + 1U;
        step(0);
    } else if (generation) {
        ++statuses[ch].bus_off_generation;
    } else {
        statuses[ch].state = CAN_NODE_BUS_OFF;
    }

    step(1);
    assert(canif_managed_observe(ch, &view) == 0 && !view.epoch_valid && view.tx_pending == 0U);
    assert(lifecycle(ch).phase == CAN_SM_FAULT_UNKNOWN && lifecycle(ch).gate == CANIF_GATE_CLOSED);
    assert(role[ch].contain_count == 1U && role[1U-ch].contain_count == 0U);
    assert(lifecycle(ch).contain_attempted && lifecycle(ch).standby_pad_high);
    assert(!lifecycle(1U-ch).contain_attempted);
    assert(access_of(ch) == COM_M_FAULT && access_of(1U-ch) == COM_M_FULL);
    assert(lifecycle(1U-ch).gate == CANIF_GATE_FULL);
    endpoint(0, 0, 0);
    if (ch == 0U)
        rgb_endpoint(10, 20, 30);
    else
        rgb_endpoint(0, 0, 0);
    assert(count_frames(0x550U, ch) == 1U);
    assert(count_frames(0x551U, ch) == 0U);
    statuses[ch].state = CAN_NODE_ERROR_ACTIVE;
    step(1);
    step(0);
    assert(role[ch].start == 1U && role[ch].contain_count == 1U);
    assert(lifecycle(ch).gate == CANIF_GATE_CLOSED);
    assert(count_frames(0x551U, ch) == 0U);
}

static void test_probe_nonfault(void)
{
    probe_open();
    statuses[0].state = CAN_NODE_ERROR_PASSIVE;
    send_result[0] = CAN_SEND_ERROR;
    const can_msg_t msg = {.id = 0x550U, .dlc = 1U};
    assert(canif_send(0, &msg) == CANIF_TX_ACCEPTED);
    step(1);
    assert(lifecycle(0).epoch_valid && lifecycle(0).gate == CANIF_GATE_FULL);
    assert(!role[0].contain_count);
}

static void test_probe_commit(void)
{
    probe_open();
    role[0].result[CAN_SM_QUIESCE_PREPARE] = CAN_SM_QUIESCE_READY;
    role[0].result[CAN_SM_QUIESCE_COMMIT] = CAN_SM_QUIESCE_COMMITTED_PENDING;
    role[0].result[CAN_SM_QUIESCE_POLL] = CAN_SM_QUIESCE_UNKNOWN;
    demand(0, true, false);
    step(1);
    assert(lifecycle(0).phase == CAN_SM_STOPPING);
    status_always_fail[0] = true;
    step(1);
    assert(lifecycle(0).phase == CAN_SM_FAULT_UNKNOWN);
    assert(role[0].action[CAN_SM_QUIESCE_COMMIT] == 1U);
    assert(role[0].action[CAN_SM_QUIESCE_POLL] == 1U);
    assert(role[0].contain_count == 0U);
}

static void test_failed_close(bool committed_case)
{
    probe_open();
    fail_close_once = 1U;
    if (committed_case) {
        role[0].result[CAN_SM_QUIESCE_PREPARE] = CAN_SM_QUIESCE_READY;
        role[0].result[CAN_SM_QUIESCE_COMMIT] = CAN_SM_QUIESCE_COMMITTED_PENDING;
        demand(0, true, false);
    } else {
        ++statuses[0].bus_off_generation;
    }
    step(1);
    assert(failed_closes == 1U);
    assert(lifecycle(0).phase == CAN_SM_FAULT_UNKNOWN && !lifecycle(0).epoch_valid);
    if (committed_case)
        assert(role[0].action[CAN_SM_QUIESCE_COMMIT] == 1U);
    assert(role[0].contain_count == 0U);
    step(1);
    assert(role[0].contain_count == 0U && lifecycle(1).gate == CANIF_GATE_FULL);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    defaults();
    role[0].contain_result = CAN_SM_QUIESCE_STANDBY_PAD_HIGH;
    role[1].contain_result = CAN_SM_QUIESCE_STANDBY_PAD_HIGH;
    const char *which = argv[1];
    if (strcmp(which, "probe-start") == 0)
        test_probe_start(0);
    else if (strcmp(which, "probe-unproven") == 0)
        test_probe_start(1);
    else if (strcmp(which, "probe-prepare-fail") == 0)
        test_probe_start(2);
    else if (strcmp(which, "probe-attach-status") == 0)
        test_probe_start(3);
    else if (strcmp(which, "probe-enable-fail") == 0)
        test_probe_start(4);
    else if (strcmp(which, "probe-open-race") == 0)
        test_probe_start(5);
    else if (strcmp(which, "probe-contain-unknown") == 0)
        test_probe_start(6);
    else if (strcmp(which, "probe-gen0") == 0)
        test_probe_fault(false, 0, true);
    else if (strcmp(which, "probe-busoff1") == 0)
        test_probe_fault(false, 1, false);
    else if (strcmp(which, "probe-tx-status") == 0)
        test_probe_fault(true, 0, false);
    else if (strcmp(which, "probe-tx-gen") == 0)
        test_probe_fault(true, 1, true);
    else if (strcmp(which, "probe-nonfault") == 0)
        test_probe_nonfault();
    else if (strcmp(which, "probe-committed") == 0)
        test_probe_commit();
    else if (strcmp(which, "probe-close-error") == 0)
        test_failed_close(false);
    else if (strcmp(which, "probe-commit-close-error") == 0)
        test_failed_close(true);
    else
        return 1;
    printf("A2 %s passed\n", which);
    return 0;
}
