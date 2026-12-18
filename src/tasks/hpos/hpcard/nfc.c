/**
 *  hpcard_nfc.c
 *  miaofng@2019-06-22 initial version
 */

#include "ulp/sys.h"
#include "shell/cmd.h"
#include "shell/shell.h"
#include "nfc.h"
#include "ulp/gpio.h"
#include "ulp/i2c.h"

#define NFC_KBPS KBPS(100)
#define NFC_CHIP_USR 0xA6
#define NFC_CHIP_SYS 0xAE

//NFC
#if CONFIG_BOARD_ERP < 3360
GPIO_DECLARE(GPIO_PP0, PE6, NFC_VDD)
#define NFC_VDD_Y() GPIOE->ODR |= (1 << 6)
#define NFC_VDD_N() GPIOE->ODR &= ~(1 << 6)
#else
GPIO_DECLARE(GPIO_PP0, PD7, NFC_VDD)
#define NFC_VDD_Y() GPIOD->ODR |= (1 << 7)
#define NFC_VDD_N() GPIOD->ODR &= ~(1 << 7)
#endif

//GPIO_DECLARE(GPIO_PP0, PC1, NFC_SCL)
//GPIO_DECLARE(GPIO_PP0, PC0, NFC_SDA)

void nfc_init(void)
{
	#define KBPS(x) (1000L*x)

	NFC_VDD_Y();
	i2c1.init(NFC_KBPS);
}

void nfc_halt(void)
{
	i2c1.stop();
	//NFC_VDD_N();
}

static void nfc_rd(uint8_t chip, uint16_t addr, void *data, int bytes)
{
	while(i2c1.poll(chip) != 0) {
		/*stm8l i2c has bug??
		deadlock in i2c_start_condition when NFC reader(such as mobilephone) exist
		according to experiment, i2c sw reset could solve the issue
		*/
		i2c1.init(NFC_KBPS);
	}
	i2c1.rbuf(chip, addr, sizeof(addr), data, bytes);
}

//bytes <= 4
static void nfc_wr(uint8_t chip, uint16_t addr, const void *data, int bytes)
{
	sys_assert(bytes <= 4);
	while(i2c1.poll(chip) != 0) {
		i2c1.init(NFC_KBPS);
	}
	//Page Write: START+DEV_R/W+ADDR_H+ADDR_L+DATA0+DATA1..+STOP
	i2c1.wbuf(chip, addr, sizeof(addr), data, bytes);
	//wait until write finish
	while(i2c1.poll(chip) != 0) {
		i2c1.init(NFC_KBPS);
	}
}

void nfc_usr_rd(uint16_t addr, void *data, int bytes)
{
	//nfc_rd(NFC_CHIP_USR, addr, data, bytes);
	int bsz = 0;
	uint8_t *dst = data;
	for(int i = 0; i < bytes; i += bsz) {
		bsz = bytes - i;
		bsz = bsz > 4 ? 4 : bsz;
		nfc_rd(NFC_CHIP_USR, addr + i, dst + i, bsz);
	}
}

void nfc_sys_rd(uint16_t addr, void *data, int bytes)
{
	nfc_rd(NFC_CHIP_SYS, addr, data, bytes);
}

void nfc_usr_wr(uint16_t addr, const void *data, int bytes)
{
	int bsz = 0;
	const uint8_t *src = data;

	//must locate in the boundary of a block
	sys_assert((addr & 0x03) == 0x00);
	for(int i = 0; i < bytes; i += bsz) {
		bsz = bytes - i;
		bsz = bsz > 4 ? 4 : bsz;
		nfc_wr(NFC_CHIP_USR, addr + i, src + i, bsz);
	}
}

void nfc_sys_wr(uint16_t addr, const void *data, int bytes)
{
	int bsz = 0;
	const uint8_t *src = data;

	//must locate in the boundary of a block
	sys_assert((addr & 0x03) == 0x00);
	for(int i = 0; i < bytes; i += bsz) {
		bsz = bytes - i;
		bsz = bsz > 4 ? 4 : bsz;
		nfc_wr(NFC_CHIP_SYS, addr + i, src + i, bsz);
	}
}
