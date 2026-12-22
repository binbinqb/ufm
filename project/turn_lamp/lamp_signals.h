#ifndef TURN_LAMP_SIGNALS_H
#define TURN_LAMP_SIGNALS_H

/* 写灯完成后发布本轮信号，发送调度只读已发布的值。 */
void lamp_signals_publish(void);

#endif
