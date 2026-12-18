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
#include "lwip/udp.h"
#include "hvctrl.h"

#define WITH_INSTR_SOCKET 1
#define WITH_PANEL_BUTTON 1

static int hvt_unit __nvm;
hvt_state_t hvt_state = HVT_STATE_INVALID;
const char *const hvt_state_names[] = HVT_STATE_NAMES;

#if WITH_INSTR_SOCKET == 1
#define DMM_PORT (NET_PORT_ISPNET_UART + 1) //2001
#define IRT_PORT (NET_PORT_ISPNET_UART + 2) //2002
#define DMM_BAUD 115200
#define IRT_BAUD 115200

static const uart_bus_t *dmm_uart = &uart2;
static const uart_bus_t *irt_uart = &uart3;

#define BAUD_IS_VALID(baud) ((baud >= 1200) && (baud <= 921600))
static int dmm_baud __nvm = DMM_BAUD;
static int irt_baud __nvm = IRT_BAUD;
#endif

static int hvt_set_ip_addr(int slot)
{
	int ecode = -1;
	ip_addr_t ip_addr;
	uint8_t *p = (uint8_t *) &ip_addr;

	net_set_ip_addr(NULL);
	struct netif *netif = netif_find(NETIF_NAME_DEFAULT);
	sys_verify(netif != NULL);
	ip_addr_copy(ip_addr, netif->ip_addr);
	p[3] += slot;
	netif_set_ipaddr(netif, &ip_addr);
error:
	return ecode;
}

int hvt_net_unit_get(void)
{
	return hvt_unit;
}

int hvt_net_unit_set(int slot)
{
	int ecode = -1;
	if(HVT_NET_SLOT_IS_VALID(slot)) {
		hvt_unit = slot;
		hvt_set_ip_addr(slot);
		net_broadcast_set_aux(NET_PORT_BROADCAST + hvt_unit);
		ecode = 0;
	}

	return ecode;
}

#if WITH_PANEL_BUTTON == 1
static void hvt_state_switch(int key_pressed_ms)
{
	static int key_pressed_ms_last = 0;
	#define KEY_DBUG_MS 1000  //hold the boot key > 1s
	#define KEY_PROG_MS 4000  //hold the boot key > 4s

	#define KEY_EVENT_PRES ((key_pressed_ms_last <= 0          ) && (key_pressed_ms > 0          ))
	#define KEY_EVENT_DBUG ((key_pressed_ms_last <= KEY_DBUG_MS) && (key_pressed_ms > KEY_DBUG_MS))
	#define KEY_EVENT_PROG ((key_pressed_ms_last <= KEY_PROG_MS) && (key_pressed_ms > KEY_PROG_MS))
	#define KEY_EVENT_RELS ((key_pressed_ms_last >  0          ) && (key_pressed_ms <=          0))

	//do state tranfer
	hvt_state_t new_state = hvt_state;
	switch(hvt_state) {
	case HVT_STATE_NORMAL:
		if(KEY_EVENT_DBUG) new_state = HVT_STATE_DEBUG;
		break;
	case HVT_STATE_DEBUG:
		if(KEY_EVENT_PRES) new_state = HVT_STATE_NORMAL;
		break;
	default:
		new_state = HVT_STATE_NORMAL;
		break;
	}

	//do state change now!
	sys_verify(new_state != hvt_state);
	switch(new_state) {
	case HVT_STATE_NORMAL:
		led_f(LED_EXT_G);
		led_n(LED_EXT_R);
		hvt_set_ip_addr(hvt_unit);
		break;
	case HVT_STATE_DEBUG:
		led_y(LED_EXT_G);
		led_n(LED_EXT_R);
		hvt_turn_off_all();
		hvt_set_ip_addr(0);
		break;
	default:
		sys_assert(1 == 0);
	}

	hvt_state = new_state;
error:
	key_pressed_ms_last = key_pressed_ms;
	return;
}

static void hvt_key_update(void)
{
	int pressed_ms = bsp_key_is_pressed();
	hvt_state_switch(pressed_ms);
}
#endif

void hvt_net_init(void)
{
	if(!nvm_is_null()) {
		hvt_net_unit_set(hvt_unit);
	}

#if WITH_INSTR_SOCKET == 1
	console_t *cnsl_uart = console_register_uart(dmm_uart, "DMM_UART");
	cnsl_net_t *cnsl_net = console_register_net(DMM_PORT, "DMM_TCP");
	console_bridge(cnsl_uart, cnsl_net->console);

	cnsl_uart = console_register_uart(irt_uart, "IRT_UART");
	cnsl_net = console_register_net(IRT_PORT, "IRT_TCP");
	console_bridge(cnsl_uart, cnsl_net->console);

	if(!BAUD_IS_VALID(dmm_baud))
		dmm_baud = DMM_BAUD;
	if(!BAUD_IS_VALID(irt_baud))
		irt_baud = IRT_BAUD;

	uart_init(dmm_uart, dmm_baud, NULL);
	uart_init(irt_uart, irt_baud, NULL);
#endif
}

void hvt_net_update(void)
{
#if WITH_PANEL_BUTTON == 1
	hvt_key_update();
#endif
}

static int cmd_baud_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"baud dmm [115200]      get(/set) baud of dmm\n"
		"baud irt [115200]      get(/set) baud of irt\n"
	};

	enum {
		CMD_DMM,
		CMD_IRT,
	};

	static const char *cmd_list[] = {"dmm", "irt"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;
	int baud;

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	if(argc > 2) {
		sys_verify(!xtoi(argv[2], &baud));
		sys_verify(BAUD_IS_VALID(baud));
	}

	switch(cmd) {
	case CMD_DMM:
		if(argc < 3) {
			cmd_return(
				"{'name':'DMM', 'baud': %d}",
				dmm_baud
			);
		}

		dmm_baud = baud;
		nvm_save();
		break;
	case CMD_IRT:
		if(argc < 3) {
			cmd_return(
				"{'name':'IRT', 'baud': %d}",
				irt_baud
			);
		}

		irt_baud = baud;
		nvm_save();
		break;

	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

DECLARE_CMD(cmd_baud) = {"baud", cmd_baud_func, "instr baudrate configuration"};
