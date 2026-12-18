/*
 *  hvtplc header file
 *  miaofng@2022-09-29 initial version
 */

#ifndef __PDPLC_H__
#define __PDPLC_H__

#include "pdcan.h"
#include "pderr.h"
#include "pduut.h"
#include "pdiox.h"

#include "ulp/can.h"
#include "ulp/pwm.h"
#include "ulp/adc.h"

#if CONFIG_LIB_LWIP == 1
#include "ulp/net.h"
#endif

#define TCP_PORT_SIG    (NET_PORT_ISPNET_UART + 1)
#define CAN_RPT_TIMEOUT_MS (CAN_PING_MS * 3)

typedef struct {
	uint32_t new_frame_can : 1; //for shell promot '$' display
	uint32_t jig_is_ready  : 1;

	uint32_t test_end      : 1;
	uint32_t test_ng       : 1;

	uint32_t cards;
	unsigned pcnt; //probe press counter
	unsigned ccnt; //cable press counter
	unsigned sn;
} plc_status_t;

//pdiox
typedef struct {
	uint8_t iox[4]; //byte [0, 1]=in, [2, 3]=out
	uint8_t aux[2]; //byte [0]=in, [1]=out
	uint8_t vgpo; //set only, will not in udp report
} pdiox_imag_t;

int pdiox_on_set(int idx, int yes); //idx := 0-47
int pdiox_on_rpt_aux(const can_msg_t *msg);
int pdiox_on_rpt_iox(const can_msg_t *msg);

//bsp
extern const can_bus_t *bsp_can;
extern const adc_t *bsp_adc;
extern int bsp_ridx;
extern float bsp_vbat_vset;
extern int bsp_vbat_duty; //range: 0-1000

void bsp_init(void);
void bsp_update(void);
int bsp_can_send(const can_msg_t *msg);

//return slot 1-16 or 0 in case not identified
int bsp_get_slot(void);

#define BSP_BAT_VMAX (2.5*100/(470+100)/220*10e3 + 0.7) //unit: V
#define BSP_ELD_IMAX (2.5/50/5e-3) //unit: A
#define BSP_ELD_VMIN (1.0) //unit: V
#define BSP_ELD_VMAX (2.5*11)
#define BSP_ELD_TMAX (30000) //unit: mS

//idx := 0/1/2
int bsp_load_set_curr(int idx, float i);
int bsp_load_set_input(const char *mode);

int bsp_vbat_set_volt(float v);
int bsp_vbat_set_curr(float i);
int bsp_vbat_set_mode(uut_power_mode_t mode);
int bsp_vll_set_volt(float v);
float bsp_vll_get_volt(void);

//pwr
void pwr_init(void);
void pwr_update(void);
void turn_off_all(void);
int power_set_mode(uut_power_mode_t pmod);
int eload_set_input(const char *mode);

void plc_can_request(int req, ...);

#endif /* __PDPLC_H__ */
