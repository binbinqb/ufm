/*
 *  bcmplc header file
 *  miaofng@2022-09-05 initial version
 */

#ifndef __PDAUX_H__
#define __PDAUX_H__

#include "pdiox.h"
#include "pdcan.h"
#include "ulp/can.h"

extern const can_bus_t *bsp_can;

int bsp_set_gpio(int idx, int yes);
int bsp_get_gpio(int idx);
int bsp_get_gpio_all(void);
void bsp_init_can(void);

void bsp_init(void);
void bsp_update(void);

#endif /* __PDAUX_H__ */
