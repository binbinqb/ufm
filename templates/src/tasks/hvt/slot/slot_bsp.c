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

#define _dbg(x) if(0) {x;}

static const can_bus_t *bsp_can = &can1;
static uint16_t bsp_image[SLOT_ROWS*SLOT_COLS/16];
static uint8_t bsp_sw_vbus; //=probe-(black)
static uint8_t bsp_sw_line; //=probe+(red)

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

int bsp_can_send(const can_msg_t *msg)
{
	int ecode = -1;
	time_t deadline = time_get(10);
	while(bsp_can->send(msg)) {
		if(time_left(deadline) < 0) {
			break;
		}
	}

	sys_verify(time_left(deadline) >= 0);
	ecode = 0;
error:
	return ecode;
}

void bsp_error(int ecode)
{
	switch(ecode) {
	case HVT_E_OK: //green
		gpio_set_fast(LE_DE, 0);
		gpio_set_fast(LE_TX, 1);
		led_on(LED_SYS);
		led_off(LED_ERR);
		break;
	case HVT_E_SLOT_INIT: //yellow
		gpio_set_fast(LE_DE, 1);
		gpio_set_fast(LE_TX, 0);
		led_on(LED_SYS);
		led_on(LED_ERR);
		break;
	default: //red
		gpio_set_fast(LE_DE, 1);
		gpio_set_fast(LE_TX, 0);
		led_off(LED_SYS);
		led_on(LED_ERR);
	}
}

void bsp_wimg(void)
{
	bsp_sw_line = hvt_mode_info_list[hvt_mode].probe ? 0x01 : 0x00;
	bsp_sw_vbus = hvt_mode_info_list[hvt_mode].probe ? 0x0F : 0x00;

	gpio_set_fast(LINE, bsp_sw_line);
	gpio_set_fast(BUS0, bsp_sw_vbus & 0x01);
	gpio_set_fast(BUS1, bsp_sw_vbus & 0x02);
	gpio_set_fast(BUS2, bsp_sw_vbus & 0x04);
	gpio_set_fast(BUS3, bsp_sw_vbus & 0x08);
	mbi5025_write_and_latch(&slot_mbi, bsp_image, sizeof(bsp_image));
}

void bsp_reset_all(void)
{
	_dbg(printf("slot_exec: X15\n"))
	memset(bsp_image, 0x00, sizeof(bsp_image));
	bsp_sw_vbus = 0;
	bsp_sw_line = 0;
}

void bsp_switch(int bus, int line, int yes)
{
	int n = (line << 2) + bus;
	if(yes) bit_set(n, bsp_image); //turn on relay
	else bit_clr(n, bsp_image);
}

int bsp_get_idx(void)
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
	return nr + 1;
}

int bsp_mode(int new)
{
	int ecode = -1;
	hvt_mode_t mode = HVT_MODE(new);
	sys_verify(mode < HVT_NR_OF_MODE);
	_dbg(printf("slot_mode: %s\n", hvt_mode_print(mode)))
	hvt_mode = mode;
	if(new & HVT_MODE_FLAG_ADD) {}
	else {
		bsp_reset_all();
		bsp_wimg();
	}

	ecode = 0;
error:
	return ecode;
}

int bsp_can_config_update(void)
{
	can_filter_t filter_list[] = {
		{.cid = CAN_CMD_PING | 0x00000, .msk = 0x70F}, //rx cmds to all
		{.cid = CAN_CMD_PING | slot_nr, .msk = 0x70F}, //rx cmds to myself
	};

	return bsp_can->filt(filter_list,
		sizeof(filter_list)/sizeof(filter_list[0])
	);
}

void bsp_init(void)
{
	bsp_reset_all();
	mbi5025_debug = &slot_mbi;
	mbi5025_init(&slot_mbi);
	mbi5025_write_and_latch(&slot_mbi, bsp_image, sizeof(bsp_image));
	mbi5025_out_enable(&slot_mbi, 1);

	/*experiment shows:
	with speed=3MHz, real clk = 80MHz/32=2.5MHz
	wimg takes about 82.7uS(=60.7uS@SPI+22uS@LE)
	without SPI_DMA, only increase the freq has no effect
	there will interval between spi data frame with higher clock
	*/
	spi1.ioctl(SPI_IOCTL_SPEED, 3000000);

	can_cmd = bsp_can;
	can_cfg_t cfg = CAN_CFG_DEF;
	cfg.baud = CAN_BAUD;
	bsp_can->init(&cfg);
	bsp_can_config_update();
	bsp_can->ioctl(CAN_IOCTL_ISR_RX0, slot_on_can_rx_isr);
}

/* when sys error exist, only accept
'mode' and 'ping' request
*/
void bsp_update(void)
{
}

//dump slot relay status
void bsp_dump(uint8_t sw_line, uint8_t sw_vbus, const void *image)
{
	printf("sw_line[-] = %d\n", sw_line);
	for(int col = 0; col < IRT_SLOT_COLS; col ++) {
		int busx_y = (sw_vbus & (1 << col)) ? 1 : 0;
		printf("sw_vbus[%c] = %d\n", irt_bus_names[col], busx_y);
	}

	for(int col = 0; col < IRT_SLOT_COLS; col ++) {
		for(int row = 0; row < IRT_SLOT_ROWS; row ++) {
			int n = (row << 2) + col;
			int y = bit_get(n, image);
			if(y) {
				printf("%c%02d = y\n",
					irt_bus_names[col],
					CMD_SHIFT(row)
				);
			}
		}
	}
}

static int cmd_bsp_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"bsp info              show slot current status\n"
		"bsp set bus line      turn on specified relays(bus=1-4, line=1-32)\n"
		"bsp rst               turn off all\n"
		"bsp dump              list all closed relay status\n"
	};

	if(argc == 1) {
		printf(usage);
		return 0;
	}

	enum {
		CMD_INFO,
		CMD_SET,
		CMD_RST,
		CMD_DUMP,
	};

	static const char *cmd_list[] = {
		"info",
		"set",
		"rst",
		"dump",
	};

	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;
	int col, row;

	switch(cmd) {
	case CMD_INFO:
		printf("<+0, {'slot': %d, 'mode': '%s', 'ecode': %d}\n",
			slot_nr,
			hvt_mode_print(hvt_mode),
			sys_ecode
		);
		return 0;
	case CMD_SET:
		sys_verify(argc == 4);
		sys_verify(sscanf(argv[2], "%d", &col) == 1);
		sys_verify(sscanf(argv[3], "%d", &row) == 1);
		sys_verify((col >= 1) && (col <= SLOT_COLS));
		sys_verify((row >= 1) && (row <= SLOT_ROWS));
		bsp_switch(IRT_SHIFT(col), IRT_SHIFT(row), 1);
		bsp_wimg();
		break;
	case CMD_RST:
		bsp_reset_all();
		bsp_wimg();
		break;
	case CMD_DUMP:
		bsp_dump(bsp_sw_line, bsp_sw_vbus, bsp_image);
		break;
	default:
		sys_verify(1 == 0);
		break;
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

DECLARE_CMD(cmd_bsp) = {"bsp", cmd_bsp_func, "bsp debug cmds"};
