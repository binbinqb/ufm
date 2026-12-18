/*
 *  hvtplc header file
 *  miaofng@2022-09-29 initial version
 */

#ifndef __PDSIG_H__
#define __PDSIG_H__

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

/*RPT = UDP_2000*/
#define UDP_PORT_RPT    NET_PORT_ISPNET_UART
#define TCP_PORT_SIG    (NET_PORT_ISPNET_UART + 1)
#define CAN_RPT_TIMEOUT_MS (CAN_PING_MS * 3)
#define HUBX_RST_MS  2

#define DEBUG_CMD_FORWARD  0

//pdiox
int iox_set_gpio(int idx, int yes);
int iox_get_gpio(int idx);
int iox_get_gpio_all(void);

#define IOX_RETRY_MS 5000
extern iox_eedat_t iox_eedat;
int iox_eedat_save(void);
int iox_eedat_inc_push_count(void);
int iox_eedat_rst_pcnt(void);
int iox_eedat_rst_ccnt(void);

void iox_init(void);
void iox_update(void);

//bsp
extern const can_bus_t *bsp_can;
extern const adc_t *bsp_adc;

void bsp_init_can(void);
void bsp_init(void);
void bsp_update(void);
void bsp_mode(uut_mode_t mode);

//uut
void uut_init(void);
void uut_update(void);

//sig
typedef struct {
	uint32_t new_frame_can : 1; //for shell promot '$' display
	uint32_t lost  : 1;
	uint32_t iox_is_spi : 1;

	/* indicates eedat is valid and iox card is detected
	and works well. it is effective only when iox_is_spi,
	else alway = 0*/
	uint32_t iox_is_rdy : 1;

	/*takes effect during 'mode' command*/
	uint32_t uut_has_buck : 1;
	uint32_t uut_has_vlly : 1;

	/*only for debug purpose*/
	uint32_t as_ping_host : 1; /*broadcast 'ping' to every can slave*/

	unsigned pcnt; //probe press counter
	unsigned ccnt; //cable press counter
} sig_status_t;

extern sig_status_t sig_status;
int sig_can_request(int req, ...);
int sig_on_eedat_change(void);

//dmm
typedef enum {
	DMM_CH_NONE,

	DMM_CH_USB1,
	DMM_CH_USB2,
	DMM_CH_USB3,
	DMM_CH_USB3C,
	DMM_CH_USB2C,
	DMM_CH_BATP,
	DMM_CH_LLP,
	DMM_CH_H2V5,

	DMM_CH_CDP1,
	DMM_CH_CDP2,
	DMM_CH_CDP3,
	DMM_CH_CDP2C,
	DMM_CH_CDP3C,
	DMM_CH_2V5,
	DMM_CH_DP2C,
	DMM_CH_DP3C,

	DMM_CH_GUP1,
	DMM_CH_GUP2,
	DMM_CH_GUSB1,
	DMM_CH_GUSB2,
	DMM_CH_GUSB3,
	DMM_CH_GUSB2C,
	DMM_CH_GUSB3C,
	DMM_CH_GND,

	DMM_CH_AUXL,
	DMM_CH_AUXR,
	DMM_CH_G10K,
	DMM_CH_AUXD,
	DMM_CH_G1K,
	DMM_CH_SPKG,
	DMM_CH_SPKR,
	DMM_CH_SPKL,

	DMM_NR_OF_CH,
} dmm_ch_t;

#define DMM_CH_NAMES { \
	"NONE", \
	"USB1", "USB2", "USB3", "USB3C", "USB2C", "BAT+", "LL+", "H2V5", \
	"CDP1", "CDP2", "CDP3", "CDP2C", "CDP3C", "2V5", "DP2C", "DP3C", \
	"GUP1", "GUP2", "GUSB1", "GUSB2", "GUSB3", "GUSB2C", "GUSB3C", "GND", \
	"AUXL", "AUXR", "10K" , "AUXD" , "1K", "SPKG", "SPKR", "SPKL", \
}

#endif /* __PDSIG_H__ */
