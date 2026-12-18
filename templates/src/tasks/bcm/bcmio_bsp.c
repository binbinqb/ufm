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
#include "bcm.h"
#include "bcmio.h"
#include "common/bitops.h"

#include "ch32f20x_gpio.h"
#include "ch32f20x_exti.h"
#include "ch32f20x_misc.h"
#include "ch32f20x_can.h"
#define CONFIG_BCMIO_5A16_10A16  1
const can_bus_t *bsp_can = &can1;
static hc595_t bsp_hc595;

GPIO_DECLARE(GPIO_AFPP, PA09, UART1_TX)
GPIO_DECLARE(GPIO_AFIN, PA10, UART1_RX)

GPIO_DECLARE(GPIO_AFPP, PB09, CAN_TX)
GPIO_DECLARE(GPIO_AFPP, PB08, CAN_RX)

GPIO_DECLARE(GPIO_AFPP, PA05, RLY_SCLK)
GPIO_DECLARE(GPIO_AFPP, PA07, RLY_MOSI)
GPIO_DECLARE(GPIO_AFIN, PA06, RLY_MISO)
GPIO_DECLARE(GPIO_PP1 , PB00, RLY_NRST)
GPIO_DECLARE(GPIO_PP1 , PB01, RLY_NOEN)
GPIO_DECLARE(GPIO_PP0 , PA04, RLY_CSEL)

#if CONFIG_BCMIO_1A96 == 1
#define NR_OF_ROW 96

GPIO_DECLARE(GPIO_PP0, PB06, LED_R)
GPIO_DECLARE(GPIO_PP0, PB07, LED_G)

GPIO_DECLARE_INV(GPIO_IPU, PB05, IDX3)
GPIO_DECLARE_INV(GPIO_IPU, PB04, IDX0)
GPIO_DECLARE_INV(GPIO_IPU, PB03, IDX2)
GPIO_DECLARE_INV(GPIO_IPU, PA15, IDX1)

GPIO_DECLARE(GPIO_PP0, PA08, BUS00)
GPIO_DECLARE(GPIO_PP0, PB15, BUS01)
GPIO_DECLARE(GPIO_PP0, PB14, BUS02)
GPIO_DECLARE(GPIO_PP0, PB13, BUS03)
GPIO_DECLARE(GPIO_PP0, PB12, BUS04)
GPIO_DECLARE(GPIO_PP0, PB10, BUS05)
GPIO_DECLARE(GPIO_PP0, PB02, BUS06)
GPIO_DECLARE(GPIO_PP0, PA03, BUS07)
GPIO_DECLARE(GPIO_PP0, PA02, BUS08)
GPIO_DECLARE(GPIO_PP0, PA01, BUS09)
GPIO_DECLARE(GPIO_PP0, PA00, BUS10)
GPIO_DECLARE(GPIO_PP0, PC15, BUS11)

GPIO_DECLARE(GPIO_PP0, PC14, ASENS)
GPIO_DECLARE(GPIO_PP0, PC13, KSENS)
#endif

#if CONFIG_BCMIO_5A16_10A16 == 1
#define NR_OF_ROW 32

GPIO_DECLARE(GPIO_PP0, PC14, LED_R)
GPIO_DECLARE(GPIO_PP0, PC15, LED_G)

GPIO_DECLARE_INV(GPIO_IPU, PA00, IDX3)
GPIO_DECLARE_INV(GPIO_IPU, PA03, IDX0)
GPIO_DECLARE_INV(GPIO_IPU, PA01, IDX2)
GPIO_DECLARE_INV(GPIO_IPU, PA02, IDX1)

GPIO_DECLARE(GPIO_PP0, PA15, BUS00)
GPIO_DECLARE(GPIO_PP0, PB03, BUS01)
GPIO_DECLARE(GPIO_PP0, PB04, BUS02)
GPIO_DECLARE(GPIO_PP0, PB05, BUS03)

GPIO_DECLARE(GPIO_PP0, PB06, ASENS)
GPIO_DECLARE(GPIO_PP0, PB07, KSENS)
#endif

static const int gpio_bus_list[] = {
	GPIO_HANDLE(BUS00),
	GPIO_HANDLE(BUS01),
	GPIO_HANDLE(BUS02),
	GPIO_HANDLE(BUS03),

#if CONFIG_BCMIO_1A96 == 1
	GPIO_HANDLE(BUS04),
	GPIO_HANDLE(BUS05),
	GPIO_HANDLE(BUS06),
	GPIO_HANDLE(BUS07),
	GPIO_HANDLE(BUS08),
	GPIO_HANDLE(BUS09),
	GPIO_HANDLE(BUS10),
	GPIO_HANDLE(BUS11),
#endif
};

#define NR_OF_BUS (sizeof(gpio_bus_list) / sizeof(gpio_bus_list[0]))
#define NR_OF_RLY (NR_OF_ROW + NR_OF_BUS + 2) //2=ASense+KSense

const int bsp_nr_of_row = NR_OF_ROW;
const int bsp_nr_of_bus = NR_OF_BUS;

#define HC595_BYTES ((NR_OF_ROW + 7) >> 3)
#define IMAGE_BYTES ((NR_OF_RLY + 7) >> 3)
static uint8_t bsp_image[2][IMAGE_BYTES];
static uint8_t *bsp_image_cur = bsp_image[0];
static uint8_t *bsp_image_tmp = bsp_image[1];

/*mask which channel is used for out
could be changed by cmd i/f according to
the real jump resistor settings*/
static uint8_t bsp_image_out[IMAGE_BYTES];

//operate immediately
static int bsp_switch_bus(int bus, int yes); //bus = [0, bsp_nr_of_bus)
static int bsp_switch_xsn(int xsn, int yes); //xsense = 0(KSense)/1(Asense)

void bsp_execute(void)
{
	uint8_t *image;
	__disable_interrupt();

	{
		//swap
		image = bsp_image_cur;
		bsp_image_cur = bsp_image_tmp;
		bsp_image_tmp = image;

		//1.send row image to hc595
		hc595_write_and_latch(&bsp_hc595, bsp_image_cur, HC595_BYTES);

		//2.send bus image
		for(int bus = 0; bus < NR_OF_BUS; bus ++) {
			int yes = bsp_get_bus(bus);
			bsp_switch_bus(bus, yes);
		}

		//3.send xsn image
		for(int xsn = 0; xsn < 2; xsn ++) {
			int yes = bsp_get_xsn(xsn);
			bsp_switch_xsn(xsn, yes);
		}

		memcpy(bsp_image_tmp, bsp_image_cur, sizeof(bsp_image[0]));
	}

	__enable_interrupt();
}

void bsp_clear_all(void)
{
	memset(bsp_image_tmp, 0x00, IMAGE_BYTES);
}

void bsp_clear_all_input(void)
{
	for(int i = 0; i < bsp_nr_of_row; i ++) {
		if(!bit_get(i, bsp_image_out)) bsp_switch(i, 0);
	}
}

void bsp_clear_all_output(void)
{
	for(int i = 0; i < bsp_nr_of_row; i ++) {
		if(bit_get(i, bsp_image_out)) bsp_switch(i, 0);
	}
}

int bsp_switch(int idx, int yes)
{
	int ecode = -1;
	if((idx >= 0) && (idx < NR_OF_RLY)) {
		if(yes) bit_set(idx, bsp_image_tmp);
		else bit_clr(idx, bsp_image_tmp);
		ecode = 0;
	}
	return ecode;
}

//operate immediately
int bsp_switch_bus(int bus, int yes)
{
	int ecode = -1;
	if((bus >= 0) && (bus < bsp_nr_of_bus)) {
		int gpio_handle = gpio_bus_list[bus];
		gpio_set_h(gpio_handle, yes ? 1 : 0);
		ecode = 0;
	}
	return ecode;
}

//operate immediately
int bsp_switch_xsn(int xsn, int yes)
{
	int ecode = -1;
	if((xsn >= 0) && (xsn < 2)) {
		if(xsn) gpio_set_fast(ASENS, yes);
		else gpio_set_fast(KSENS, yes);
		ecode = 0;
	}
	return ecode;
}

int bsp_get_row(int row)
{
	int idx = BSP_IDX_ROW(row);
	return bit_get(idx, bsp_image_cur);
}

int bsp_get_bus(int bus)
{
	int idx = BSP_IDX_BUS(bus);
	return bit_get(idx, bsp_image_cur);
}

int bsp_get_xsn(int xsn)
{
	int idx = BSP_IDX_XSN(xsn);
	return bit_get(idx, bsp_image_cur);
}

int bsp_get_idx(void)
{
	int idx0 = gpio_get_fast(IDX0);
	int idx1 = gpio_get_fast(IDX1);
	int idx2 = gpio_get_fast(IDX2);
	int idx3 = gpio_get_fast(IDX3);
	int idx = (idx3 << 3)|(idx2 << 2)|(idx1 << 1)|(idx0 << 0);
	return idx;
}

void __sys_init(void)
{
	bsp_hc595.spi = &spi1;
	bsp_hc595.gpio_stcp = GPIO_HANDLE(RLY_CSEL);
	bsp_hc595.gpio_noen = GPIO_HANDLE(RLY_NOEN);
	bsp_hc595.gpio_nrst = GPIO_HANDLE(RLY_NRST);
	gpio_hc595_init(&bsp_hc595, bsp_image_cur, HC595_BYTES);
}

int bsp_cfg_can(void)
{
	can_filter_t filter_list[] = {
		{.cid = CAN_ID_PING, .msk = 0x700},
		{.cid = CAN_ID_CMD , .msk = CAN_MSK_SID},
	};

	return bsp_can->filt(filter_list,
		sizeof(filter_list)/sizeof(filter_list[0])
	);
}

void bsp_init(void)
{
	//config with hardware default
#if CONFIG_BCMIO_1A96 == 1 //32I + 64O
	memset(&bsp_image_out[0], 0x00, sizeof(bsp_image_out));
	memset(&bsp_image_out[4], 0xFF, sizeof(bsp_image_out) - 4);
#endif
#if CONFIG_BCMIO_5A16_10A16
	memset(bsp_image_out, 0xff, sizeof(bsp_image_out));
#endif

	GPIO_PinRemapConfig(GPIO_Remap1_CAN1, ENABLE);
	hc595_out_enable(&bsp_hc595, 1);

	can_cfg_t cfg = CAN_CFG_DEF;
	cfg.baud = BCM_CAN_BAUD;
	bsp_can->init(&cfg);
}

void bsp_update(void)
{
}

static void bsp_cmd_dumps_print(const char *prefix, int start, int end)
{
	printf("%s: [%3d, %3d) = y\n", prefix, start, end);
}

static void bsp_cmd_dumps(void)
{
	int start = -1, end;

	//1, dump row status
	for(int row = 0; row < bsp_nr_of_row; row ++) {
		int yes = bsp_get_row(row);
		if(start == -1) {
			if(yes) start = end = row;
		}
		else {
			if(!yes) {
				end = row;
				bsp_cmd_dumps_print("row", start, end);
				start = -1;
			}
			end += 1;
		}
	}

	if(start != -1) {
		//all relays left are be turned on
		bsp_cmd_dumps_print("row", start, end + 1);
	}

	//2, dump bus status
	start = -1;
	for(int bus = 0; bus < bsp_nr_of_bus; bus ++) {
		int yes = bsp_get_bus(bus);
		if(start == -1) {
			if(yes) start = end = bus;
		}
		else {
			if(!yes) {
				end = bus;
				bsp_cmd_dumps_print("bus", start, end);
				start = -1;
			}
			end += 1;
		}
	}

	if(start != -1) {
		//all relays left are be turned on
		bsp_cmd_dumps_print("bus", start, end + 1);
	}

	if(bsp_get_xsn(1)) printf("xsn: ASense = y\n");
	if(bsp_get_xsn(0)) printf("xsn: KSense = y\n");
}

static void cmd_bsp_dump(const void *image, int nr_of_bits)
{
	for(int i = 0; i < nr_of_bits; i ++) {
		if(bit_get(i, image)) {
			printf("<+0, CH%02d=y\n", i);
		}
	}
}

#include "shell/cmd.h"
static int cmd_bsp_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"bsp switch 1-10,15..    turn on/off relays\n"
		"bsp oimage 0-16         config which ch is output\n"
		"bsp clear               turn off all relays\n"
		"bsp dumps               show status of all relays\n"
		"bsp index               read ecoder switch status\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_SWITCH,
		CMD_OIMAGE,
		CMD_CLEAR,
		CMD_DUMPS,
		CMD_INDEX,
	};

	const char *cmd_list[] = {"switch", "oimage", "clear", "dumps", "index"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_SWITCH:
		{
			if(argc > 2) {
				bsp_clear_all();
				sys_verify(!cmd_pattern_get_ex(
						argv[2],
						bsp_image_tmp,
						NR_OF_RLY
					)
				);
				bsp_execute();
			}
			else {
				cmd_bsp_dump(bsp_image_cur, NR_OF_RLY);
			}
		}
		break;
	case CMD_OIMAGE:
		{
			if(argc > 2) {
				memset(bsp_image_out, 0x00, sizeof(bsp_image_out));
				sys_verify(!cmd_pattern_get_ex(
						argv[2],
						bsp_image_out,
						bsp_nr_of_row
					)
				);
			}
			else {
				cmd_bsp_dump(bsp_image_out, bsp_nr_of_row);
			}
		}
		break;

	case CMD_CLEAR:
		bsp_clear_all();
		bsp_execute();
		break;

	case CMD_DUMPS:
		bsp_cmd_dumps();
		break;

	case CMD_INDEX:
		{
			int idx = bsp_get_idx();
			printf("<%+d, bcmio_idx=%d\n", idx, idx);
		}
		break;

	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_bsp = {"bsp", cmd_bsp_func, "bsp debug cmds"};
DECLARE_SHELL_CMD(cmd_bsp)
