/*
 *  plcplc header file
 *  miaofng@2022-09-05 initial version
 */

#ifndef __PLC_H__
#define __PLC_H__

#include "../hvt.h"
#include "ulp/can.h"

typedef enum {
	PLC_STATE_INVALID,

	//work & error state
	PLC_STATE_INIT,        //all on(white, for led check purpose)
	PLC_STATE_WORK,
	PLC_STATE_WARN,        //wdt timeout
	PLC_STATE_LOST,        //rf, hardware fault(like rx ping timeout)
	PLC_STATE_ESTP,        //rf

	//test state
	PLC_STATE_FAIL,        //ry
	PLC_STATE_PASS,        //gy
	PLC_STATE_BUSY,        //yf
} plc_state_t;

#define PLC_STATE_NAMES {\
	"INVALID", \
	"INIT", "WORK", "WARN", "LOST", "ESTP", \
	"FAIL", "PASS", "BUSY" \
}

#define LED_BP_CH_WORK LED_BP_CH0
#define LED_BP_CH_TEST LED_BP_CH0

typedef struct {
	int booting     : 1;
	int test_end    : 1;
	int test_ng     : 1;
	int estop       : 1;   //estop button is pressed, highest priority
	int lost_ping   : 1;   //can_id_ping not recv
	int wdt_timeout : 1;

	int beep_ch0    : 1; //beeper virtual ch0 statue
	int beep_ch1    : 1; //..
	int beep_status : 1; //ch0|ch1
} plc_status_t;

typedef struct {
	uint32_t used_as_jig : 1;   //HVT_IDX_PLC/JIG
	uint32_t emg_invert  : 1;   //emg+lc polar inverted
} plc_config_t;

//core
extern char plc_name[];
extern plc_status_t plc_status;
extern plc_config_t plc_config;

//stm
extern uint32_t plc_sql_id;
extern plc_state_t plc_state_work; //readonly
extern plc_state_t plc_state_test; //readonly
extern const char *const plc_state_names[];
void plc_stm_init(void);
void plc_stm_update(void);

//can
int plc_can_report_status(void);
int plc_can_report_name(void);

void plc_can_init(void);
void plc_can_update(void);

enum {
	/*0-7*/
	BSP_GPO_Y00,
	BSP_GPO_Y01,
	BSP_GPO_Y02,
	BSP_GPO_Y03,
	BSP_GPO_Y04,
	BSP_GPO_Y05,
	BSP_GPO_Y06,
	BSP_GPO_Y07,

	/*8-15*/
	BSP_GPO_Y10,
	BSP_GPO_Y11,
	BSP_GPO_Y12,
	BSP_GPO_Y13,
	BSP_GPO_Y14,
	BSP_GPO_Y15,
	BSP_GPO_Y16,
	BSP_GPO_Y17,

	/*16-23*/
	BSP_GPI_X00,
	BSP_GPI_X01,
	BSP_GPI_X02,
	BSP_GPI_X03,
	BSP_GPI_X04,
	BSP_GPI_X05,
	BSP_GPI_X06,
	BSP_GPI_X07,

	/*24-31*/
	BSP_GPI_X10,
	BSP_GPI_X11,
	BSP_GPI_X12,
	BSP_GPI_X13,
	BSP_GPI_X14,
	BSP_GPI_X15,
	BSP_GPI_X16,
	BSP_GPI_X17,

	/*virtual gpio*/
	PCNT_CLR,
	FORCE_NG,

	/*Y00-07*/
	BSP_GPO_CP  = BSP_GPO_Y00,
	BSP_GPO_LCy = BSP_GPO_Y07,

	/*Y10-17*/
	BSP_GPO_RL  = BSP_GPO_Y10,
	BSP_GPO_GL,
	BSP_GPO_YL,
	BSP_GPO_RBL,
	BSP_GPO_TRL,
	BSP_GPO_TGL,
	BSP_GPO_TYL,
	BSP_GPO_TBP,

	/*X00-07*/
	BSP_GPI_UE  = BSP_GPI_X00,
	BSP_GPI_EMG,

	/*X10-17*/
	BSP_GPI_LC  = BSP_GPI_X14, //light curtain
	BSP_GPI_RB,
	BSP_GPI_SBL,
	BSP_GPI_SBR,
};

#define WITH_EEPROM 1
#define BSP_EEDAT_MAGIC 0xA0
#define BSP_EEDAT_ADDR  0x00

//for speed purpose, do not exceed ee page size(8bytes)
typedef struct {
	uint32_t signature : 8;
	uint32_t pressed : 24;
} bsp_eedat_t;

//bsp
extern const can_bus_t *bsp_can;
extern bsp_eedat_t bsp_eedat;

int bsp_gpio_get_all(void);
int bsp_gpio_get(int idx);
int bsp_gpio_set(int idx, int yes);

void bsp_init(void);
void bsp_update(void);

#endif /* __PLC_H__ */
