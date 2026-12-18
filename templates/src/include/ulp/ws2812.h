/*
 * miaofng@2020-02-25 initial version
 */
#ifndef __WS2812_H__
#define __WS2812_H__

#include "ulp/spi.h"

#define WS2812_G(val) ((((int)val) & 0xFF) << 16)
#define WS2812_R(val) ((((int)val) & 0xFF) <<  8)
#define WS2812_B(val) ((((int)val) & 0xFF) <<  0)

//y := 0..1.0
#define WS2812_RGB_TO_GRB(rgb, y) ( \
	WS2812_G((int)(RGB_G(rgb) * y)) | \
	WS2812_R((int)(RGB_R(rgb) * y)) | \
	WS2812_B((int)(RGB_B(rgb) * y)) \
)

#define ws2812_send(spi, grb) do {\
	int val = grb; \
	ws2812_show(spi, &val, 1); \
} while(0)

void ws2812_init(const spi_bus_t *spi);
int ws2812_show(const spi_bus_t *spi, int *grb, int n);

//only for debug cmd usage
extern const spi_bus_t *ws2812_debug;

#endif /*__WS2812_H__*/
