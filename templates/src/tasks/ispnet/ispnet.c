/**
 *  \file test.c
 *  \brief Brief description
 */

#include <intrinsics.h>
#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "linux/hashtable.h"
#include "linux/jhash.h"
#include "ulp/mbi5025.h"
#include "ulp/can.h"
#include "ulp/nvm.h"
#include "ispnet.h"
#include "common/circbuf.h"
#include "ulp/console.h"

#define RX_FIFO_SIZE RX_BUF_SIZE

#if CONFIG_LIB_SHELL == 1
#include "shell/cmd.h"
#include "shell/shell.h"
#endif

#ifndef CONFIG_DRIVER_CONSOLE
#define printf(...)
#endif

#if CONFIG_BOARD_ERP == 3721 //YLCH579M
#define CONFIG_UART0_AS_CNSL 1
#endif

#if CONFIG_FLASH_NVM == 1
uint8_t ispnet_host[16] __nvm = { //customizable host name
	'I', 'S', 'P', 'N', 'E', 'T',
};

#define IP_DEF {192,168,1,200}
#define GW_DEF {0, 0, 0, 0}
#define NM_DEF {255,255,255,0}

uint8_t ispnet_ip[4] __nvm = IP_DEF;
uint8_t ispnet_gw[4] __nvm = GW_DEF;
uint8_t ispnet_nm[4] __nvm = NM_DEF;

uint32_t ispnet_baud __nvm = 115200;
#endif

#include "CH57x_gpio.h"
#include "ulp/uart.h"

GPIO_DECLARE(GPIO_IPU, PA15, UART0_RX)
GPIO_DECLARE(GPIO_PP1, PA14, UART0_TX)

#if CONFIG_BOARD_ERP == 3721 //YLCH579M
GPIO_DECLARE(GPIO_PP0, PB00, LED_G)
GPIO_DECLARE(GPIO_IPU, PA08, UART1_RX)
GPIO_DECLARE(GPIO_PP1, PA09, UART1_TX)
#else
GPIO_DECLARE(GPIO_PP0, PB22, LED_G) //BOOT0#
GPIO_DECLARE(GPIO_IPU, PA04, IDX0)
GPIO_DECLARE(GPIO_IPU, PA05, IDX1)
GPIO_DECLARE(GPIO_IPU, PA09, IDX2)
GPIO_DECLARE(GPIO_IPU, PA08, IDX3)
GPIO_DECLARE(GPIO_IPU, PA11, GPIO0)
GPIO_DECLARE(GPIO_IPU, PA10, GPIO1)
GPIO_DECLARE(GPIO_IPU, PA12, GPIO2)
GPIO_DECLARE(GPIO_IPU, PA13, GPIO3)

//GPIO_DECLARE(GPIO_IPU, PA04, UART3_RX)
//GPIO_DECLARE(GPIO_PP1, PA05, UART3_TX)
#endif

static volatile time_t ispnet_uart_timer_last_char;
static volatile int ispnet_uart_recv_bytes;
static uint8_t ispnet_uart_ibuf[RX_FIFO_SIZE];

static time_t ispnet_ctrl_timer_last_char;
static int ispnet_ctrl_ack_bytes;
static uint8_t ispnet_ctrl_ack[CTRL_ACK_FIFO_SZ];
static circbuf_t ispnet_ctrl_cmd;

SOCK_INF *sock_ctrl = NULL;
SOCK_INF *sock_uart = NULL;
SOCK_INF *sock_udp = NULL;

static uart_bus_t *ispnet_uart = &uart0;
static time_t ispnet_timer_net;

void __sys_tick(void)
{
	if(time_left(ispnet_timer_net) < 0) {
		ispnet_timer_net = time_get(10);
		net_isr_10ms();
	}
}

int ispnet_ctrl_poll(void)
{
	return buf_size(&ispnet_ctrl_cmd);
}

int ispnet_ctrl_recv(void)
{
	uint8_t data;
	buf_pop(&ispnet_ctrl_cmd, &data, 1);
	return data;
}

int ispnet_ctrl_send(int data)
{
	ispnet_ctrl_ack[ispnet_ctrl_ack_bytes ++] = (uint8_t) data;
	ispnet_ctrl_timer_last_char = time_get(10);
	if(ispnet_ctrl_ack_bytes >= CTRL_ACK_FIFO_SZ) {
		net_send(sock_ctrl, ispnet_ctrl_ack, ispnet_ctrl_ack_bytes);
		ispnet_ctrl_timer_last_char = 0;
		ispnet_ctrl_ack_bytes = 0;
	}
}

void net_on_recv(SOCK_INF *sock, uint8_t *data, int n)
{
	switch(sock->SourPort) {
	case PORT_CTRL:
		sock_ctrl = sock;
		buf_push(&ispnet_ctrl_cmd, data, n);
		break;
	case PORT_UART:
		sock_uart = sock;
		uart_send(ispnet_uart, data, n);
		break;
	default:
		break;
	}
}

void ispnet_init(void)
{
	console_t *console = NULL;
	uart_cfg_t cfg = UART_CFG_DEF;
	cfg.baud = ispnet_baud;

	ispnet_host[15] = 0;
	if(nvm_is_null() || (ispnet_ip[0] == 0) || (ispnet_ip[0] == 255)) {
		//restore default
		const uint8_t ip_def[] = IP_DEF;
		const uint8_t gw_def[] = GW_DEF;
		const uint8_t nm_def[] = NM_DEF;

		memcpy(ispnet_ip, ip_def, sizeof(ispnet_ip));
		memcpy(ispnet_gw, gw_def, sizeof(ispnet_gw));
		memcpy(ispnet_nm, nm_def, sizeof(ispnet_nm));
	}

	GPIOPinRemap(ENABLE, RB_PIN_UART0);
	ispnet_uart->init(&cfg);

#if CONFIG_BOARD_ERP == 3721 //YLCH579M
	console = console_register_uart(&uart1, "UART1");
	shell_register(console, CONFIG_SHELL_LEN_CMD_MAX, CONFIG_SHELL_LEN_HIS_MAX);
#endif

#if CONFIG_UART0_AS_CNSL == 1
	console = console_register_uart(&uart0, "UART0");
	shell_register(console, CONFIG_SHELL_LEN_CMD_MAX, CONFIG_SHELL_LEN_HIS_MAX);
#endif

	ispnet_ctrl_timer_last_char = 0;
	ispnet_ctrl_ack_bytes = 0;
	buf_init(&ispnet_ctrl_cmd, CTRL_CMD_FIFO_SZ);

	console_t new_console;
	new_console.name = "NET";
	new_console.send = ispnet_ctrl_send;
	new_console.recv = ispnet_ctrl_recv;
	new_console.poll = ispnet_ctrl_poll;
	console = console_register(&new_console);
	shell_register(console, CTRL_CMD_FIFO_SZ, CTRL_CMD_FIFO_SZ);
	shell_mute("NET");

	GetMACAddress(ispnet_mac);

	net_init();
	ispnet_timer_net = time_get(10);

	ispnet_uart_timer_last_char = 0;
	ispnet_uart_recv_bytes = 0;
}

void ispnet_update(void)
{
	while(ispnet_uart->poll()) {
		uint8_t data = (uint8_t) ispnet_uart->recv();
		if(ispnet_uart_recv_bytes >= RX_FIFO_SIZE) { //overflow ... send it out
			net_send(sock_uart, ispnet_uart_ibuf, ispnet_uart_recv_bytes);
			ispnet_uart_recv_bytes = 0;
		}

		ispnet_uart_ibuf[ispnet_uart_recv_bytes ++] = data;
		ispnet_uart_timer_last_char = time_get(10);
	}

	if(ispnet_uart_timer_last_char) {
		if(time_left(ispnet_uart_timer_last_char) < 0) { //rx timeout, send now
			if(ispnet_uart_recv_bytes > 0) {
				net_send(sock_uart, ispnet_uart_ibuf, ispnet_uart_recv_bytes);
				ispnet_uart_recv_bytes = 0;
			}
			ispnet_uart_timer_last_char = 0;
		}
	}

	if(ispnet_ctrl_timer_last_char) {
		if(time_left(ispnet_ctrl_timer_last_char) < 0) {
			net_send(sock_ctrl, ispnet_ctrl_ack, ispnet_ctrl_ack_bytes);
			ispnet_ctrl_timer_last_char = 0;
			ispnet_ctrl_ack_bytes = 0;
		}
	}
}

int main()
{
	sys_init();
	__enable_interrupt();
	ispnet_init();
	while(1) {
		sys_update();
		net_update();
		ispnet_update();
	}
}

int ispnet_index(void)
{
	int value = 0;
#if CONFIG_BOARD_ERP != 3721 //YLCH579M
	value |= gpio_get_fast(IDX0) ? 0 : 1;
	value |= gpio_get_fast(IDX1) ? 0 : 2;
	value |= gpio_get_fast(IDX2) ? 0 : 4;
	value |= gpio_get_fast(IDX3) ? 0 : 8;
#endif
	return value;
}

#if CONFIG_LIB_SHELL == 1
static int cmd_ispnet_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"ISPNET VERSION       get board erp nr\n"
		"ISPNET IDX!          get idx\n"
		"ISPNET BAUD          get uart baudrate\n"
		"ISPNET BAUD=9600     set uart baudrate\n"
		"ISPNET GPIOx         get GPIO0~3\n"
		"ISPNET GPIOx=PP0     set GPIOx mode\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_VERSION,
		CMD_IDX,
		CMD_BAUD,
		CMD_GPIO0,
		CMD_GPIO1,
		CMD_GPIO2,
		CMD_GPIO3,
	};

	char *gpio_name = argv[1];
	char *mode_name = strchr(gpio_name, '=');
	if(mode_name != NULL) {
		*mode_name ++ = '\0';
	}

	const char *cmd_list[] = {
		"VERSION", "IDX!", "BAUD",
		"GPIO0", "GPIO1", "GPIO2", "GPIO3",
	};

	int cmd = in_list_str(gpio_name, cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;
	int value = 0;

	switch(cmd) {
	case CMD_VERSION:
		value = CONFIG_BOARD_ERP;
		break;
	case CMD_IDX:
		value = ispnet_index();
		break;
	case CMD_BAUD:
		value = ispnet_baud;
		if(mode_name) {
			sys_verify(sscanf(mode_name, "%u", &value) == 1);
			ispnet_baud = value;
			mode_name = NULL;
		}
		break;

#if CONFIG_BOARD_ERP != 3721 //YLCH579M
	case CMD_GPIO0:
		value = gpio_get_fast(GPIO0);
		break;
	case CMD_GPIO1:
		value = gpio_get_fast(GPIO1);
		break;
	case CMD_GPIO2:
		value = gpio_get_fast(GPIO2);
		break;
	case CMD_GPIO3:
		value = gpio_get_fast(GPIO3);
		break;
#endif

	default:
		sys_verify(1 == 0);
	}

	if(mode_name == NULL) {
		printf("<%+d, GET %s=0x%02X!\n", value, gpio_name, value);
		return 0;
	}
	else {
		int ecode = gpio_cfg_mode(gpio_name, mode_name);
		sys_verify(ecode == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

DECLARE_CMD(cmd_ispnet) = {"ISPNET", cmd_ispnet_func, "ispnet cmd i/f"};

static int cmd_hostname_func(int argc, char *argv[])
{
	if(argc > 1) {
		strcpy(ispnet_host, argv[1]);
	}

	printf("<+0, %s\n", ispnet_host);
}

DECLARE_CMD(cmd_hostname) = {"hostname", cmd_hostname_func, "set/get hostname"};

static int cmd_ifconfig_func(int argc, char *argv[])
{
	/*
	ifconfig 192.168.1.200 255.255.255.0
	*/

	const char *emsg = CMD_ERR_PARA;
	if(argc > 1) {
		uint32_t ip[4];
		uint32_t nm[4];

		sys_verify(
			sscanf(argv[1], "%u.%u.%u.%u",
				&ip[0],
				&ip[1],
				&ip[2],
				&ip[3]
			) == 4
		);

		if(argc > 2) {
			sys_verify(
				sscanf(argv[2], "%u.%u.%u.%u",
					&nm[0],
					&nm[1],
					&nm[2],
					&nm[3]
				) == 4
			);
		}

		for(int i = 0; i < 4; i ++) {
			ispnet_ip[i] = (uint8_t) ip[i];
			if(argc > 2) ispnet_nm[i] = (uint8_t) nm[i];
		}
	}

	printf(
		"<+0, {"
			"'host':'%s', "
			"'index':%d, "
			"'inet':'%u.%u.%u.%u', "
			"'netmask':'%u.%u.%u.%u', "
			"'ether':'%02x:%02x:%02x:%02x:%02x:%02x'"
		"}\n",

		ispnet_host,
		ispnet_index(),
		ispnet_ip[0],
		ispnet_ip[1],
		ispnet_ip[2],
		ispnet_ip[3],
		ispnet_nm[0],
		ispnet_nm[1],
		ispnet_nm[2],
		ispnet_nm[3],
		ispnet_mac[0],
		ispnet_mac[1],
		ispnet_mac[2],
		ispnet_mac[3],
		ispnet_mac[4],
		ispnet_mac[5]
	);
	return 0;

error:
	cmd_error(emsg);
}

DECLARE_CMD(cmd_ifconfig) = {"ifconfig", cmd_ifconfig_func, "set/get ip msk gateway"};

#endif
