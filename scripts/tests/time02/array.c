/**
 * @file array.c
 * @brief Host-only timer candidate. No firmware or Shell integration.
 * @details Registration is serialized by BASEPRI. Foreground dispatch snapshots
 * due slots in deadline order and rechecks ownership before each callback.
 * @author binbina
 * @date 2026-12-26
 * @version V0.1.0
 */
#include "ulp/sys.h"
#include <string.h>

#define CAPACITY 32

typedef struct {
    const void *callback;
    const void *arg;
    uint32_t deadline;
    bool due;
    bool running;
} slot_t;

static slot_t slots[CAPACITY];
static bool dispatching;

void sys_timer_init(void)
{
    memset(slots, 0, sizeof(slots));
    dispatching = false;
}

int sys_alarm_ex(int delay_ms, const void *callback, const void *arg)
{
    if (!callback)
        return -1;
    sys_irq_state_t state = sys_irq_save();
    slot_t *chosen = NULL;
    for (unsigned i = 0; i < CAPACITY; ++i) {
        slot_t *slot = &slots[i];
        if (!slot->callback && !chosen)
            chosen = slot;
        if (slot->callback == callback && slot->arg == arg) {
            chosen = slot;
            break;
        }
    }
    if (!chosen) {
        sys_irq_restore(state);
        return -1;
    }
    *chosen = (slot_t){callback, arg, (uint32_t)time_get(delay_ms), false, false};
    sys_irq_restore(state);
    return 0;
}

void sys_alarm_cancel(const void *callback)
{
    sys_irq_state_t state = sys_irq_save();
    for (unsigned i = 0; i < CAPACITY; ++i) {
        if (slots[i].callback == callback && !slots[i].arg) {
            slots[i] = (slot_t){0};
            break;
        }
    }
    sys_irq_restore(state);
}

int sys_timer_ms_left_min(void)
{
    sys_irq_state_t state = sys_irq_save();
    int result = 3600000;
    bool found = false;
    for (unsigned i = 0; i < CAPACITY; ++i) {
        if (!slots[i].callback)
            continue;
        int left = time_left(slots[i].deadline);
        if (!found || left < result) {
            result = left;
            found = true;
        }
    }
    sys_irq_restore(state);
    return result;
}

void sys_timer_update(void)
{
    uint8_t due[CAPACITY];
    unsigned count = 0;
    sys_irq_state_t state = sys_irq_save();
    if (dispatching) {
        sys_irq_restore(state);
        return;
    }
    dispatching = true;
    for (unsigned i = 0; i < CAPACITY; ++i) {
        slot_t *slot = &slots[i];
        if (!slot->callback || time_left(slot->deadline) > 0)
            continue;
        unsigned j = count;
        while (j && (int32_t)(slots[due[j - 1]].deadline - slot->deadline) > 0) {
            due[j] = due[j - 1];
            --j;
        }
        due[j] = (uint8_t)i;
        slot->due = true;
        ++count;
    }
    sys_irq_restore(state);

    for (unsigned i = 0; i < count; ++i) {
        state = sys_irq_save();
        slot_t *slot = &slots[due[i]];
        if (!slot->due) {
            sys_irq_restore(state);
            continue;
        }
        slot->due = false;
        slot->running = true;
        const void *callback = slot->callback;
        const void *arg = slot->arg;
        sys_irq_restore(state);

        int next;
        if (arg)
            next = ((int (*)(const void *))callback)(arg);
        else
            next = ((int (*)(void))callback)();

        state = sys_irq_save();
        if (slot->running) {
            slot->running = false;
            if (next > 0)
                slot->deadline = (uint32_t)time_get(next);
            else
                *slot = (slot_t){0};
        }
        sys_irq_restore(state);
    }
    state = sys_irq_save();
    dispatching = false;
    sys_irq_restore(state);
}
