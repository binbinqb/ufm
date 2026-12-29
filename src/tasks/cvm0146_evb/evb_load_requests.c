/** @file evb_load_requests.c
 *  @brief 合并远程负载请求和本地按键，输出控制请求。
 */
#include "evb_load_requests.h"
#include "app_signals.h"
#include <stddef.h>

static bool tester_has_authority(void)
{
    app_tester_authority_t authority;

    if (!app_signal_read_tester_authority(&authority, NULL))
        return false;

    return authority == APP_TESTER_AUTHORITY_TESTER;
}

static bool remote_loads_enabled(app_actuator_cmd_t *cmd)
{
    if (!app_signal_read_actuator_cmd(cmd, NULL))
        return false;
    if (cmd->outputs_enabled != APP_OUTPUTS_ENABLED_ON)
        return false;

    /* 授权来自另一条总线，有独立的超时。 */
    return tester_has_authority();
}

static bool blink_is_on(uint32_t now_ms, uint32_t period, uint32_t on_ms)
{
    if (period < 2u)
        return false;
    if (on_ms >= period)
        return false;

    return now_ms % period < on_ms;
}

static bool request_is_on(rte_load_request_t request, bool blink)
{
    switch (request)
    {
    case RTE_LOAD_REQUEST_ON:
        return true;
    case RTE_LOAD_REQUEST_BLINK:
        return blink;
    default:
        return false;
    }
}

/* 三路共用同一个闪烁相位。授权失效时，S2 仍能控制负载 0。 */
evb_load_outputs_t load_requests_run(bcm_lamp_t *lamp, uint32_t now_ms, bool s2_pressed)
{
    evb_load_outputs_t outputs = {0};

    app_actuator_cmd_t cmd;

    if (remote_loads_enabled(&cmd))
    {
        const bool blink = blink_is_on(now_ms, cmd.blink_period_ms, cmd.blink_on_ms);

        outputs.load0 = request_is_on(cmd.load0_request, blink);
        outputs.load1 = request_is_on(cmd.load1_request, blink);
        outputs.load2 = request_is_on(cmd.load2_request, blink);
    }

    outputs.load0 = bcm_lamp_step(lamp, now_ms, s2_pressed, outputs.load0);
    return outputs;
}

/* S3 选择本地时，即使电位器失效也不能改用远程请求。 */
uint8_t red_duty_pct(bool local, bool pot_valid, uint32_t pot_permille)
{
    app_rgb_request_mode_t mode;
    float remote_pct = 0.0f;

    if (local)
        return bcm_lamp_duty_pct(true, pot_valid, pot_permille, false, 0.0f);

    if (!tester_has_authority())
        return 0;
    if (!app_signal_read_rgb_request_mode(&mode, NULL))
        return 0;
    if (mode != APP_RGB_REQUEST_MODE_MANUAL)
        return 0;
    if (!app_signal_read_rgb_request_red_pct(&remote_pct, NULL))
        return 0;

    return bcm_lamp_duty_pct(false, false, 0, true, remote_pct);
}
