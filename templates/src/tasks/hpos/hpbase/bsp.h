/*
*	miaofng@2019 initial version
*/
#ifndef __BSP_H_
#define __BSP_H_

#include "ulp/sys.h"
#include <stdint.h>

#if (CONFIG_BOARD_ERP >= 3481)
/*
GPIO_DECLARE(GPIO_PP0, PB03, LED_G) //led
GPIO_DECLARE(GPIO_PP0, PA15, LED_R)
*/
#define BSP_LED_SYS_Y() GPIOB->BSRR |= (1 << 3)
#define BSP_LED_SYS_N() GPIOB->BRR  |= (1 << 3)
#define BSP_LED_ERR_Y() GPIOA->BSRR |= (1 << 15)
#define BSP_LED_ERR_N() GPIOA->BRR  |= (1 << 15)
#endif

int bsp_init(void);
int bsp_vbat_get(void); //unit: mV

void bsp_on_halt_enter(void);
void bsp_on_halt_exit(void);

int bsp_measure(void);

#endif /*__BSP_H_*/

