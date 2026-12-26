/** @file turn_lamp_outputs.c
 * @brief Inject output failures below the real TurnLamp command and GPIO adapter.
 */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include "ulp/adc.h"
#include "ulp/led.h"
#include "project/turn_lamp/hsd_sim.h"
#include "project/turn_lamp/turn_lamp.h"

struct adc_device { unsigned index; };
adc_t adc0 = {0}, adc1 = {1};

int adc_rank(const adc_t *adc, const char *name)
{
    (void)adc;
    (void)name;
    return ADC_ERROR;
}

int adc_get_scans(const adc_t *adc, uint32_t *scans)
{
    (void)adc;
    (void)scans;
    return ADC_ERROR;
}

int adc_read_fast(const adc_t *adc, int rank)
{
    (void)adc;
    (void)rank;
    return ADC_ERROR;
}
int board_adc0_init(void) { return -1; }
int board_adc1_init(void) { return -1; }
static int failed_pin = -1, failed_level, latch[2], off_calls[2];

int host_gpio_set(int pin, int on)
{
    assert(pin == LED_R || pin == LED_G);
    if (!on)
        ++off_calls[pin];
    if (pin == failed_pin && on == failed_level)
        return -1;
    latch[pin] = on;
    return 0;
}

int main(void)
{
    latch[LED_R] = 1;
    failed_pin = LED_R;
    hsd_init();
    assert(hsd_channel(0)->write_fault && lamp_status(LEFT_LAMP) == LAMP_INVALID);
    assert(!hsd_set(0, true, 0));
    turn_step(0, TOGGLE_HAZARD);
    assert(!latch[1]); /* Startup OFF still unconfirmed: no other ON. */
    turn_step(0, TOGGLE_HAZARD);
    failed_pin = -1;
    turn_step(1, REQUEST_LEFT);
    assert(latch[0] && !latch[1] && !hsd_channel(0)->write_fault);

    failed_pin = LED_R;
    turn_step(2, REQUEST_RIGHT);
    assert(latch[0] && !latch[1]);
    assert(hsd_channel(0)->on && hsd_channel(0)->write_fault);
    assert(lamp_status(LEFT_LAMP) == LAMP_INVALID && !lamp_diagnosed(LEFT_LAMP));
    failed_pin = -1;
    turn_step(3, NO_REQUEST);
    assert(!latch[0] && latch[1] && !hsd_channel(0)->write_fault);

    /* New ON failure must not start the settle timer, or poison retries. */
    failed_pin = LED_R; failed_level = 1;
    turn_step(4, REQUEST_LEFT);
    assert(!latch[0] && !latch[1] && hsd_channel(0)->write_fault);
    failed_pin = -1;
    turn_step(5, NO_REQUEST);
    assert(latch[0] && !hsd_channel(0)->write_fault && hsd_channel(0)->on_since == 5);

    turn_step(6, TOGGLE_HAZARD);
    assert(latch[0] && latch[1]);
    int right_before = off_calls[1];
    failed_pin = LED_R; failed_level = 0;
    turn_step(7, TOGGLE_HAZARD);
    assert(latch[0] && !latch[1] && off_calls[1] == right_before + 1);
    failed_pin = -1;
    turn_step(8, NO_REQUEST);
    assert(!latch[0] && !latch[1]);

    /* A fault is not a release; recovery while held does not re-arm the key. */
    assert(button_step(0, 0, 0, 0) == NO_REQUEST);
    assert(button_step(25, 0, 0, 0) == NO_REQUEST);
    assert(button_step(30, -1, 0, 0) == NO_REQUEST);
    assert(button_step(90, 1, 0, 0) == NO_REQUEST);
    assert(button_step(120, 1, 0, 0) == NO_REQUEST);
    assert(button_step(130, 0, 0, 0) == NO_REQUEST);
    assert(button_step(151, 0, 0, 0) == NO_REQUEST);
    assert(button_step(160, 1, 0, 0) == NO_REQUEST);
    assert(button_step(181, 1, 0, 0) == REQUEST_LEFT);
    return 0;
}
