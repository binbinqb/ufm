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
#include <string.h>
#include "common/circbuf.h"
#include "ulp/console.h"
#include "hvctrl.h"

static const uart_bus_t *uart_aux = &uart7;

static int hvt_aux_forward_cnsl_cmds(const char *cmdline, int bytes)
{
	uart_puts(uart_aux, cmdline);
	return 0;
}

static int hvt_aux_on_cnsl_rx_timeout(void)
{
	hvt_flags.new_frame_aux = 1;
	return 0;
}

static void hvt_aux_dump_cnsl_resp(void)
{
	if(uart_aux->poll() == 0)
		return;

	//new frame process
	if(!shell_is_muted(NULL)) {
		if(hvt_flags.new_frame_aux) {
			hvt_flags.new_frame_aux = 0;
			printf("\n$");
		}
	}

	//show data
	while(uart_aux->poll() > 0) {
		int c = uart_aux->recv();
		console_putchar(c);
		if(c == '\n') {
			if(!shell_is_muted(NULL)) {
				printf("$");
			}
		}
	}

	//config timer
	sys_alarm(10, hvt_aux_on_cnsl_rx_timeout);
}

void hvt_aux_init(void)
{
	uart_cmd = uart_aux;
	uart_init(uart_aux, 115200, NULL);
	cmd_forward("@aux_", hvt_aux_forward_cnsl_cmds);
}

void hvt_aux_update(void)
{
	hvt_aux_dump_cnsl_resp();
}
