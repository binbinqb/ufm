/**
 * @file    com_m.c
 * @brief   Bind static users and aggregate request bits without lifecycle ownership.
 * @par File type
 * UFM communication middleware implementation.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-25
 */
#include "ulp/com_m.h"
#include "ulp/can_sm.h"
#include "canif.h"

static const com_m_cfg_t *config;
static com_m_port_t *ports;
static unsigned port_count;

static com_m_port_t *find_port(unsigned channel)
{
	for (unsigned i = 0; i < port_count; ++i) {
		if (config[i].channel == channel)
			return &ports[i];
	}
	return NULL;
}

int com_m_init(const com_m_cfg_t *cfg, com_m_port_t *storage, unsigned count)
{
	if (config != NULL)
		return -1;
	if (cfg == NULL || storage == NULL)
		return -1;
	if (count == 0U)
		return -1;
	if (count != canif_managed_count())
		return -1;
	for (unsigned i = 0; i < count; ++i) {
		const canif_channel_t *port = canif_find(cfg[i].bus);
		if (port == NULL)
			return -1;
		if (port->owner != CANIF_MANAGED || port->channel != cfg[i].channel)
			return -1;
		for (unsigned j = 0; j < i; ++j) {
			if (cfg[j].channel == cfg[i].channel)
				return -1;
		}
	}
	for (unsigned i = 0; i < count; ++i)
		storage[i] = (com_m_port_t){0};
	config = cfg;
	ports = storage;
	port_count = count;
	return 0;
}

int com_m_request(unsigned channel, com_m_user_t user, bool requested)
{
	com_m_port_t *port = find_port(channel);
	if (port == NULL)
		return -1;
	if (user != COM_M_USER_APP && user != COM_M_USER_POWER)
		return -1;
	uint8_t bit = (uint8_t)(1U << (unsigned)user);
	if (requested)
		port->requested_users |= bit;
	else
		port->requested_users &= (uint8_t)~bit;
	return 0;
}

int com_m_allow(unsigned channel, bool allowed)
{
	com_m_port_t *port = find_port(channel);
	if (port == NULL)
		return -1;
	port->allowed = allowed;
	return 0;
}

int com_m_get(unsigned channel, com_m_view_t *out)
{
	const com_m_port_t *port = find_port(channel);
	if (port == NULL || out == NULL)
		return -1;
	out->requested_users = port->requested_users;
	out->requested = port->requested_users != 0U;
	out->allowed = port->allowed;
	return 0;
}

int com_m_get_access(unsigned channel, com_m_access_t *out)
{
	const com_m_port_t *port = find_port(channel);
	can_sm_view_t actual;

	if (port == NULL || out == NULL)
		return -1;
	if (can_sm_get(channel, &actual) != 0)
		return -1;

	/* 许可撤销立即生效。重新申请后仍须等 CanSM 确认本期有效并开门。 */
	*out = COM_M_BLOCKED;
	if (actual.phase == CAN_SM_FAULT_UNKNOWN) {
		*out = COM_M_FAULT;
		return 0;
	}
	if (!actual.epoch_valid)
		return 0;
	if (actual.gate == CANIF_GATE_RX_ONLY) {
		*out = COM_M_RX_ONLY;
		return 0;
	}
	/* 用户重新申请后，等前台实际撤销仅协议限制再开放业务。 */
	if (actual.protocol_only)
		return 0;
	if (!port->allowed || port->requested_users == 0U)
		return 0;
	if (actual.phase == CAN_SM_AVAILABLE && actual.gate == CANIF_GATE_FULL)
		*out = COM_M_FULL;
	return 0;
}
