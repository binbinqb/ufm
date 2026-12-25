/**
 * @file    com_m.h
 * @brief   Aggregate independent foreground communication requests.
 * @par File type
 * UFM communication middleware interface.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-25
 */
#ifndef ULP_COM_M_H
#define ULP_COM_M_H
#include "ulp/can.h"
#if CONFIG_CAN_MANAGED == 1
#include <stdbool.h>

typedef enum {
	COM_M_USER_APP = 0, COM_M_USER_POWER
} com_m_user_t;

typedef struct {
	unsigned channel;
	const can_bus_t *bus;
} com_m_cfg_t;

typedef struct {
	uint8_t requested_users; /**< @brief One bit per user; only that user's foreground writer changes it. */
	bool allowed;
} com_m_port_t;

typedef struct {
	uint8_t requested_users;
	bool requested;
	bool allowed;
} com_m_view_t;

/**
 * @brief Bind static caller arrays once; requests/permissions initially false.
 * @param[in] cfg All managed channel identities; live until reset.
 * @param[in,out] ports State array of count entries; ComM is the only writer.
 * @param[in] count Number of managed channels.
 * @return Zero on success, negative on rejection; all APIs are foreground-only.
 */
int com_m_init(const com_m_cfg_t *cfg, com_m_port_t *ports, unsigned count);
/** @brief Set or release a single user's request; idempotent. */
int com_m_request(unsigned channel, com_m_user_t user, bool requested);
/** @brief Set product permission independently of request bits. */
int com_m_allow(unsigned channel, bool allowed);
/** @brief Return a foreground request snapshot; output unchanged on invalid input. */
int com_m_get(unsigned channel, com_m_view_t *out);
#endif /* CONFIG_CAN_MANAGED */
#endif /* ULP_COM_M_H */
