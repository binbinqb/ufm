#ifndef TURN_BUTTON_H
#define TURN_BUTTON_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
  NO_REQUEST,
  REQUEST_LEFT,
  REQUEST_RIGHT,
  TOGGLE_HAZARD
} request_t;

/* 输入已经转换为逻辑电平。每次按键只在识别完成的这一轮产生请求。 */
/** @brief Debounce logical levels; a negative GPIO error disarms only that key. */
request_t button_step(uint32_t now, int s2, int s3, int s4);

#endif
