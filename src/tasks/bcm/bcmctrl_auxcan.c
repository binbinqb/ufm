/**
 *  2022-07-20 miaofng initial version
 */

#include <intrinsics.h>
#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "linux/hashtable.h"
#include "linux/jhash.h"
#include "ulp/74hct595.h"
#include "ulp/spi.h"
#include "ulp/can.h"
#include "ulp/nvm.h"
#include "ulp/os.h"
#include "shell/cmd.h"
#include "shell/shell.h"
#include "bcmctrl.h"
#include <string.h>
#include "ch32f20x_gpio.h"

GPIO_DECLARE(GPIO_IPD, PC13, AUX_IDX)

GPIO_DECLARE(GPIO_PP0, PC15, LED_G)
GPIO_DECLARE(GPIO_PP0, PC14, LED_R)

GPIO_DECLARE(GPIO_PP1, PA04, LIN1_NSLP)
GPIO_DECLARE(GPIO_PP0, PA05, LIN1_NWAK)
GPIO_DECLARE(GPIO_PP1, PB12, LIN2_NSLP)
GPIO_DECLARE(GPIO_PP0, PB13, LIN2_NWAK)

GPIO_DECLARE(GPIO_AFPP, PA09, UART1_TX)
GPIO_DECLARE(GPIO_AFIN, PA10, UART1_RX)

GPIO_DECLARE(GPIO_AFPP, PB09, CAN_TX)
GPIO_DECLARE(GPIO_AFIN, PB08, CAN_RX)

GPIO_DECLARE(GPIO_AFPP, PA02, UART2_TX)
GPIO_DECLARE(GPIO_AFIN, PA03, UART2_RX)

GPIO_DECLARE(GPIO_AFPP, PB10, UART3_TX)
GPIO_DECLARE(GPIO_AFIN, PB11, UART3_RX)

static void bcm_init(void)
{
#if CONFIG_UART_CMD == 1
	uart_cmd = &uart2;
#endif
	GPIO_PinRemapConfig(GPIO_Remap1_CAN1, ENABLE);
	int aux = gpio_get_fast(AUX_IDX);
	if(aux) {
		cmd_opt_prefix("aux2_");
		shell_prompt(NULL, "aux2# ");
	}
	else {
		cmd_opt_prefix("aux1_");
		shell_prompt(NULL, "aux1# ");
	}

	can_cfg_t cfg = CAN_CFG_DEF;
	can_cmd->init(&cfg);
}

static void bcm_update(void)
{
}

/*do not response in case cmd is not send to us
to avoid conflict with other slave mcus
*/
int cmd_na_func(int argc, char *argv[])
{
	if(cmd_has_prefix(argv[0])) {
		cmd_error(CMD_ERR_NCMD);
	}
	return 0;
}

int main(void)
{
	sys_init();
	shell_mute(NULL);
	//shell_prompt(NULL, "irc_hv# ");
	bcm_init();
	__enable_interrupt();
	while(1) {
		sys_update();
		bcm_update();
	}
}
