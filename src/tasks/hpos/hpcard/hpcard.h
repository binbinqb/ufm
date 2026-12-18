/**
 *  \file hpcard.h
 *  \brief
 *  miaofng@ulicar-2018-06-06 init version
 *  M24LR04E = 4SECTOR * 32BLOCK/SECTOR * 4BYTES/SECTOR(512BYTES in total)
 */

#ifndef __HPCARD_H__
#define __HPCARD_H__

#include "../hpos.h"

/*in case KEY_DEBUG, cksum must also == KEY_DEBUG*/
#define NFC_KEY_EMPT 0xFF //empty card
#define NFC_KEY_VDBG 0xDB //only for debug purpose(ignore CKSUM)
#define NFC_KEY_V1P1 0x11

#define NFC_ADDR_CONFIG ( 0 << 2)  //= sector 0
#define NFC_ADDR_STATUS (32 << 2)  //= sector 1

#define NFC_OPT_MEMS (1 << 0)
#define NFC_OPT_FHOP (1 << 1)
#define NFC_OPT_IWDG (1 << 2)
#define NFC_OPT_ARST (1 << 3) //reset after alarm
#define NFC_OPT_EPWR (1 << 4) //enhance nrf power during urgent situation

//@block 00-xx, wrote by card reader during card register
typedef struct {
	//@block 00
	uint8_t  key; //=0x11
	uint8_t  cksum; //checksum(sum of all bytes should == 0)
	uint16_t option; //default = 0x01(OPT_MEMS)

	//@block 01
	uint16_t cid; //card id, 1-8191(0000=unregistered, FFFF=empty card)
	int16_t  dbm; //= -4(-12~+7)

	//@block 02
	uint16_t mhz; //= 2420, only used when key = 0x10
	uint16_t kps; //= 2000(or 1000 or 250)

	//@block 03
	uint16_t tms; //card status report period, unit: mS(default=100)
	uint16_t qms; //duration to query base station info, unit: mS(default=1000)

	//@block 04
	uint16_t vbat_samp_s; //vbat measure interval(default = 10*60s)
	uint8_t vbat_min; //=32 unit: *100mV, for low voltage protection
	uint8_t vbat_max; //=42 unit: *100mV, not used

	//@block 05
	uint16_t alarm_ms; //alarm key press time limit(default = 3000mS)
	uint16_t warn_ms; //motor work time(default = 10000mS)

	//@block 06
	uint16_t motionless_s; //default = 180
	uint16_t baselost_s; //default = 180, base is lost

	//@block 07
	uint8_t ch_list[4]; //={40, 60, 80, 100} (40->2440MHZ)

	//@block 08
	uint16_t move_min_mG; //default = 200
	uint16_t move_min_mS; //default = 0

	//@block 09
	uint16_t fall_max_mG; //default = 372
	uint16_t fall_min_mS; //default = 450mS@0.992m(resolution = 10mS)
} hpcard_config_t;

//@block 32, wrote by card
typedef struct {
	uint8_t key; //=0x11
	uint8_t cksum; //checksum(sum of all bytes should == 0)
	uint8_t vbat; //battery voltage, unit: *100mV(should > 32*100mV)
	uint8_t ecode; //should =0
} hpcard_status_t;

enum {
	E_OK,
	E_CFG_CKSUM = (1 << 0),
	E_CFG_KEY = (1 << 1),
	E_CFG_CID = (1 << 2),
};

extern hpcard_config_t hpcard_config;
extern hpcard_status_t hpcard_status;

#define debug_printf 1?0:printf
#define hpcard_vbat_is_low() (hpcard_status.vbat <= hpcard_config.vbat_min)
#define hpcard_vbat_is_out() (hpcard_status.vbat <= 32)

#endif
