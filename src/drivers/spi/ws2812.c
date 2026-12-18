/*
 * miaofng@2020-02-25 initial version
 * ws2812c intelligent control led, 256level*RGB(24bit colors)
 * scan freq = 2KHz(30fps->1024pix, 800kbps)
 * SPI = 72MHz-36MHz-18MHz(55.5nS)-9MHz(111nS)-4.5MHz(222nS)
 * CODE0: 220nS~380nS(H), 580nS~1.6uS(L) => 1111 1000 0000 0000@18MHz(H=278nS, L=611nS)
 * CODE1: 580nS~1.6uS(H), 220nS~420nS(L) => 1111 1111 1110 0000@18MHz(H=611nS, L=278nS)
 * RST: >280uS(L)
 * - interface: spi, 8Mhz, 8bit, CPOL=0(sck low idle), CPHA=0(latch at 1st edge/rising edge of sck), msb first
 *
*/

#include "ulp/sys.h"
#include "ulp/ws2812.h"
#include "ulp/spi.h"
#include <stdint.h>

//LS v2.0 with 2n7002 inverter is hardware design error!!!
#if CONFIG_BOARD_ERP == 3336
#define WS2812_INV 1
#else
#define WS2812_INV 0
#endif

#if CONFIG_WS2812_09MHZ == 1
#define CONFIG_WS2812_MHZ 9
#endif

#if CONFIG_WS2812_18MHZ == 1
#define CONFIG_WS2812_MHZ 18
#endif

#if CONFIG_WS2812_12MHZ == 1
#define CONFIG_WS2812_MHZ 12
#endif

#if CONFIG_WS2812_MHZ == 18 //Tclk = 55.5nS
#define WS2812_CODE0 0xF800 //1111 1000 0000 0000(H=278nS, L=611nS) >> 220nS~380nS(H), 580nS~1.6uS(L)
#define WS2812_CODE1 0xFFE0 //1111 1111 1110 0000(H=611nS, L=278nS) >> 580nS~1.6uS(H), 220nS~420nS(L)
#elif CONFIG_WS2812_MHZ == 9  //Tclk = 111nS
#define WS2812_CODE0 0xE000 //1110 0000 0000 0000(H=333nS, L=1.4uS) >> 220nS~380nS(H), 580nS~1.6uS(L)
#define WS2812_CODE1 0xFFF8 //1111 1111 1111 1000(H=1.4uS, L=333nS) >> 580nS~1.6uS(H), 220nS~420nS(L)
#elif CONFIG_WS2812_MHZ == 12 //Tclk = 83.3nS
/*measured from scope
CODE0@0xE000: H= 300nS(<380nS) L=1420nS(<1.6uS)
CODE1@0xFFFC: H=1420nS(<1.6uS) L= 350nS(<420nS)
*/
#define WS2812_CODE0 0xE000 //1110 0000 0000 0000(H=250nS, L=1.25u) >> 220nS~380nS(H), 580nS~1.6uS(L)
#define WS2812_CODE1 0xFFFC //1111 1111 1111 1100(H=1.25u, L=250nS) >> 580nS~1.6uS(H), 220nS~420nS(L)
#else
#error "CONFIG_WS2812_MHZ setting error"
#endif

#define WS2812_CBITS 24 //24bit color
#define WS2812_PIXEL_WORDS (WS2812_CBITS + 2)
#define WS2812_PIXEL_BYTES (WS2812_PIXEL_WORDS << 1)

#define WITH_TIMER 0
#if WITH_TIMER == 1
static int ws2812_timer = 0;
#endif

static void *ws2812_txdat = NULL;

void ws2812_init(const spi_bus_t *spi)
{
	spi_cfg_t cfg = {
		.cpol = 0, //not used
		.cpha = 0, //not used
#if CONFIG_CPU_HC32L13X == 1
		.bits = 8,
#else
		.bits = 16,
#endif
		.bseq = 1,
		.freq = CONFIG_WS2812_MHZ * 1000000, //18000000, //55.5nS per MOSI bit
	};

	spi->init(&cfg);
	spi->send(WS2812_INV ? -1 : 0); //WS2812 DI=0
}

static void ws2812_memset(uint16_t *vram, int grb)
{
	//note: data tranmit in order of GRB, high bit data 1st
	for(int i = 0; i < WS2812_CBITS; i ++) {
		int code = grb & (1 << (WS2812_CBITS - 1 - i)) ? WS2812_CODE1 : WS2812_CODE0;
		code = WS2812_INV ? ~code : code;
		vram[i] = code;
#if CONFIG_CPU_HC32L13X == 1
		/*hc32l13x only support 8bit mode and msb first
		but mcu is little endian, so we needs to change vram@uint16_t to big endian*/
		vram[i] = (code >> 8) | ((code & 0xFF) << 8);
#endif
	}

	vram[WS2812_CBITS] = WS2812_INV ? -1 : 0; //force MOSI to low level
	vram[WS2812_CBITS+1] = WS2812_INV ? -1 : 0; //force MOSI to low level
}

int ws2812_show(const spi_bus_t *spi, int *grb, int n)
{
#if WITH_TIMER == 1
	if(ws2812_timer) {
		//while(time_left(ws2812_timer) > 0);
		if(time_left(ws2812_timer) > 0) {
			//refresh too fast???
			return -1;
		}
		ws2812_timer = 0;
	}
#endif

	if(ws2812_txdat != NULL) {
		while(spi->poll() > 0);
		sys_free(ws2812_txdat);
	}

	ws2812_txdat = sys_malloc(WS2812_PIXEL_BYTES * n);
	sys_assert(ws2812_txdat != NULL);
	for(int i = 0; i < n; i ++) {
		uint16_t *vram = (uint16_t *) ws2812_txdat + i * WS2812_PIXEL_WORDS;
		ws2812_memset(vram, grb[i]);
	}

	spi->wbuf((char *) ws2812_txdat, NULL, WS2812_PIXEL_BYTES * n);

#if WITH_TIMER == 1
	ws2812_timer = time_get(2); //RST: >280uS(L)
#endif
	return 0;
}

#if 1
#include "shell/cmd.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const spi_bus_t *ws2812_debug = NULL;

static int cmd_ws2812_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"ws2812 GRB0 GRB1 ...	GRBn=0xGGRRBB\n"
	};

	if(argc < 2) {
		printf(usage);
		return 0;
	}

	if(ws2812_debug == NULL) {
		printf("<-1, error: ws2812_debug is NULL\n");
		return 0;
	}

	int grbs[8];
	int grbn = 0;
	for(int i = 1; i < argc; i ++, grbn ++) {
		int n = sscanf(argv[i], "%x", &grbs[grbn]);
		if(n != 1) {
			printf("<-2, para %d error!\n", i);
			break;
		}
	}

	if(grbn) {
		ws2812_show(ws2812_debug, grbs, grbn);
	}

	//ws2812_init(ws2812_debug);
	return 0;
}

const cmd_t cmd_ws2812 = {"ws2812", cmd_ws2812_func, "ws2812 cmds"};
DECLARE_SHELL_CMD(cmd_ws2812)
#endif
