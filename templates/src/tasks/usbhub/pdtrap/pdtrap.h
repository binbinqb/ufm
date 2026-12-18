/* usb power delivery port management
 * miaofng@2022-12-10 init version
 */

#ifndef __PDTRAP_H__
#define __PDTRAP_H__

#include "ulp/sys.h"
#include "ulp/adc.h"
#include "ulp/dac.h"
#include "ulp/ucpd.h"
#include "../pderr.h"
#include "../pdcan.h"
#include "ulp/can.h"

#define WITH_CAN 1
#define WITH_LCD 1

#define TRAP_QC_TMAX 2000 //unit: mS
#define TRAP_QC_PULW 2    //unit: mS
#define TRAP_QC_PULT 5   //unit: mS
#define TRAP_QC_STEP 0.2  //unit: V

typedef enum {
	TRAP_MODE_OFF, //power-on default mode
	TRAP_MODE_USB, //normal usb passthrough mode
	TRAP_MODE_PD1, //pd tx/rx through cc1
	TRAP_MODE_PD2, //pd tx/rx through cc2
	TRAP_MODE_CDP, //D+=0V6(+/-0V1), check D-
	TRAP_MODE_DCP, //D-=0V6(+/-0V1), check D+
	TRAP_MODE_QC2,
	TRAP_MODE_QC3,
	TRAP_MODE_INVALID,
} trap_mode_t;

#define trap_mode_names { \
	"OFF", "USB", "PD1", "PD2", \
	"CDP", "DCP", "QC2", "QC3" \
}

int bsp_set_mode(trap_mode_t mode);

#if CONFIG_BOARD_ERP == 3795
/*
vset_max = 3.3v*(100)/(100+330) = 0.767v
iset_max = 0.767v/0.1R = 7.67A
*/
#define BSP_SCP_IMAX (3.3*100/(100+330)/0.1)
#else
/*
vset_max = 2.5v
iset_max = 2.5v/50(g@INA199A1)/5mR = 10A
*/
#define BSP_SCP_IMAX (2.5/50/5e-3)

#define BSP_VCONN_IMAX (2.5/2/4.7) //0.265A
#endif

#define BSP_SCP_TMAX 500 //unit: mS
#define BSP_VCONN_TMAX 3000 //unit: mS

extern const dac_t *bsp_dac;
extern const adc_t *bsp_adc;
extern const ucpd_bus_t *bsp_ucpd;

#define TRAP_INDEX_IS_VALID(index) \
	((index >= 1) && (index <= 6))

//glvars for debug purpose
extern float bsp_scp_iset; //unit: A
extern float bsp_scp_vtst; //unit: V(uut_vdd when scp test over)
extern int bsp_scp_time; //unit: mS, 0->will not auto shut-down
extern int bsp_scp_duty; //range: 0-100

int bsp_scp_set_curr(float i);
int bsp_scp_set_time(int ms);

#if CONFIG_BOARD_ERP != 3795
extern float bsp_vconn_iset;
extern float bsp_vconn_itst;
extern float bsp_vconn_vtst;
extern int bsp_vconn_time; //unit: mS
extern int bsp_vconn_duty; //range: 0-1000

float bsp_vconn_read(void);
int bsp_vconn_set_curr(float i);
int bsp_vconn_set_time(int ms);
#endif

void bsp_init(void);
void bsp_update(void);

//ext-can
extern int can_idx; //trap index(range: 1-6)
//#define PING_TIMEOUT_MS (CAN_PING_MS * 3)
extern const can_bus_t *bsp_can;
void trap_can_init(void);
void trap_can_update(void);

#endif
