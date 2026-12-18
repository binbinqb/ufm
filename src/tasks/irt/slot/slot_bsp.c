/**
 *  irc_iq.c
 *  for new irc board core mcu
 *  2021-06-24 miaofng initial version
 *  slot_nr policy?
 *  - power up with fixed delay, then read the slot nr(√ normal logic)
 *  - when 1st time recv the mode cmd
 *
 */

#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "shell/cmd.h"
#include "ulp/nvm.h"
#include "ulp/spi.h"
#include "ulp/mbi5025.h"
#include <string.h>
#include "common/bitops.h"
#include "ulp/can.h"
#include "slot.h"
#include "intrinsics.h"

GPIO_DECLARE(GPIO_PP0, PB03, LED_G) //led
GPIO_DECLARE(GPIO_PP0, PA15, LED_R)

//console
#if CONFIG_CPU_STM32L4XX == 1
GPIO_DECLARE_AF7(GPIO_AFPP, PA09, UART1_TXD)
GPIO_DECLARE_AF7(GPIO_AFIN, PA10, UART1_RXD)
#endif

#if CONFIG_CPU_HC32F460 == 1
GPIO_DECLARE_AF32(GPIO_AFPP, PA09, UART1_TXD)
GPIO_DECLARE_AF33(GPIO_AFIN, PA10, UART1_RXD)
#endif

GPIO_DECLARE_INV(GPIO_IPU, PB01, A0)
GPIO_DECLARE_INV(GPIO_IPU, PB02, A1)
GPIO_DECLARE_INV(GPIO_IPU, PB10, A2)
GPIO_DECLARE_INV(GPIO_IPU, PB13, A4)
GPIO_DECLARE_INV(GPIO_IPU, PB14, A5)
GPIO_DECLARE_INV(GPIO_IPU, PB15, A6)
GPIO_DECLARE_INV(GPIO_IPU, PA08, A7)

#if CONFIG_BOARD_ERP == 3634
GPIO_DECLARE_INV(GPIO_IPU, PB11, A3)
GPIO_DECLARE(GPIO_PP0, PB09, LINE)
GPIO_DECLARE_AF9(GPIO_AFIN, PA11, CAN1_RX)
GPIO_DECLARE_AF9(GPIO_AFPP, PA12, CAN1_TX)
#else
GPIO_DECLARE_INV(GPIO_IPU, PB12, A3)
GPIO_DECLARE(GPIO_PP0, PA00, LINE)

#if CONFIG_CPU_STM32L4XX == 1
GPIO_DECLARE_AF9(GPIO_AFIN, PB08, CAN1_RX)
GPIO_DECLARE_AF9(GPIO_AFPP, PB09, CAN1_TX)
#endif

#if CONFIG_CPU_HC32F460 == 1
GPIO_DECLARE_AF51(GPIO_AFIN, PB08, CAN_RX)
GPIO_DECLARE_AF50(GPIO_AFPP, PB09, CAN_TX)
#endif

#endif

GPIO_DECLARE(GPIO_PP0, PB07, BUS0)
GPIO_DECLARE(GPIO_PP0, PB06, BUS1)
GPIO_DECLARE(GPIO_PP0, PB05, BUS2)
GPIO_DECLARE(GPIO_PP0, PB04, BUS3)

GPIO_DECLARE_INV(GPIO_IPU, PC13, DET)
GPIO_DECLARE(GPIO_PP1, PA01, LE_DE) //default TX0(=slot_error)
GPIO_DECLARE(GPIO_PP0, PA02, LE_TX)
GPIO_DECLARE(GPIO_IPU, PA03, LE_RX)

#if CONFIG_CPU_STM32L4XX == 1
GPIO_DECLARE_AF5(GPIO_AFPP, PA07, RLY_MOSI)
GPIO_DECLARE_AF5(GPIO_AFIN, PA06, RLY_MISO)
GPIO_DECLARE_AF5(GPIO_AFPP, PA05, RLY_SCLK)
#endif

#if CONFIG_CPU_HC32F460 == 1
GPIO_DECLARE_AF40(GPIO_AFPP, PA07, RLY_MOSI)
GPIO_DECLARE_AF41(GPIO_AFIN, PA06, RLY_MISO)
GPIO_DECLARE_AF43(GPIO_AFPP, PA05, RLY_SCLK)
#endif

GPIO_DECLARE(GPIO_PP0, PA04, RLY_CSEL) //=MBI5024_LATCH
GPIO_DECLARE(GPIO_PP1, PB00, RLY_NOEN)

static const mbi5025_t slot_mbi = {
	.spi = &spi1,
	.gpio_le = GPIO_HANDLE(RLY_CSEL),
	.gpio_oe = GPIO_HANDLE(RLY_NOEN),
};

static const can_bus_t *slot_can = &can1;

int slot_nr;
time_t slot_delay_timer;
static can_msg_t slot_can_rxmsg;
static can_msg_t slot_can_txmsg;
static uint16_t slot_image[SLOT_ROWS*SLOT_COLS/16];
static uint32_t slot_sw_line_status[SLOT_COLS]; //for fast bus switch purpose
static int slot_req_ping; //contains ping target
static int slot_req_mode; //contains mode request
static int slot_req_eisr; //isr error
static int slot_req_sdbg; //slot debug request
static int slot_req_srst; //system reset
static irt_sdbg_t slot_sdbg;
static time_t slot_timer_lost;
static uint8_t slot_with_ping;

//for dump purpose
static uint8_t slot_sw_vbus;
static uint8_t slot_sw_line;

#if SLOT_EXEC_IN_ISR == 1
#define _dbg(x) if(0) {x;}
#else
#define _dbg(x) if(1) {x;}
#endif

//thread-safe
void slot_bsp_request_error(int ecode) {
	slot_req_eisr = ecode;
}

//thread-safe
void slot_bsp_request_mode(int mode) {
#if SLOT_EXEC_IN_ISR == 1
	if(slot_bsp_mode(mode)) {
		slot_bsp_error(IRT_E_SLOT_MODE);
	}
#else
	slot_req_mode = mode;
#endif
}

int slot_bsp_can_send(const can_msg_t *msg)
{
	int ecode = -1;
	time_t deadline = time_get(10);
	while(slot_can->send(msg)) {
		if(time_left(deadline) < 0) {
			break;
		}
	}

	sys_verify(time_left(deadline) >= 0);
	ecode = 0;
error:
	return ecode;
}

void slot_bsp_error(int ecode)
{
	if(ecode == IRT_E_OK) {
		gpio_set_fast(LE_DE, 0);
		gpio_set_fast(LE_TX, 1);
		led_on(LED_SYS);
		led_off(LED_ERR);
	}
	else {
		gpio_set_fast(LE_DE, 1);
		gpio_set_fast(LE_TX, 0);
		if(ecode == IRT_E_SLOT_INIT) led_on(LED_SYS);
		else led_off(LED_SYS);
		led_on(LED_ERR);
	}

	sys_ecode = ecode;
}

void slot_bsp_wimg(void)
{
	int vbus_allow = 0;
	int line_allow = 0;

	switch(irt_mode) {
	case IRT_MODE_L4R:
	case IRT_MODE_W4R:
		line_allow = 0;
		vbus_allow = (1 << IRT_CODE_A) | (1 << IRT_CODE_B);
		break;
	case IRT_MODE_RPB:
		line_allow = 0;
		vbus_allow = 0x0F; //allow all
		break;
	case IRT_MODE_RMX:
	case IRT_MODE_RX2: //for slot card relay contact resistence measure
		line_allow = 1;
		vbus_allow = 0x0F;
		break;
	default:
		line_allow = 0;
		vbus_allow = 0;
		break;
	}

	slot_sw_line = line_allow;
	slot_sw_vbus = 0;
	for(int col = 0; col < SLOT_COLS; col ++) {
		int vbusx_y = (vbus_allow & (1 << col)) && slot_sw_line_status[col];
		slot_sw_vbus |= vbusx_y ? (1 << col) : 0;
	}

	gpio_set_fast(LINE, slot_sw_line);
	gpio_set_fast(BUS0, slot_sw_vbus & 0x01);
	gpio_set_fast(BUS1, slot_sw_vbus & 0x02);
	gpio_set_fast(BUS2, slot_sw_vbus & 0x04);
	gpio_set_fast(BUS3, slot_sw_vbus & 0x08);
	mbi5025_write_and_latch(&slot_mbi, slot_image, sizeof(slot_image));
}

void slot_bsp_reset_all(void)
{
	_dbg(printf("slot_exec: X15\n"))
	memset(slot_image, 0x00, sizeof(slot_image));
	memset(slot_sw_line_status, 0x00, sizeof(slot_sw_line_status));
}

void slot_bsp_switch(int bus, int line, int yes)
{
	int n = (line << 2) + bus;
	if(yes) {
		bit_set(n, slot_image); //turn on relay
		slot_sw_line_status[bus] |= (1 << line);
	}
	else {
		bit_clr(n, slot_image);
		slot_sw_line_status[bus] &= ~(1 << line);
	}
}

int slot_bsp_read_nr(void)
{
	int nr = 0;
	nr |= gpio_get_fast(A0) ? 0x01 : 0x00;
	nr |= gpio_get_fast(A1) ? 0x02 : 0x00;
	nr |= gpio_get_fast(A2) ? 0x04 : 0x00;
	nr |= gpio_get_fast(A3) ? 0x08 : 0x00;
	nr |= gpio_get_fast(A4) ? 0x10 : 0x00;
	nr |= gpio_get_fast(A5) ? 0x20 : 0x00;
	nr |= gpio_get_fast(A6) ? 0x40 : 0x00;
	nr |= gpio_get_fast(A7) ? 0x80 : 0x00;
	return nr;
}

int slot_bsp_mode(int new)
{
	int ecode = -1;
	irt_mode_t mode = IRT_MODE(new);
	sys_verify(mode < IRT_NR_OF_MODE);
	_dbg(printf("slot_mode: %s\n", irt_mode_names[mode]))
	irt_mode = mode;
	if(new & IRT_MODE_FLAG_ADD) {}
	else {
		slot_bsp_reset_all();
		slot_bsp_wimg();
	}
	slot_bsp_error(IRT_E_OK);
	ecode = 0;
error:
	return ecode;
}

void slot_can_isr_on_rx(const can_bus_t *can, can_msg_t *msg)
{
	//can_msg_print(NULL, msg);
	int ecode = IRT_E_SLOT_PARA;

	switch(msg->id) {
	case CAN_ID_PING:
		sys_verify(msg->dlc <= 1);
		slot_req_ping = (msg->dlc == 0) ? 1 : slot_req_ping;
		if(msg->dlc > 0) {
			if(slot_nr == msg->data[0]) {
				slot_req_ping = 1;
			}
		}
		break;
	case CAN_ID_MODE:
		sys_verify(msg->dlc >= 1);
		slot_bsp_request_mode(msg->data[0]);
		break;
	case CAN_ID_SRST:
		slot_req_srst = 1;
		break;
	case CAN_ID_EXEC:
		sys_verify((msg->dlc % sizeof(irt_instr_t)) == 0);
#if SLOT_EXEC_IN_ISR == 1
		ecode = IRT_E_SLOT_EXEC;
		slot_instr_last.word = *((uint32_t *) &msg->data[0]);
		sys_verify(!slot_exec(&slot_instr_last));
		if(msg->dlc > sizeof(irt_instr_t)) {
			slot_instr_last.word = *((uint32_t *) &msg->data[4]);
			sys_verify(!slot_exec(&slot_instr_last));
		}
#else
		ecode = IRT_E_SLOT_FULL;
		sys_verify(!slot_instrq_add(&msg->data[0]));
		if(msg->dlc > sizeof(irt_instr_t)) {
			sys_verify(!slot_instrq_add(&msg->data[4]));
		}
#endif
		break;
	case CAN_ID_SDBG:
		sys_verify(msg->dlc == sizeof(irt_sdbg_t));
		memcpy(&slot_sdbg, msg->data, sizeof(irt_sdbg_t));
		slot_req_sdbg = 1;
		break;
	default:
		//ignore unknown id
		break;
	}

	ecode = 0;
error:
	if(ecode) {
		slot_bsp_request_error(ecode);
	}
	return;
}

void slot_bsp_init(void)
{
	mbi5025_debug = &slot_mbi;
	slot_bsp_reset_all();
	mbi5025_init(&slot_mbi);
	mbi5025_write_and_latch(&slot_mbi, slot_image, sizeof(slot_image));
	mbi5025_out_enable(&slot_mbi, 1);

	/*experiment shows:
	with speed=3MHz, real clk = 80MHz/32=2.5MHz
	wimg takes about 82.7uS(=60.7uS@SPI+22uS@LE)
	without SPI_DMA, only increase the freq has no effect
	there will interval between spi data frame with higher clock
	*/
	spi1.ioctl(SPI_IOCTL_SPEED, 3000000);

	can_cmd = slot_can;
	can_cfg_t can_cfg = CAN_CFG_DEF;
	can_cfg.baud = 500000;
	can_filter_t filter = {
		.cid = CAN_ID_PING,
		.msk = 0x0700,
	};
	slot_can->init(&can_cfg);
	slot_can->ioctl(CAN_IOCTL_FILT_RX0, &filter, 1);
	slot_can->ioctl(CAN_IOCTL_ISR_RX0, slot_can_isr_on_rx);

	slot_nr = -1;
	slot_delay_timer = time_get(1000);
	sys_emsg = NULL; //force to use sys_emsg_list[]
	memset(&slot_can_txmsg, 0x00, sizeof(can_msg_t));
	memset(&slot_can_rxmsg, 0x00, sizeof(can_msg_t));
	slot_req_ping = 0;
	slot_req_mode = 0;
	slot_req_srst = 0;
	slot_with_ping = 1;
	slot_timer_lost = time_get(IRT_LOST_MS);
	slot_bsp_mode(IRT_MODE_OFF);

	/*keep in error state until 'mode' cmd is receieved*/
	slot_bsp_error(IRT_E_SLOT_INIT);
}

/* when sys error exist, only accept
'mode' and 'ping' request
*/
void slot_bsp_update(void)
{
	if(slot_delay_timer) {
		if(time_left(slot_delay_timer) < 0) {
			slot_delay_timer = 0;
			slot_nr = slot_bsp_read_nr();
		}
	}

	if(slot_req_eisr) {
		slot_bsp_error(slot_req_eisr);
		slot_req_eisr = 0;
	}

	if(slot_req_srst) {
		sys_reset();
		slot_req_srst = 0;
	}

	if(slot_req_sdbg) {
		int dest = slot_sdbg.dest;
		if((dest == slot_nr) || (dest == 0xFF)) {
			if(slot_sdbg.ping_y) {
				if(slot_sdbg.ping) {
					slot_with_ping = 1;
					slot_timer_lost = time_get(IRT_LOST_MS);
				}
				else {
					slot_with_ping = 0;
					if(sys_ecode == IRT_E_SLOT_LOST) {
						slot_bsp_error(IRT_E_OK);
					}
				}
			}

			if(slot_sdbg.dump_y) {
				irt_dump_t *dump = (irt_dump_t *) slot_can_txmsg.data;
				dump->slot = slot_nr;
				dump->sw_line = slot_sw_line;
				dump->sw_vbus = slot_sw_vbus;
				slot_can_txmsg.id = CAN_ID_DUMP0;
				slot_can_txmsg.dlc = sizeof(irt_dump_t);
				slot_bsp_can_send(&slot_can_txmsg);

				int bytes = sizeof(slot_image);
				uint8_t *image = (uint8_t *) slot_image;
				for(int i = 0; i < bytes; i += 8) {
					memcpy(slot_can_txmsg.data, &image[i], 8);
					slot_can_txmsg.id += 1;
					slot_can_txmsg.dlc = 8;
					slot_bsp_can_send(&slot_can_txmsg);
				}
			}
		}
		slot_req_sdbg = 0;
	}

#if SLOT_EXEC_IN_ISR == 1
#else
	if(slot_req_mode) {
		if(!slot_bsp_mode(slot_req_mode)) {
			__disable_interrupt();
			slot_instrq_flush();
			__enable_interrupt();
			if(slot_with_ping) slot_timer_lost = time_get(IRT_LOST_MS);
		}
		else slot_bsp_error(IRT_E_SLOT_MODE);
		slot_req_mode = 0;
	}
#endif

	if(slot_req_ping) {
		irt_echo_t echo = {
			.ecode = (int16_t) sys_ecode,
			.last.word = slot_instr_last.word,
			.diag = gpio_get_fast(DET),
			.mode = (uint8_t) irt_mode,
		};

		memcpy(slot_can_txmsg.data, &echo, sizeof(echo));
		slot_can_txmsg.id = CAN_ID_SLOT(slot_nr);
		slot_can_txmsg.dlc = sizeof(echo);
		slot_bsp_can_send(&slot_can_txmsg);
		if(slot_with_ping) slot_timer_lost = time_get(IRT_LOST_MS);
		slot_req_ping = 0;
	}

	if(slot_with_ping) {
		if(slot_timer_lost) {
			if(time_left(slot_timer_lost) < 0) {
				slot_bsp_error(IRT_E_SLOT_LOST);
				slot_timer_lost = 0;
			}
		}
	}
}

static int cmd_slot_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"slot info              show slot current status\n"
		"slot set bus line      turn on specified relays(bus=1-4, line=1-32)\n"
		"slot rst               turn off all\n"
		"slot ping              clear lost error forever\n"
		"slot dump              list all closed relay status\n"
	};

	if(argc == 1) {
		printf(usage);
		return 0;
	}

	enum {
		CMD_INFO,
		CMD_SET,
		CMD_RST,
		CMD_PING,
		CMD_DUMP,
	};

	static const char *cmd_list[] = {
		"info",
		"set",
		"rst",
		"ping",
		"dump",
	};

	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;
	int col, row;

	switch(cmd) {
	case CMD_INFO:
		printf("<%+d, {'slot': %d, 'mode': '%s'}\n",
			sys_ecode,
			slot_nr,
			irt_mode_names[irt_mode]
		);
		return 0;
	case CMD_PING:
		if(sys_ecode == IRT_E_SLOT_LOST) {
			slot_bsp_error(IRT_E_OK);
		}
		slot_timer_lost = 0;
		break;
	case CMD_SET:
		sys_verify(argc == 4);
		sys_verify(sscanf(argv[2], "%d", &col) == 1);
		sys_verify(sscanf(argv[3], "%d", &row) == 1);
		sys_verify((col >= 1) && (col <= SLOT_COLS));
		sys_verify((row >= 1) && (row <= SLOT_ROWS));
		slot_bsp_switch(IRT_SHIFT(col), IRT_SHIFT(row), 1);
		slot_bsp_wimg();
		break;
	case CMD_RST:
		slot_bsp_reset_all();
		slot_bsp_wimg();
		break;
	case CMD_DUMP:
		irt_slot_dump(slot_sw_line, slot_sw_vbus, slot_image);
		break;
	default:
		sys_verify(1 == 0);
		break;
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

const cmd_t cmd_slot = {"slot", cmd_slot_func, "slot cmds"};
DECLARE_SHELL_CMD(cmd_slot)
