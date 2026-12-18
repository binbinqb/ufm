/*
 *	miaofng@2022-12-11 ucpd debug cmds
 *
 */

#include "ulp/sys.h"
#include "ulp/ucpd.h"
#include "shell/cmd.h"
#include <string.h>
#include <stdint.h>
#if CONFIG_STM32G0B1xx == 1
void USB_UCPD1_2_IRQHandler(void)
#else
void UCPD1_2_IRQHandler(void)
#endif
{
#if CONFIG_DRIVER_UCPD1 == 1
	UCPD1_IRQHandler();
#endif
#if CONFIG_DRIVER_UCPD2 == 1
	UCPD2_IRQHandler();
#endif
}
