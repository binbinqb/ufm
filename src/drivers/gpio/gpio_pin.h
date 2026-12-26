/**
 * @file gpio_pin.h
 * @brief CVM0146 引脚表检查和底层访问共用同一种地址解析规则。
 */
#ifndef UFM_GPIO_PIN_H
#define UFM_GPIO_PIN_H

#include <stdbool.h>
#include <stddef.h>

#define GPIO_PORT_COUNT 5U

/* PA03、PA3 和 PTA3 都指向 A 口的第 3 位。 */
static inline bool gpio_parse_pin(const char *bind, unsigned *port, unsigned *pin)
{
	if (bind == NULL || *bind++ != 'P') {
		return false;
	}
	if (*bind == 'T') {
		++bind;
	}
	if (*bind < 'A' || *bind > 'E') {
		return false;
	}
	unsigned group = *bind++ - 'A';
	if (*bind < '0' || *bind > '9') {
		return false;
	}
	unsigned bit = *bind++ - '0';
	if (*bind >= '0' && *bind <= '9') {
		bit = bit * 10U + (*bind++ - '0');
	}
	if (*bind != '\0' || bit >= 32U) {
		return false;
	}
	*port = group;
	*pin = bit;
	return true;
}

#endif
