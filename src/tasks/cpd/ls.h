/*
 *  light sensor board header file
 *  miaofng@2023-07-02 initial version
 */

#ifndef __LS_H__
#define __LS_H__

#include "ulp/ws2812.h"
#include "common/color.h"

#define WITH_PHOTO_DIODE 0 //PT42 support
#define WITH_COLOR_SENSE 1
#define WITH_SCANNER     1

#define LS_N 8
#define LS_FLASH_T_MS_DEF 2500
#define LS_FLASH_T_MS_MIN 200 //to avoid error trig
#define LS_FLASH_T_MS_MAX 5000 //to avoid error trig

typedef enum {
	LS_ERR_OK = 0,
	LS_ERR_NVM,
	LS_ERR_PCA,
	LS_ERR_LTR,
};

typedef enum {
	STATUS_INIT,
	STATUS_BUSY,
	STATUS_PASS,
	STATUS_FAIL,
} cpd_status_t;

typedef struct {
	int raw_r;
	int raw_g;
	int raw_b;
	int raw_y; //max of raw_r/g/b

	color_t rgb;
	color_t hsl;

	uint8_t c : 4; //led color

	/*note: y is only for flash detection, has no
	relation with ws2812 display on/off, especially
	in the case of breathing lights*/

	uint8_t y : 1; //led is on
	uint8_t f : 1; //flash

	time_t timer;
	int T; //for led flash detection
} ls_t;

typedef enum {
	LS_LED_OFF = 0,
	LS_LED_ON = 1,

	LS_LED_W = LS_LED_ON,
	LS_LED_R = 2,
	LS_LED_G = 3,
	LS_LED_B = 4,
	LS_LED_Y = 5, //yellow
	LS_LED_P = 6, //purple
	LS_LED_C = 7, //cyan
} ls_cidx_t;

typedef struct {
	unsigned hmin : 12; //range: 0-360
	unsigned hmax : 12; //range: 0-360
	ls_cidx_t cidx : 4; /*LS_LED_OFF -> not on use*/
} ls_clut_t;

#define LS_COLOR_ALL_WHITE 0x11111111
#define LS_COLOR_ALL_OFF 0
#define LS_COLOR_ALL_R 0x22222222
#define LS_COLOR_ALL_G 0x33333333
#define LS_COLOR_ALL_B 0x44444444

#define LS_COLOR_INIT LS_COLOR_ALL_OFF
#define LS_COLOR_BUSY LS_COLOR_ALL_OFF
#define LS_COLOR_FAIL LS_COLOR_ALL_R
#define LS_COLOR_PASS LS_COLOR_ALL_G

extern cpd_status_t cpd_status;
extern uint8_t ls_n; //nr of light sensor real in use
extern ls_t ls_list[LS_N];

//brightness related
extern int ls_disp_ws2812; //range: 0..255
extern int ls_disp_danger; //range: 0..999
extern float ls_cmax[LS_N];

void ls_init(void);
void ls_update(void);
color_t ls_cidx2rgb(ls_cidx_t cidx);
void ls_flash_detection(ls_t *ls, int yes);

#if WITH_PHOTO_DIODE == 1
int ls_config_icmp(int pattern, float icmp_mA);
#endif
int ls_config_cmax(int pattern, float cmax);

//bsp
void bsp_init(void);
void bsp_update(void);

void bsp_gram_set(int idx, const color_t *rgb);
void bsp_scan(void); //trig the barcode scanner
int bsp_select(int idx); //select color sensor, idx := 0..7

//for debug only
extern const char *ls_color_names;
extern const char *cpd_status_names[];

void ls_dump(void);
void ls_dump_cmax(void);

#endif /* __LS_H__ */
