#include "bcm_lamp.h"

enum { LOCAL_DEBOUNCE_MS = 20u };

bool bcm_lamp_step(bcm_lamp_t *lamp, uint32_t now_ms, bool local_pressed, bool remote_on)
{
    if (local_pressed != lamp->sampled_pressed)
    {
        lamp->sampled_pressed = local_pressed;
        lamp->changed_ms = now_ms;
    }

    if (lamp->stable_pressed != lamp->sampled_pressed &&
        now_ms - lamp->changed_ms >= LOCAL_DEBOUNCE_MS)
    {
        lamp->stable_pressed = lamp->sampled_pressed;
    }

    return lamp->stable_pressed || remote_on;
}

uint8_t bcm_lamp_duty_pct(bool local_selected, bool pot_valid, uint32_t pot_permille,
                         bool remote_valid, float remote_pct)
{
    if (local_selected)
    {
        if (!pot_valid || pot_permille > 1000u)
            return 0u;

        return (uint8_t)((pot_permille + 5u) / 10u);
    }

    if (!remote_valid)
        return 0u;

    if (!(remote_pct >= 0.0f && remote_pct <= 100.0f))
        return 0u;

    return (uint8_t)(remote_pct + 0.5f);
}
