/*
 *  bcmplc header file
 *  miaofng@2022-09-05 initial version
 */

#ifndef __PDIOX_H__
#define __PDIOX_H__

#include "pdcan.h"
#define ULN2803_PROTECT_MS    100

#define IOX_CH_START    BSP_GPI_X00
#define IOX_CH_END      BSP_GPO_Y17
#define AUX_CH_START    BSP_GPI_X20
#define AUX_CH_END      BSP_GPO_Y27

#define CH_IS_IOX(ch) ((ch >= IOX_CH_START) && (ch <= IOX_CH_END))
#define CH_IS_AUX(ch) ((ch >= AUX_CH_START) && (ch <= AUX_CH_END))

typedef union {
	#define IOX_MAGIC 0x3ABC
	#define EEDAT_IS_VALID(eedat) (eedat.magic ==  IOX_MAGIC)

	struct {
		unsigned pushed; //pushed counter
		unsigned model : 8; //fixture model type

		//to identify eeprom correct
		unsigned magic : 16;
		unsigned : 8;

		unsigned pushed_backup; //pushed counter before reset
		unsigned sn; //0=unset
	} fdplc;

	struct {
		unsigned pcnt; //probe counter
		unsigned model : 8; //fixture model type

		//to identify eeprom correct
		unsigned magic : 16;
		unsigned with_can : 1;
		unsigned with_name : 1;
		unsigned : 6;

		unsigned ccnt; //cable counter
		uint16_t sn; //0=unset
		char name[10];
	};
} iox_eedat_t;

enum {
	/*0-7*/
	BSP_GPI_X00,
	BSP_GPI_X01,
	BSP_GPI_X02,
	BSP_GPI_X03,
	BSP_GPI_X04,
	BSP_GPI_X05,
	BSP_GPI_X06,
	BSP_GPI_X07,

	/*8-15*/
	BSP_GPI_X10,
	BSP_GPI_X11,
	BSP_GPI_X12,
	BSP_GPI_X13,
	BSP_GPI_X14,
	BSP_GPI_X15,
	BSP_GPI_X16,
	BSP_GPI_X17,

	/*16-23*/
	BSP_GPO_Y00,
	BSP_GPO_Y01,
	BSP_GPO_Y02,
	BSP_GPO_Y03,
	BSP_GPO_Y04,
	BSP_GPO_Y05,
	BSP_GPO_Y06,
	BSP_GPO_Y07,

	/*24-31*/
	BSP_GPO_Y10,
	BSP_GPO_Y11,
	BSP_GPO_Y12,
	BSP_GPO_Y13,
	BSP_GPO_Y14,
	BSP_GPO_Y15,
	BSP_GPO_Y16,
	BSP_GPO_Y17,

	/*32-39 located in aux mcu*/
	BSP_GPI_X20,
	BSP_GPI_X21,
	BSP_GPI_X22,
	BSP_GPI_X23,
	BSP_GPI_X24, //hw not exist
	BSP_GPI_X25, //hw not exist
	BSP_GPI_X26, //hw not exist
	BSP_GPI_X27, //hw not exist

	/*40-47 located in aux mcu*/
	BSP_GPO_Y20,
	BSP_GPO_Y21,
	BSP_GPO_Y22,
	BSP_GPO_Y23,
	BSP_GPO_Y24,
	BSP_GPO_Y25,
	BSP_GPO_Y26,
	BSP_GPO_Y27,

	/*48-51 virtual gpio*/
	BSP_GPO_Y30,
	BSP_GPO_Y31,
	BSP_GPO_Y32,
	BSP_GPO_Y33,

	IOX_GPIO_NR,

	//fixed io functio binding for usb hub project
	BSP_GPO_CF     = BSP_GPO_Y02,
	BSP_GPO_RL     = BSP_GPO_Y10,
	BSP_GPO_GL     = BSP_GPO_Y11,
	BSP_GPO_YL     = BSP_GPO_Y12,

	BSP_GPI_SMp    = BSP_GPI_X20,
	BSP_GPI_SMn    = BSP_GPI_X21,
	BSP_GPI_SBN    = BSP_GPI_X22,
	BSP_GPI_EMG    = BSP_GPI_X23,

	BSP_GPO_CMp    = BSP_GPO_Y22,
	BSP_GPO_CMn    = BSP_GPO_Y23,
	BSP_GPO_EXT_LR = BSP_GPO_Y24,
	BSP_GPO_EXT_LG = BSP_GPO_Y25,
	BSP_GPO_EXT_LY = BSP_GPO_Y26,

	BSP_GPO_PCLR   = BSP_GPO_Y30,
	BSP_GPO_CCLR   = BSP_GPO_Y31,
	BSP_GPO_FCNG   = BSP_GPO_Y32,
	BSP_GPO_FCOK   = BSP_GPO_Y33,
};

//#if CONFIG_TASK_PDIOX == 1
#include "pdcan.h"
#include "ulp/can.h"

extern const can_bus_t *bsp_can;
extern int iox_report_status(void);

int bsp_set_gpio(int idx, int yes);
int bsp_get_gpio(int idx);
int bsp_get_gpio_all(void);
int bsp_init_can(void);

void bsp_init(void);
void bsp_update(void);
//#endif

#endif /* __PDIOX_H__ */
