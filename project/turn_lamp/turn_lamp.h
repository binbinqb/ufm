#ifndef TURN_LAMP_H
#define TURN_LAMP_H

#include "button.h"

typedef enum { TURN_OFF, TURN_LEFT, TURN_RIGHT, TURN_HAZARD } turn_mode_t;// 2hsd+3 button
typedef enum { LAMP_OFF, LAMP_ON, LAMP_FAULT, LAMP_INVALID } lamp_status_t;//一个灯
enum { LEFT_LAMP, RIGHT_LAMP, LAMP_COUNT };

turn_mode_t turn_mode(void);
void turn_step(uint32_t now, request_t request);
lamp_status_t lamp_status(unsigned side);
bool lamp_diagnosed(unsigned side);
unsigned lamp_channel(unsigned side);

#endif
