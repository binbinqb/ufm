#include "lamp_signals.h"
#include "app_signals.h"
#include "turn_lamp.h"
#include "hsd_sim.h"

static uint16_t voltage_mv(const hsd_channel_t *ch)
{
	if (!ch->valid || ch->mv > 5000)
		return UINT16_MAX;
	return ch->mv;
}

void lamp_signals_publish(void)
{
	const hsd_channel_t *left = hsd_channel(lamp_channel(LEFT_LAMP));
	const hsd_channel_t *right = hsd_channel(lamp_channel(RIGHT_LAMP));
	if (!left || !right)
		return;

	app_signal_write_turn_mode((app_turn_mode_t)turn_mode());
	app_signal_write_left_status((rte_lamp_state_t)lamp_status(LEFT_LAMP));
	app_signal_write_right_status((rte_lamp_state_t)lamp_status(RIGHT_LAMP));
	app_signal_write_left_output(left->on);
	app_signal_write_right_output(right->on);
	app_signal_write_left_diag_valid(lamp_diagnosed(LEFT_LAMP));
	app_signal_write_right_diag_valid(lamp_diagnosed(RIGHT_LAMP));

	/* 电压无效或超时也要更新，不能把上一次电压当成当前值。 */
	app_signal_write_left_voltage_mv(voltage_mv(left));
	app_signal_write_right_voltage_mv(voltage_mv(right));
}
