/**
 *  \file test.c
 *  \brief Brief description
 */

#include "led.h"
#include "sys.h"
#include "mcp23s17.h"
#include "console.h"
#include <stdio.h>
#include <string.h>

static char kvm_mcp_reg_OLATA = 0;
static char kvm_mcp_reg_OLATB = 0;

const mcp23s17_t kvm_mcp = {
	.bus = &spi1,
	.option = 0,
	.hwaddr = 0,
	.ck_mhz = 10,
};

/**
 *  \brief led driver callback
 *
 *  \return None
 *
 *  \details
 *  LED_R = PD7
 *  LED_G = PD6
 */
void led_hwInit(void)
{
	//LED_R = PA4, LED_G = PA5
	GPIOA->DDR |= (1 << 4) | (1 << 5); //output
	GPIOA->CR1 |= (1 << 4) | (1 << 5); //push-pull
}

void led_hwSetStatus(led_t led, led_status_t status)
{
	char mask, mcp_mask1, mcp_mask2;
	switch(led) {
	case LED_SYS:
		mask = 1 << 5;
		mcp_mask1 = (1 << 7);
		mcp_mask2 = (1 << 5);
		break;
	default:
		mask = 1 << 4;
		mcp_mask1 = (1 << 6);
		mcp_mask2 = (1 << 4);
		break;
	};

	if(status) {
		GPIOA->ODR |= mask;
		kvm_mcp_reg_OLATB |= mcp_mask1;
		kvm_mcp_reg_OLATB &= ~ mcp_mask2;
	}
	else {
		GPIOA->ODR &= ~mask;
		kvm_mcp_reg_OLATB &= ~ mcp_mask1;
		kvm_mcp_reg_OLATB |= mcp_mask2;
	}
}

static void kvm_init(void)
{
	mcp23s17_Init(&kvm_mcp);
	mcp23s17_WriteByte(&kvm_mcp, ADDR_IODIRA, 0x00);
	mcp23s17_WriteByte(&kvm_mcp, ADDR_IODIRB, 0x0f); //PB3..0 = GPI
	mcp23s17_WriteByte(&kvm_mcp, ADDR_GPPUB, 0x0f); //PB3..0 = GPI
	led_on(LED_SYS);
	led_on(LED_ERR);
	led_off(LED_SYS);
	led_off(LED_ERR);
	led_flash(LED_SYS);
}

static void kvm_switch(int ch)
{
	/*
	para: ch = 0..15, 16=0, 17=1, 18=2, ...
	CH KVM DESC
	00 16  IPC
	01 01  MPC_WIN#01
	02 02  MPC_WIN#02
	03 03  MPC_WIN#03
	...
	15 15  MPC_WIN#15
	16 16  IPC
	*/

	ch = ch & 0x0f;
	printf("kvm: switch to ch #%02d\n", ch == 0 ? 16 : ch);

	const unsigned char map[] = {
		0x0f, 0x00, 0x02, 0x01,
		0x03, 0x08, 0x0a, 0x09,
		0x0b, 0x04, 0x06, 0x05,
		0x07, 0x0c, 0x0e, 0x0d
	};

	char kvm_ch = map[ch];
	kvm_mcp_reg_OLATA = (ch << 4) | kvm_ch;
}

static char line[16];
int idx = 0;

static int kvm_plc_ch = -1;
static int kvm_usb_ch = -1;

static void kvm_update(void)
{
	unsigned char input = 0;
	mcp23s17_ReadByte(&kvm_mcp, ADDR_GPIOB, &input);
	input = ~input;
	input = input & 0x0f; //PB0..3@MCP23S17
	if(kvm_plc_ch != input) {
		kvm_plc_ch = input;
		kvm_switch(kvm_plc_ch);
	}

	if(console_IsNotEmpty()) {
		char c = console_getchar();
		if((c >= '0') && (c <= '9')){
			line[idx] = c;
			idx ++;
		}
		else {
			line[idx] = 0;
			kvm_usb_ch = atoi(line);
			memset(line, 0x00, sizeof(line));
			idx = 0;
			printf("\n");

			kvm_switch(kvm_usb_ch);
		}
	}

	mcp23s17_WriteByte(&kvm_mcp, ADDR_OLATA, kvm_mcp_reg_OLATA);
	mcp23s17_WriteByte(&kvm_mcp, ADDR_OLATB, kvm_mcp_reg_OLATB);
}

void main(void)
{
	sys_init();
	kvm_init();
	enableInterrupts();
	while(1) {
		sys_update();
		kvm_update();
	}
}
