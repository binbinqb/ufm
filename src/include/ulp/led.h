#ifndef __LED_H__
#define __LED_H__

#include <stdint.h>
#define LED_FLASH_MS 1000

typedef enum {
	LED_R,
	LED_G,
	LED_B,

	/*normally used as front panel indicator*/
	LED_EXT_R,
	LED_EXT_G,
	LED_EXT_Y,

	/*tower light & beeper*/
	LED_EXT_TR,
	LED_EXT_TG,
	LED_EXT_TY,
	LED_EXT_BP,

	LED_0,
	LED_1,
	LED_2,
	LED_3,
	LED_4,
	LED_5,
	LED_6,
	LED_7,

	//for multiple beeper channel support
	LED_BP_CH0,
	LED_BP_CH1,
	LED_BP_CH2,
	LED_BP_CH3,

	NR_OF_LED,

	LED_SYS = LED_G,
	LED_ERR = LED_R,
} led_t;

typedef enum {
	LED_OFF = 0,
	LED_ON
} led_status_t;

void led_init(void);
int led_update(void);

void led_on(led_t led);
void led_off(led_t led);
void led_inv(led_t led);
void led_flash(led_t led);

#define LED_COMBINE_NR_MAX 4
#define led_combine(mask) led_combine_set(0, mask)
int led_combine_set(int idx, int mask);

#define LED_COLOR_RD (0xFF0000)
#define LED_COLOR_YE (0xFFFF00)
#define LED_COLOR_GN (0x00FF00)
#define LED_COLOR_CY (0x00FFFF)
#define LED_COLOR_BU (0x0000FF)
#define LED_COLOR_VT (0xFF00FF) //purple

#define LED_COLOR_WH (0xFFFFFF)
#define LED_COLOR_OG (0xFFA500)
#define LED_COLOR_PK (0xFFC0CB)

void led_color(int32_t rgb);

/*hw led driver routines*/
void led_hwInit(void);
void led_hwSetStatus(led_t led, led_status_t status);

#define led_y led_on
#define led_n led_off
#define led_f led_flash
#define led_e led_error

#endif
