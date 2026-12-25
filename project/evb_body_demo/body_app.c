/**
 * @file    body_app.c
 * @brief   Debounce local inputs and arbitrate lamp/RGB ownership once per foreground sample.
 * @details scan_keys -> read_commands -> permission_update -> choose_lamps / choose_rgb.
 *          The foreground owns all latches, debounce timers and blink phases.
 *          The generated RTE owns RX validity and per-message generation.
 * @par File type
 * Product application implementation.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-25
 */
/*
 * body_app_step -> scan_keys -> read_commands -> permission_update
 *               -> choose_lamps / choose_rgb -> current targets
 * body_events_publish -> demo_event (one explicit attempt per edge)
 *
 * Key: unqualified -> released for 20 ms -> armed -> press/release
 *      read error -> unqualified (existing local latches are retained)
 * Remote: permission gap -> wait ALLOW -> capture group generations
 *         -> independent fresh command after each baseline -> execute
 */
#include "body_app.h"
#include "app_signals.h"
#include "board_io.h"
#include "comm.h"
#include "demo_signals.h"
#include <string.h>

enum { RED, GREEN, BLUE, CHANNELS };
enum { KEY_S2, KEY_S3, KEY_S4, DEBOUNCE_MS = 20 };
enum { NO_EDGE, PRESS_EDGE, RELEASE_EDGE };

typedef struct {
    bool armed;
    bool pressed;
    bool candidate;
    bool tracking;
    uint32_t since;
} key_t;

/* The oscillator is private to one command group. A refresh with unchanged controls
 * does not restart the ON phase; elapsed time is not replayed as missed edges. */
typedef struct {
    bool active;
    uint16_t period;
    uint16_t on;
    uint8_t duty[3];
    uint32_t previous_ms;
    uint32_t phase_ms;
} blink_t;

typedef struct {
    rte_lamp_request_t request[3];
    uint32_t period;
    uint32_t on;
    uint32_t tag;
    app_signal_status_t stamp;
} lamp_cmd_t;

typedef struct {
    rte_rgb_mode_t mode;
    uint32_t duty[3];
    uint32_t period;
    uint32_t on;
    app_signal_status_t stamp;
} rgb_cmd_t;

static body_state_t state;
static key_t keys[CHANNELS];
static unsigned char edges[CHANNELS];
static bool latch[2];
static bool permitted;
static uint32_t lamp_baseline;
static uint32_t rgb_baseline;
static bool wait_lamp;
static bool wait_rgb;
static blink_t lamp_phase;
static blink_t rgb_phase;

/** @brief Reset qualification after bad input; require a stable release to arm. */
static int button_sample(unsigned id, int raw, uint32_t now)
{
    key_t *key = &keys[id];
    if (raw < 0 || raw > 1) {
        *key = (key_t){0};
        state.button[id] = RTE_BUTTON_STATE_INVALID;
        return NO_EDGE;
    }

    const bool pressed = raw != 0;
    if (!key->tracking || key->candidate != pressed) {
        key->tracking = true;
        key->candidate = pressed;
        key->since = now;
    }
    if (!key->armed) {
        state.button[id] = RTE_BUTTON_STATE_QUALIFYING;
        if (pressed || now - key->since < DEBOUNCE_MS)
            return NO_EDGE;
        key->armed = true;
        state.button[id] = RTE_BUTTON_STATE_RELEASED;
        return NO_EDGE;
    }
    if (key->pressed == pressed || now - key->since < DEBOUNCE_MS)
        return NO_EDGE;
    key->pressed = pressed;
    if (pressed) {
        state.button[id] = RTE_BUTTON_STATE_PRESSED;
        return PRESS_EDGE;
    }
    state.button[id] = RTE_BUTTON_STATE_RELEASED;
    return RELEASE_EDGE;
}

/** @brief Select mode before applying same-tick local key edges. */
static void scan_keys(const body_io_t *io, uint32_t now)
{
    for (unsigned i = 0; i < CHANNELS; ++i)
        edges[i] = (unsigned char)button_sample(i, io->button[i], now);

    if (edges[KEY_S4] == PRESS_EDGE) {
        permitted = false;
        if (state.mode == RTE_SELECTED_MODE_LOCAL) {
            state.mode = RTE_SELECTED_MODE_REMOTE;
            comm_enter_remote();
        } else {
            state.mode = RTE_SELECTED_MODE_LOCAL;
        }
    }
    if (state.mode != RTE_SELECTED_MODE_LOCAL)
        return;
    if (edges[KEY_S2] == PRESS_EDGE)
        latch[RED] = !latch[RED];
    if (edges[KEY_S3] == PRESS_EDGE)
        latch[GREEN] = !latch[GREEN];
}

/** @brief Read grouped RTE snapshots in the foreground, after dispatch finishes. */
static void read_commands(lamp_cmd_t *lamp, rgb_cmd_t *rgb)
{
    (void)app_signal_read_lamp_cmd_red_request(&lamp->request[RED], &lamp->stamp);
    (void)app_signal_read_lamp_cmd_green_request(&lamp->request[GREEN], NULL);
    (void)app_signal_read_lamp_cmd_blue_request(&lamp->request[BLUE], NULL);
    (void)app_signal_read_lamp_cmd_period_ms(&lamp->period, NULL);
    (void)app_signal_read_lamp_cmd_on_ms(&lamp->on, NULL);
    (void)app_signal_read_lamp_cmd_tag(&lamp->tag, NULL);

    (void)app_signal_read_rgb_cmd_mode(&rgb->mode, &rgb->stamp);
    (void)app_signal_read_rgb_cmd_red_duty(&rgb->duty[RED], NULL);
    (void)app_signal_read_rgb_cmd_green_duty(&rgb->duty[GREEN], NULL);
    (void)app_signal_read_rgb_cmd_blue_duty(&rgb->duty[BLUE], NULL);
    (void)app_signal_read_rgb_cmd_period_ms(&rgb->period, NULL);
    (void)app_signal_read_rgb_cmd_on_ms(&rgb->on, NULL);
}

/** @brief Capture the post-dispatch generation when fresh authority is acquired. */
static void permission_update(const lamp_cmd_t *lamp, const rgb_cmd_t *rgb)
{
    if (comm_take_permit_gap())
        permitted = false;
    if (!app_signal_read_authority_permit(&state.authority, NULL))
        state.authority = RTE_AUTHORITY_UNKNOWN;

    if (state.mode != RTE_SELECTED_MODE_REMOTE || state.authority != RTE_AUTHORITY_ALLOW) {
        permitted = false;
        return;
    }
    if (!permitted) {
        permitted = true;
        wait_lamp = true;
        wait_rgb = true;
        lamp_baseline = lamp->stamp.generation;
        rgb_baseline = rgb->stamp.generation;
        return;
    }
    if (lamp->stamp.valid && lamp->stamp.generation != lamp_baseline)
        wait_lamp = false;
    if (rgb->stamp.valid && rgb->stamp.generation != rgb_baseline)
        wait_rgb = false;
}

/** @brief Keep communication freshness observable even when policy blocks use. */
static rte_command_quality_t command_quality(bool seen, bool fresh)
{
    if (fresh)
        return RTE_COMMAND_QUALITY_FRESH;
    if (seen)
        return RTE_COMMAND_QUALITY_STALE;
    return RTE_COMMAND_QUALITY_NEVER;
}

static bool blink_on(blink_t *blink, uint32_t period, uint32_t on,
                     const uint8_t duty[3], uint32_t now)
{
    if (period == 0U) {
        blink->active = false;
        return false;
    }

    bool changed = !blink->active;
    if (period != blink->period || on != blink->on)
        changed = true;
    if (memcmp(blink->duty, duty, sizeof(blink->duty)) != 0)
        changed = true;
    if (changed) {
        blink->active = true;
        blink->period = (uint16_t)period;
        blink->on = (uint16_t)on;
        memcpy(blink->duty, duty, sizeof(blink->duty));
        blink->phase_ms = 0;
    } else {
        uint32_t elapsed = (now - blink->previous_ms) % period;
        blink->phase_ms = (blink->phase_ms + elapsed) % period;
    }
    blink->previous_ms = now;
    return blink->phase_ms < on;
}

static void choose_lamps(const lamp_cmd_t *cmd, uint32_t now)
{
    uint8_t pattern[CHANNELS];
    bool flashing = false;
    bool on_phase = false;
    bool local = state.mode == RTE_SELECTED_MODE_LOCAL;
    bool remote = permitted && !wait_lamp && cmd->stamp.valid;
    bool local_level[3] = {latch[RED], latch[GREEN], latch[RED] && latch[GREEN]};

    state.lamp_quality = command_quality(comm_lamp_seen(), cmd->stamp.valid);
    state.tag_valid = cmd->stamp.valid;
    state.tag = 0;
    if (state.tag_valid)
        state.tag = (uint8_t)cmd->tag;
    state.generation = (uint8_t)cmd->stamp.generation;
    state.lamp_source = RTE_CONTROL_SOURCE_SAFE_OFF;
    if (local)
        state.lamp_source = RTE_CONTROL_SOURCE_LOCAL;
    else if (remote)
        state.lamp_source = RTE_CONTROL_SOURCE_REMOTE;
    for (unsigned i = 0; i < CHANNELS; ++i) {
        rte_lamp_request_t request = cmd->request[i];
        bool invalid = request == RTE_LAMP_REQUEST_INVALID;
        if (request == RTE_LAMP_REQUEST_BLINK && cmd->on > cmd->period) {
            invalid = true;
            if (cmd->stamp.valid)
                state.lamp_quality = RTE_COMMAND_QUALITY_POLICY_INVALID;
        }

        state.lamp[i] = RTE_LAMP_REQUEST_OFF;
        if (local && local_level[i])
            state.lamp[i] = RTE_LAMP_REQUEST_ON;
        else if (!local && remote && !invalid)
            state.lamp[i] = request;

        pattern[i] = (uint8_t)state.lamp[i];
        if (state.lamp[i] == RTE_LAMP_REQUEST_BLINK)
            flashing = true;
    }
    /* One phase per lamp group. A new pattern starts its blink channels together. */
    if (flashing)
        on_phase = blink_on(&lamp_phase, cmd->period, cmd->on, pattern, now);
    else
        lamp_phase.active = false;
    for (unsigned i = 0; i < CHANNELS; ++i) {
        state.level[i] = state.lamp[i] == RTE_LAMP_REQUEST_ON;
        if (state.lamp[i] == RTE_LAMP_REQUEST_BLINK)
            state.level[i] = on_phase;
    }
}

/** @brief POT2 chooses one color; both POT measurements are required. */
static void choose_rgb(const rgb_cmd_t *cmd, const body_io_t *io, uint32_t now)
{
    bool invalid = cmd->mode == RTE_RGB_MODE_INVALID;
    state.rgb_quality = command_quality(comm_rgb_seen(), cmd->stamp.valid);
    if (cmd->mode == RTE_RGB_MODE_BLINK && cmd->on > cmd->period) {
        invalid = true;
        if (cmd->stamp.valid)
            state.rgb_quality = RTE_COMMAND_QUALITY_POLICY_INVALID;
    }
    state.pot_fresh = io->analog[0] == RTE_ANALOG_QUALITY_VALID &&
                      io->analog[1] == RTE_ANALOG_QUALITY_VALID;
    memset(state.duty, 0, sizeof(state.duty));
    state.rgb_source = RTE_CONTROL_SOURCE_SAFE_OFF;
    state.rgb_mode = RTE_RGB_MODE_OFF;

    if (state.mode == RTE_SELECTED_MODE_LOCAL) {
        rgb_phase.active = false;
        if (!state.pot_fresh)
            return;
        unsigned color = RED;
        if (io->mv[1] >= 3334U)
            color = BLUE;
        else if (io->mv[1] >= 1667U)
            color = GREEN;
        state.rgb_source = RTE_CONTROL_SOURCE_LOCAL;
        state.rgb_mode = RTE_RGB_MODE_SOLID;
        state.duty[color] = (uint8_t)((io->mv[0] * 100U + 2500U) / 5000U);
        return;
    }
    bool active = permitted && !wait_rgb;
    if (!cmd->stamp.valid || invalid)
        active = false;
    if (!active) {
        rgb_phase.active = false;
        return;
    }

    state.rgb_source = RTE_CONTROL_SOURCE_REMOTE;
    state.rgb_mode = cmd->mode;
    if (state.rgb_mode != RTE_RGB_MODE_OFF) {
        for (unsigned i = 0; i < CHANNELS; ++i)
            state.duty[i] = (uint8_t)cmd->duty[i];
    }
    if (state.rgb_mode == RTE_RGB_MODE_BLINK) {
        if (!blink_on(&rgb_phase, cmd->period, cmd->on, state.duty, now))
            memset(state.duty, 0, sizeof(state.duty));
    } else {
        rgb_phase.active = false;
    }
}

void body_app_init(void)
{
    memset(&state, 0, sizeof(state));
    memset(keys, 0, sizeof(keys));
    memset(latch, 0, sizeof(latch));
    memset(edges, 0, sizeof(edges));
    lamp_phase = (blink_t){0};
    rgb_phase = (blink_t){0};
    permitted = false;
    wait_lamp = true;
    wait_rgb = true;
    for (unsigned i = 0; i < CHANNELS; ++i)
        state.button[i] = RTE_BUTTON_STATE_QUALIFYING;
    state.mode = RTE_SELECTED_MODE_LOCAL;
}

const body_state_t *body_app_step(uint32_t now_ms)
{
    lamp_cmd_t lamp;
    rgb_cmd_t rgb;
    const body_io_t *io = board_io_state();
    scan_keys(io, now_ms);
    read_commands(&lamp, &rgb);
    permission_update(&lamp, &rgb);
    choose_lamps(&lamp, now_ms);
    choose_rgb(&rgb, io, now_ms);
    return &state;
}

#if CONFIG_CAN_MANAGED == 1
const body_state_t *body_app_finalize_remote(unsigned groups)
{
    if ((groups & COMM_RGB_GROUP) != 0U) {
        /* CAN1 authority spans both groups; permission reacquisition needs new commands. */
        (void)comm_take_permit_gap();
        permitted = false;
        wait_lamp = true;
        wait_rgb = true;
        if (!app_signal_read_authority_permit(&state.authority, NULL))
            state.authority = RTE_AUTHORITY_UNKNOWN;
        groups |= COMM_LAMP_GROUP;
    }
    lamp_cmd_t lamp;
    rgb_cmd_t rgb;
    read_commands(&lamp, &rgb);
    if ((groups & COMM_LAMP_GROUP) != 0U) {
        state.lamp_quality = command_quality(comm_lamp_seen(), lamp.stamp.valid);
        /* A CAN1 authority cut can leave a fresh CAN0 command: its policy
         * validity does not change merely because the output is inhibited. */
        if (lamp.stamp.valid && lamp.on > lamp.period) {
            for (unsigned i = 0; i < CHANNELS; ++i) {
                if (lamp.request[i] == RTE_LAMP_REQUEST_BLINK)
                    state.lamp_quality = RTE_COMMAND_QUALITY_POLICY_INVALID;
            }
        }
        state.tag_valid = lamp.stamp.valid;
        state.tag = 0U;
        if (state.tag_valid)
            state.tag = (uint8_t)lamp.tag;
        state.generation = (uint8_t)lamp.stamp.generation;
        if (state.mode == RTE_SELECTED_MODE_REMOTE) {
            state.lamp_source = RTE_CONTROL_SOURCE_SAFE_OFF;
            for (unsigned i = 0; i < CHANNELS; ++i) {
                state.lamp[i] = RTE_LAMP_REQUEST_OFF;
                state.level[i] = false;
            }
            lamp_phase.active = false;
        }
    }
    if ((groups & COMM_RGB_GROUP) != 0U) {
        state.rgb_quality = command_quality(comm_rgb_seen(), rgb.stamp.valid);
        if (rgb.stamp.valid && rgb.mode == RTE_RGB_MODE_BLINK && rgb.on > rgb.period)
            state.rgb_quality = RTE_COMMAND_QUALITY_POLICY_INVALID;
        if (state.mode == RTE_SELECTED_MODE_REMOTE) {
            state.rgb_source = RTE_CONTROL_SOURCE_SAFE_OFF;
            state.rgb_mode = RTE_RGB_MODE_OFF;
            memset(state.duty, 0, sizeof(state.duty));
            rgb_phase.active = false;
        }
    }
    return &state;
}
#endif

void body_events_publish(uint32_t now_ms)
{
    for (unsigned i = 0; i < CHANNELS; ++i) {
        rte_button_action_t action = RTE_BUTTON_ACTION_RELEASE;
        if (edges[i] == NO_EDGE)
            continue;
        if (edges[i] == PRESS_EDGE)
            action = RTE_BUTTON_ACTION_PRESS;
        edges[i] = NO_EDGE;
        ++state.seq;
        if (demo_event((rte_button_id_t)i, action, state.seq, now_ms))
            continue;
        if (state.event_rejects < UINT16_MAX)
            ++state.event_rejects;
    }
}
