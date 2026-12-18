/**
 *  irc_iq.c
 *  for new irc board core mcu
 *  2021-06-24 miaofng initial version
 *  slot_nr policy?
 *  - power up with fixed delay, then read the slot nr(âˆš normal logic)
 *  - when 1st time recv the mode cmd
 *
 */

#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "shell/cmd.h"
#include "ulp/nvm.h"
#include "ulp/spi.h"
#include "ulp/74hct595.h"
#include <string.h>
#include "common/bitops.h"
#include "ulp/can.h"
#include "slot.h"
#include "intrinsics.h"
#include "stm32g0xx_ll_system.h"

GPIO_DECLARE(GPIO_PP0, PC14, LED_R)
GPIO_DECLARE(GPIO_PP0, PC15, LED_G)

GPIO_DECLARE(GPIO_PP0, PB14, LED_EXT_R)
GPIO_DECLARE(GPIO_PP0, PB13, LED_EXT_G)

//console
GPIO_DECLARE_AF0(GPIO_AFPP, PB06, UART1_TX)
GPIO_DECLARE_AF0(GPIO_AFIN, PB07, UART1_RX)

//HANDL&HANDR
GPIO_DECLARE_INV(GPIO_IPU, PA10, HAND_L)
GPIO_DECLARE_INV(GPIO_PP0, PC07, HAND_R)

//CAN
const can_bus_t *bsp_can = &can1;
GPIO_DECLARE_AF3(GPIO_AFPP, PD01, CAN1_TX)
GPIO_DECLARE_AF3(GPIO_AFIN, PD00, CAN1_RX)

GPIO_DECLARE(GPIO_PP0, PB15, BUS0)
GPIO_DECLARE(GPIO_PP0, PA08, BUS1)
GPIO_DECLARE(GPIO_PP0, PA09, BUS2)
GPIO_DECLARE(GPIO_PP0, PC06, BUS3)

const spi_bus_t *bsp_spi = &spi2;
GPIO_DECLARE_AF1(GPIO_AFIN, PB02, RLY_MISO)
GPIO_DECLARE_AF5(GPIO_AFPP, PB10, RLY_SCLK)
GPIO_DECLARE_AF0(GPIO_AFPP, PB11, RLY_MOSI)

GPIO_DECLARE(GPIO_PP0, PB12, RLY_CSEL)
GPIO_DECLARE(GPIO_PP1, PB00, RLY_NRST)
GPIO_DECLARE(GPIO_PP1, PB01, RLY_NOEN)

static const hc595_t bsp_595 = {
	.spi = &spi2,
	.gpio_stcp = GPIO_HANDLE(RLY_CSEL),
	.gpio_noen = GPIO_HANDLE(RLY_NOEN),
	.gpio_nrst = GPIO_HANDLE(RLY_NRST)
};

static uint8_t bsp_image[SLOT_ROWS*SLOT_COLS/8];
static uint8_t slot_sw_line_status[SLOT_COLS]; //for fast bus switch purpose

//for dump purpose
static uint8_t slot_sw_vbus;
static uint8_t slot_sw_line;

#define _dbg(x) if(0) {x;}

void bsp_error(int ecode)
{
	gpio_set_fast(RLY_NOEN, ecode ? 1 : 0);
}

/**
 * bsp_wimg - 根据当前的红外反射模式(IRT模式)配置GPIO引脚和寄存器，以控制VBUS和线允许状态。
 * 该函数不接受参数，也不返回任何值。
 * 
 * 本函数通过分析当前的IRT模式，来决定哪些GPIO引脚应该被配置为高电平或低电平，
 * 以此控制与之相连的设备的电源或通信状态。同时，根据线允许和VBUS允许的配置，
 * 更新slot_sw_vbus状态，并通过GPIO口输出。
 */
void bsp_wimg(void)
{
    int vbus_allow = 0; // VBUS允许控制位，决定哪些VBUS引脚被允许输出高电平
    int line_allow = 0; // 线允许控制位，决定是否允许通过线路上的设备

    switch(irt_mode) {
    case IRT_MODE_L4R:
    case IRT_MODE_W4R:
        // 对于L4R和W4R模式，只允许A和B线路上的VBUS输出高电平，其他线路不允许
        line_allow = 0;
        vbus_allow = (1 << IRT_CODE_A) | (1 << IRT_CODE_B);
        break;
    case IRT_MODE_RPB:
        // 对于RPB模式，允许所有线路上的VBUS输出高电平
        line_allow = 0;
        vbus_allow = 0x0F;
        break;
    case IRT_MODE_RMX:
    case IRT_MODE_RX2:
        // 对于RMX和RX2模式，允许所有线路上的VBUS输出高电平，并且允许线路上的设备
        line_allow = 1;
        vbus_allow = 0x0F;
        break;
    default:
        // 默认情况下，不允许任何线路上的VBUS输出高电平
        line_allow = 0;
        vbus_allow = 0;
        break;
    }

    slot_sw_line = line_allow; // 更新线允许状态
    slot_sw_vbus = 0; // 重置VBUS状态

    // 遍历所有插槽列，根据vbus_allow和line_allow决定每个VBUS引脚的状态
    for(int col = 0; col < SLOT_COLS; col ++) {
        int vbusx_y = (vbus_allow & (1 << col)) && slot_sw_line_status[col];
        slot_sw_vbus |= vbusx_y ? (1 << col) : 0;
    }

    // 根据slot_sw_vbus的状态，设置GPIO引脚的输出状态
    gpio_set_fast(BUS0, slot_sw_vbus & 0x01);
    gpio_set_fast(BUS1, slot_sw_vbus & 0x02);
    gpio_set_fast(BUS2, slot_sw_vbus & 0x04);
    gpio_set_fast(BUS3, slot_sw_vbus & 0x08);
    // 更新HC595寄存器的状态，以反映最新的VBUS配置
    hc595_write_and_latch(&bsp_595, bsp_image, sizeof(bsp_image));
}

void bsp_reset_all(void)
{
	_dbg(printf("slot_exec: X15\n"))
	memset(bsp_image, 0x00, sizeof(bsp_image));
	memset(slot_sw_line_status, 0x00, sizeof(slot_sw_line_status));
}

/**
 * @brief 控制指定总线上的线路开关
 * 
 * 该函数用于根据输入参数控制指定总线上的线路开关。如果yes为真，则打开线路对应的继电器；反之，关闭继电器。
 * 
 * @param bus 指定的总线编号
 * @param line 指定的线路编号
 * @param yes 指令参数，为真则打开继电器，为假则关闭继电器
 */
void bsp_switch(int bus, int line, int yes)
{
    // 根据线路和总线编号计算出在bsp_image中的位索引
    int n = (line << 2) + bus;
    if(yes) {
        // 打开继电器，并更新线路状态
        bit_set(n, bsp_image); // 打开继电器
        slot_sw_line_status[bus] |= (1 << line); // 设置线路为打开状态
    }
    else {
        // 关闭继电器，并更新线路状态
        bit_clr(n, bsp_image); // 关闭继电器
        slot_sw_line_status[bus] &= ~(1 << line); // 清除线路为打开状态的标志
    }
}

void bsp_init(void)
{
	//note: ucpd2 ccx are shared with canfd_tx/rx
	LL_SYSCFG_DisableDBATT(LL_SYSCFG_UCPD2_STROBE);

	hc595_debug = &bsp_595;
	bsp_reset_all();

	hc595_init(&bsp_595);
	hc595_write_and_latch(&bsp_595, bsp_image, sizeof(bsp_image));
	hc595_out_enable(&bsp_595, 1);

	/*experiment shows:
	with speed=3MHz, real clk = 80MHz/32=2.5MHz
	wimg takes about 82.7uS(=60.7uS@SPI+22uS@LE)
	without SPI_DMA, only increase the freq has no effect
	there will interval between spi data frame with higher clock
	*/
	bsp_595.spi->ioctl(SPI_IOCTL_SPEED, 3000000);

	bsp_can_init();
}

/* when sys error exist, only accept
'mode' and 'ping' request
*/
void bsp_update(void)
{
	bsp_can_update();
}

static int cmd_bsp_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"bsp info              show slot current status\n"
		"bsp slot nr           force a slot nr(1-64, for debug use)\n"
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
		CMD_SLOT,
		CMD_SET,
		CMD_RST,
		CMD_DUMP,
	};

	static const char *cmd_list[] = {
		"info",
		"slot",
		"set",
		"rst",
		"dump",
	};

	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;
	int col, row;

	switch(cmd) {
	case CMD_INFO:
		printf("<+0, {'slot':%d, 'mode':'%s', 'esys':'0x%04X'}\n",
			slot_nr,
			irt_mode_names[irt_mode],
			sys_ecode
		);
		return 0;
	case CMD_SLOT:
		sys_verify(argc == 3);
		{
			int slot = 0;
			sys_verify(!xtoi(argv[2], &slot));
			sys_verify(slot > 0);
			slot_change_slot_nr(slot);
		}
		break;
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
		irt_slot_dump(slot_sw_line, slot_sw_vbus, bsp_image);
		break;
	default:
		sys_verify(1 == 0);
		break;
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

const cmd_t cmd_bsp = {"bsp", cmd_bsp_func, "bsp debug cmds"};
DECLARE_SHELL_CMD(cmd_bsp)