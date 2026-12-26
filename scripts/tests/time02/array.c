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
/* Active prefix in registration order, free indices in the tail. */
static uint8_t order[CAPACITY];
static unsigned used;
static bool dispatching;

static void release_slot(unsigned pos)
{
    uint8_t index = order[pos];
    slots[index] = (slot_t){0};
    --used;
    memmove(&order[pos], &order[pos + 1], used - pos);
    order[used] = index;
}

void sys_timer_init(void)
{
    used = 0;
    for (unsigned i = 0; i < CAPACITY; ++i)
        order[i] = (uint8_t)i;
    memset(slots, 0, sizeof(slots));
    dispatching = false;
}

int sys_alarm_ex(int delay_ms, const void *callback, const void *arg)
{
    if (!callback)
        return -1;
    sys_irq_state_t state = sys_irq_save();
    unsigned pos;
    for (pos = 0; pos < used; ++pos) {
        slot_t *slot = &slots[order[pos]];
        if (slot->callback == callback && slot->arg == arg)
            break;
    }
    if (pos == CAPACITY) {
        sys_irq_restore(state);
        return -1;
    }
    if (pos == used)
        ++used;
    slot_t *chosen = &slots[order[pos]];
    *chosen = (slot_t){callback, arg, (uint32_t)time_get(delay_ms), false, false};
    sys_irq_restore(state);
    return 0;
}

void sys_alarm_cancel(const void *callback)
{
    sys_irq_state_t state = sys_irq_save();
    for (unsigned i = 0; i < used; ++i) {
        if (slots[order[i]].callback == callback && !slots[order[i]].arg) {
            release_slot(i);
            break;
        }
    }
    sys_irq_restore(state);
}

int sys_timer_ms_left_min(void)
{
    sys_irq_state_t state = sys_irq_save();
    int result = 3600000;
    if (used) {
        uint32_t deadline = slots[order[0]].deadline;
        result = time_left(deadline);
        uint32_t now = deadline - (uint32_t)result;
        for (unsigned i = 1; i < used; ++i) {
            int32_t left = (int32_t)(slots[order[i]].deadline - now);
            if (left < result)
                result = left;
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
    for (unsigned i = 0; i < used; ++i) {
        slot_t *slot = &slots[order[i]];
        if (time_left(slot->deadline) > 0)
            continue;
        unsigned j = count;
        while (j && (int32_t)(slots[due[j - 1]].deadline - slot->deadline) > 0) {
            due[j] = due[j - 1];
            --j;
        }
        due[j] = order[i];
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
            else {
                /* Callbacks may have removed earlier entries. */
                for (unsigned pos = 0; pos < used; ++pos) {
                    if (order[pos] == due[i]) {
                        release_slot(pos);
                        break;
                    }
                }
            }
        }
        sys_irq_restore(state);
    }
    state = sys_irq_save();
    dispatching = false;
    sys_irq_restore(state);
}
