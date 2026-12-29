/**
 * @file    demo_signals.c
 * @brief   Publish actual command, acceptance and pad state as separate DBC fields.
 * @details Periodic messages publish current state. An event is submitted once,
 *          and only accepted events update the readable fields.
 * @par File type
 * Product signal publication.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-25
 */
#include "demo_signals.h"
#include "app_signals.h"
#include "comm.h"
#include <stddef.h>

bool demo_event(rte_button_id_t id, rte_button_action_t action, uint8_t seq, uint32_t now_ms)
{
    const app_button_event_t event = {
        .button_event_id = id,
        .button_event_action = action,
        .button_event_seq = seq,
        .button_event_at_ms = now_ms
    };

    return comm_event_send(&event);
}

/* Only a mode transition adds a latest-state frame; the key edge remains a
 * separate one-shot event. A rejected request is not replayed on reconnect. */
static void publish_button_state(const body_state_t *s)
{
    const app_button_state_t snapshot = {
        .button_s2_state = s->button[0],
        .button_s3_state = s->button[1],
        .button_s4_state = s->button[2],
        .button_selected_mode = s->mode,
        .button_state_seq = s->seq
    };
    rte_selected_mode_t previous;
    const bool published = app_signal_read_button_selected_mode(&previous, NULL);

    if (!app_signal_write_button_state(&snapshot))
        return;
    if (published && previous != s->mode)
        (void)app_signal_request_latest_button_state();
}

void demo_publish(const body_state_t *s, const body_io_t *io, uint32_t now_ms)
{
    /* Values are bounded by product decisions and driver result encodings.
     * The binding still validates the complete periodic snapshot before packing. */
    /* LampState */
    (void)app_signal_write_lamp_state_red_request(s->lamp[0]);
    (void)app_signal_write_lamp_state_red_applied(io->applied[0]);
    (void)app_signal_write_lamp_state_red_pad(io->pad[0]);
    (void)app_signal_write_lamp_state_green_request(s->lamp[1]);
    (void)app_signal_write_lamp_state_green_applied(io->applied[1]);
    (void)app_signal_write_lamp_state_green_pad(io->pad[1]);
    (void)app_signal_write_lamp_state_blue_request(s->lamp[2]);
    (void)app_signal_write_lamp_state_blue_applied(io->applied[2]);
    (void)app_signal_write_lamp_state_blue_pad(io->pad[2]);
    (void)app_signal_write_lamp_state_source(s->lamp_source);
    (void)app_signal_write_lamp_state_quality(s->lamp_quality);
    (void)app_signal_write_lamp_state_authority(s->authority);
    (void)app_signal_write_lamp_state_tag_valid(s->tag_valid);
    (void)app_signal_write_lamp_state_online(comm_port_state(0) == RTE_PORT_STATE_ONLINE);
    (void)app_signal_write_lamp_state_tag(s->tag);
    (void)app_signal_write_lamp_state_generation(s->generation);

    publish_button_state(s);

    /* RgbState */
    (void)app_signal_write_rgb_state_red_requested(s->duty[0]);
    (void)app_signal_write_rgb_state_red_applied(io->duty[0]);
    (void)app_signal_write_rgb_state_red_quality(io->pwm[0]);
    (void)app_signal_write_rgb_state_green_requested(s->duty[1]);
    (void)app_signal_write_rgb_state_green_applied(io->duty[1]);
    (void)app_signal_write_rgb_state_green_quality(io->pwm[1]);
    (void)app_signal_write_rgb_state_blue_requested(s->duty[2]);
    (void)app_signal_write_rgb_state_blue_applied(io->duty[2]);
    (void)app_signal_write_rgb_state_blue_quality(io->pwm[2]);
    (void)app_signal_write_rgb_state_source(s->rgb_source);
    (void)app_signal_write_rgb_state_mode(s->rgb_mode);
    (void)app_signal_write_rgb_state_quality(s->rgb_quality);
    (void)app_signal_write_rgb_state_pot_fresh(s->pot_fresh);
    (void)app_signal_write_rgb_state_online(comm_port_state(1) == RTE_PORT_STATE_ONLINE);

    /* AnalogState */
    (void)app_signal_write_analog_pot1_mv(io->mv[0]);
    (void)app_signal_write_analog_pot1_quality(io->analog[0]);
    (void)app_signal_write_analog_pot2_mv(io->mv[1]);
    (void)app_signal_write_analog_pot2_quality(io->analog[1]);
    (void)app_signal_write_analog_vbat_mv(io->mv[2]);
    (void)app_signal_write_analog_vbat_quality(io->analog[2]);

    /* Heartbeat */
    (void)app_signal_write_heartbeat_uptime_ms(now_ms);
    (void)app_signal_write_heartbeat_can0_state(comm_port_state(0));
    (void)app_signal_write_heartbeat_can1_state(comm_port_state(1));
    (void)app_signal_write_heartbeat_selected_mode(s->mode);
    (void)app_signal_write_heartbeat_event_reject_count(s->event_rejects);
    (void)app_signal_write_heartbeat_event_seq(s->seq);
}
