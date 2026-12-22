#ifndef ULP_BCM_LAMP_H
#define ULP_BCM_LAMP_H

#include <stdbool.h>
#include <stdint.h>

enum { BCM_LOCAL_DEBOUNCE_MS = 20u };

/** Debounce state for one momentary local request. Zero-initialize at startup. */
typedef struct {
    uint32_t changed_ms;
    bool sampled_pressed;
    bool stable_pressed;
} bcm_lamp_t;

/** Resolve the EVB pilot policy. Local input is logical, not a GPIO level.
 * A stable press forces ON; otherwise the already-authorized remote demand wins.
 * now_ms is monotonic modulo uint32_t. This does not perform load protection.
 */
bool bcm_lamp_step(bcm_lamp_t *lamp, uint32_t now_ms, bool local_pressed, bool remote_on);

/** Resolve a dimmer demand as whole-percent PWM duty, or zero if invalid.
 * A selected local input never falls back to CAN on ADC failure.
 */
uint8_t bcm_lamp_duty_pct(bool local_selected, bool pot_valid, uint32_t pot_permille,
                         bool remote_valid, float remote_pct);

#endif
