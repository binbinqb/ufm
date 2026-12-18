/**
 *  rut.c
 *  for new irc board core mcu
 *  2021-07-17 miaofng initial version
 */

#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "irc.h"
#include <string.h>
#include "shell/cmd.h"

#define USE_GPIO 0

//route board relay ctrl
GPIO_DECLARE(GPIO_AFPP, PB15, RLY_MOSI)
GPIO_DECLARE(GPIO_AFIN, PB14, RLY_MISO) //not used
GPIO_DECLARE(GPIO_AFPP, PB13, RLY_SCLK)
GPIO_DECLARE(GPIO_PP0, PB12, RLY_CSEL) //=MBI5024_LATCH
GPIO_DECLARE(GPIO_PP1, PC06, RLY_NOEN)

static time_t bsp_timer_flash;
static uint32_t bsp_mbi_image;
static const mbi5025_t bsp_mbi = {
	.spi = &spi2,
	.gpio_le = GPIO_HANDLE(RLY_CSEL),
	.gpio_oe = GPIO_HANDLE(RLY_NOEN),
};

#if USE_GPIO == 1
//mbi5024, declare_inv because we want set 1 to enable the power or relay
GPIO_DECLARE_INV(GPIO_OD0, MBI#0:Q00, K00) //default = disable
GPIO_DECLARE_INV(GPIO_OD0, MBI#0:Q01, K24)
GPIO_DECLARE_INV(GPIO_OD0, MBI#0:Q02, K12)
GPIO_DECLARE_INV(GPIO_OD0, MBI#0:Q03, K03)
GPIO_DECLARE_INV(GPIO_OD0, MBI#0:Q04, K15)
GPIO_DECLARE_INV(GPIO_OD0, MBI#0:Q05, K18)
GPIO_DECLARE_INV(GPIO_OD0, MBI#0:Q06, K17)
GPIO_DECLARE_INV(GPIO_OD0, MBI#0:Q07, K19)
GPIO_DECLARE_INV(GPIO_OD0, MBI#0:Q08, K27)
GPIO_DECLARE_INV(GPIO_OD0, MBI#0:Q09, K14)
GPIO_DECLARE_INV(GPIO_OD0, MBI#0:Q10, K02)
GPIO_DECLARE_INV(GPIO_OD0, MBI#0:Q11, K21)
GPIO_DECLARE_INV(GPIO_OD0, MBI#0:Q12, K01)
GPIO_DECLARE_INV(GPIO_OD0, MBI#0:Q13, K25)
GPIO_DECLARE_INV(GPIO_OD0, MBI#0:Q14, K13)
GPIO_DECLARE_INV(GPIO_OD0, MBI#0:Q15, K22)

GPIO_DECLARE_INV(GPIO_OD0, MBI#1:Q00, K16) //default = disable
GPIO_DECLARE_INV(GPIO_OD0, MBI#1:Q01, K26)
GPIO_DECLARE_INV(GPIO_OD0, MBI#1:Q02, K05)
GPIO_DECLARE_INV(GPIO_OD0, MBI#1:Q03, K23)
GPIO_DECLARE_INV(GPIO_OD0, MBI#1:Q04, K06)
GPIO_DECLARE_INV(GPIO_OD0, MBI#1:Q05, K04)
GPIO_DECLARE_INV(GPIO_OD0, MBI#1:Q06, OD0)
GPIO_DECLARE_INV(GPIO_OD0, MBI#1:Q07, OD1)
GPIO_DECLARE_INV(GPIO_OD0, MBI#1:Q08, OD2)
GPIO_DECLARE_INV(GPIO_OD0, MBI#1:Q09, OD3)
GPIO_DECLARE_INV(GPIO_OD0, MBI#1:Q10, OD4)
GPIO_DECLARE_INV(GPIO_OD0, MBI#1:Q11, OD5)
GPIO_DECLARE_INV(GPIO_OD0, MBI#1:Q12, OD6)
GPIO_DECLARE_INV(GPIO_OD0, MBI#1:Q13, OD7)
GPIO_DECLARE_INV(GPIO_OD0, MBI#1:Q14, OD8)
GPIO_DECLARE_INV(GPIO_OD1, MBI#1:Q15, EN_VSLOT) //default = enable

void __sys_init(void) {
	gpio_mbi_init(&bsp_mbi, bsp_mbi_image, sizeof(bsp_mbi_image));
}
#endif

#if USE_GPIO == 1
static void bsp_rut_switch(int relays)
{
	for(int i = 0; i < 30; i ++) {
		char gpio_name[4];
		sprintf(gpio_name, "K%02d", i);
		int gpio = gpio_handle(gpio_name);
		if(gpio) {
			gpio_set_h(gpio, (relays & (1 << i)) ? 1 : 0);
			sys_mdelay(10);
		}
	}
}
#else
static uint32_t bsp_relays;
static uint8_t bsp_vslot_y = 1;
static uint8_t bsp_led_y = 1;

#define A(a) a
#define B(b) b+16
#define NC 32
const char bsp_relays_map[] = { \
	/*LS00-LS07*/ A( 0), A(12), A(10), A( 3), B( 5), B( 2), B( 4), NC,     \
	/*LS08-LS15*/ NC,    NC,    NC,    NC,    A( 2), A(14), A( 9), A( 4),  \
	/*LS15-LS23*/ B( 0), A( 6), A( 5), A( 7), NC,    A(11), A(15), B( 3),  \
	/*LS24-LS31*/ A( 1), A(13), B( 1), A( 8), NC,    NC,    NC,    NC      \
};

/*to conver relay name order(LSn) to mbi5024 control line nr(Km)*/
static int bsp_rut_map(int relays)
{
	int image = 0;
	for(int i = 0; i < sizeof(bsp_relays_map); i ++) {
		if(relays & (1 << i)) {
			int K = bsp_relays_map[i];
			if(K != NC) {
				image |= 1 << K;
			}
		}
	}

	/*B15 = EN_+5V*/
	if(bsp_vslot_y) image |= 1 << B(15);
	if(bsp_led_y) image |= 1 << B(14);
	return image;
}

static void bsp_rut_switch(int relays)
{
	bsp_relays = relays;
	bsp_mbi_image = bsp_rut_map(relays);
	mbi5025_write_and_latch(&bsp_mbi, &bsp_mbi_image, sizeof(bsp_mbi_image));
}
#endif

void bsp_rut_init(void)
{
#if USE_GPIO != 1
	mbi5025_init(&bsp_mbi);
	spi2.ioctl(SPI_IOCTL_SPEED, 5000000);
	bsp_vslot_y = 1;
	bsp_rut_switch(0x00);
#endif
	mbi5025_out_enable(&bsp_mbi, 1);
	mbi5025_debug = &bsp_mbi;
	bsp_timer_flash = time_get(1000);
}

void bsp_rut_update(void)
{
	if(time_left(bsp_timer_flash) < 0) {
		bsp_timer_flash = time_get(1000);
		bsp_led_y = !bsp_led_y;
		bsp_rut_switch(bsp_relays);
	}
}

int bsp_rut_mode(irt_mode_t mode)
{
	int ecode = -1;
	#define LS(n) (1 << n)
	static const int images[] = {
		0x00, /*INVALID*/

		LS(12)|LS(14)|LS(27), /*HVR|LV*/
		LS(18)|LS(15)|LS(23)|LS(21)|LS(27), /*L4R|LV, real 4 line resistor measurement*/
		LS(17)|LS(15)|LS(24)|LS(21)|LS(27), /*W4R|LV, use Is!*/
		LS(18)|LS(15)|LS(27), /*L2T|LV, dmm sense pin is open*/

		LS(18)|LS(23)|LS(0)|LS(1)|LS(2)|LS(3)|LS(6), /*RPB*/
		LS(18)|LS(23)|LS(0)|LS(1)|LS(2)|LS(3)|LS(4), /*RMX*/
		LS(18)|LS(23)|LS(0)|LS(1)|LS(2)|LS(3)|LS(5), /*RX2*/

		LS(25)|LS(16)|LS(18), /*VHV*/
		LS(26)|LS(16)|LS(18), /*VLV*/
		LS(17)|LS(16)|LS(13), /*IIS*/

		LS(19)|LS(15)|LS(27), /*ExIRT|LV*/
		0x00, /*OFF*/
	};

	sys_verify(mode < IRT_NR_OF_MODE);
	bsp_rut_switch(images[mode]);
	ecode = 0;
error:
	return ecode;
}

#if USE_GPIO != 1
static int cmd_rut_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"rut dump               dump rut board each relay status\n"
		"rut k5=0 k06=1 k10=1.. set rut relays with net lable name\n"
		"rut kxx                query rut relay status\n"
		"rut vslot [0/1]        slot power-up/dn\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_DUMP,
		CMD_VSLOT,
	};

	const char *cmd_list[] = {
		"dump",
		"vslot",
	};

	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_DUMP: {
		for(int i = 0; i < sizeof(bsp_relays_map); i ++) {
			int K = bsp_relays_map[i];
			if(K != NC) {
				if(bsp_relays & (1 << i)) {
					printf("K%02d = 1\n", i);
				}
			}
		}
	}
	return 0;
	case CMD_VSLOT: {
			if(argc > 2) {
				int yes;
				sys_verify(sscanf(argv[2], "%d", &yes) == 1);
				bsp_vslot_y = yes ? 1 : 0;
				bsp_rut_switch(bsp_relays);
				break;
			}
		}
		printf("<%+d, bsp_vslot_y\n", bsp_vslot_y);
		return 0;
	default:
		if(strchr(argv[1], '=')) {
			int relays_msk = 0;
			int relays_val = 0;
			for(int i = 1; i < argc; i ++) {
				int lsx, yes;
				sys_verify(sscanf(&argv[i][1], "%d=%d", &lsx, &yes) == 2);
				sys_verify((lsx >= 0) && (lsx < 32));
				relays_msk |= LS(lsx);
				relays_val |= yes ? LS(lsx) : 0x00;
			}

			int relays = bsp_relays & (~relays_msk);
			relays |= relays_val;
			bsp_rut_switch(relays);
			break;
		}
		else {
			int lsx;
			sys_verify(argc == 2);
			sys_verify(sscanf(&argv[1][1], "%d", &lsx) == 1);
			sys_verify((lsx >= 0) && (lsx < 32));
			printf("<%+d, k%d\n", bsp_relays & LS(lsx), lsx);
			return 0;
		}
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

const cmd_t cmd_rut = {"rut", cmd_rut_func, "rut cmds"};
DECLARE_SHELL_CMD(cmd_rut)

#endif
