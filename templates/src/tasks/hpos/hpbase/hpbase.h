/**
 *  \file hpbase.h
 *  \brief
 *  miaofng@2019/05/09 init version
 *
 */

#ifndef __HPBASE_H__
#define __HPBASE_H__

#include "shell/shell.h"
#include "../hpos.h"
#include "linux/list.h"

#define WITH_REPORT 1
#define hpbase_printf if(shell_is_muted(NULL)) printf

//nr of cards to serv at the same time
#define HPBASE_NCID 100 //must <= 255
#define HPBASE_NLOG HPOS_CID_MAX

enum {
	HPBASE_E_OK,
	HPBASE_E_CFG,
	HPBASE_E_VLOW,
};

typedef enum {
	/*led_r=y, led_g=y*/
	HPBASE_MODE_INIT,

	/*led_r=y, led_g=n*/
	HPBASE_MODE_ERR, //=stop state

	/*led_r=lost, led_g=flash*/
	HPBASE_MODE_WORK, //full power, with cnsl & mcu = 80Mhz(HSE), when ncids > 10

	/*led_r=lost, led_g=on when wake-up*/
	HPBASE_MODE_IDLE, //halt with 2.4g=y, mcu = 48MHz(MSI), when ncids <= 10
	HPBASE_MODE_STOP, //halt with 2.4g=n, mcu = 48Mhz(MSI), when ordered by hpsub
} hpbase_mode_t;

//for debug use
typedef struct {
	uint16_t cid;

	uint16_t y : 1; //some of debug function is on
	uint16_t cid_y : 1; //cid is effective

	//debug card
	uint16_t list_rpts : 1; //every time nrf recv card rpts
	uint16_t list_card : 1; //every time qos changed
	uint16_t list_stat : 1; //only when status change, such as active = 1/0

	//debug hp433 communication
	uint16_t list_echo : 1;

	//debug halt mode sleep time
	uint16_t list_halt : 1;
	uint16_t list_mode : 1;
	uint16_t list_send : 1;
	uint16_t list_stop : 1;
} hpbase_debug_t;

typedef struct {
	uint16_t bid; //base id, 1-65534
	uint16_t sid; //sub id, 1-65534

	/*2.4G & 433M*/
	uint16_t mhz; //2400+
	uint16_t kps;
	int8_t dbm; //0/-6/-12/-18
	int8_t dbm_433;
	uint16_t kps_433;

	/*algo cfg*/
	uint8_t threshold_come;
	uint8_t threshold_lost;
#define HPBASE_MAGIC_V12 0x12 //inc 1 when this struct is changed
#define HPBASE_MAGIC_V20 0x20
	uint8_t magic;

	union {
		struct {
			uint32_t idle_ms; //default = 30s, normal -> idle
			uint32_t stop_ms; //default = 30min, idle -> stop

			//used by stop mode
			uint16_t work_ms; //default = 200
			uint16_t halt_ms; //default = 1800
		} v12;
		struct {
			uint8_t work_cards_min;
			uint8_t boot_delay; //unit: S

			#if 0
			uint8_t wait; //default=50mS, max without resync
			uint8_t wait_work; //default 20mS, compensate for work mode
			uint8_t wait_halt; //default 80mS, compensate for halt mode
			#else
#define HPBASE_QOS_MIN_DEF 2
			uint8_t qos_min; //to avoid garbled card be reported
			uint8_t reserved[2]; //not used yet
			#endif

			uint8_t reboot_on_lost; //default=5min
			uint8_t reboot_on_ncid; //default=10min

			#define HPBASE_STOP_WORK_MS 150
			#define HPBASE_STOP_HALT_MS (2000-150)
			uint16_t stop_work_ms; //default = 150mS
			uint16_t stop_halt_ms;
			uint16_t vlow; //default=3100mV
		};
	};
} hpbase_config_t;

typedef struct hpbase_card_s {
	union {
		uint16_t cid;
		hpos_card_txmsg_t info; //card current status
	};

	//card history
	uint16_t history; //0.1s*16 = 1.6s
	uint16_t history_rssi;
	uint16_t history_A;
	uint16_t history_Q;
	uint16_t history_D;
	//uint8_t history_counter;
	uint8_t qos; //quality of signal, range: [0-16]
	uint8_t active : 1;
	uint8_t alarm_A :1;
	uint8_t alarm_Q :1;
	uint8_t alarm_D :1;
	uint8_t warned : 1; //warn_card

	time_t last_timer; //time @ last time history update
	time_t lost_timer; //timeout will lead to card move to free list
	time_t warn_timer; //0 => not in warn state
	//time_t tick_timer; //tick timer for card status report, include COME and RING

	//for fast search algo
	struct list_head list;
} hpbase_card_t;

extern hpbase_debug_t hpbase_debug;
extern hpbase_config_t hpbase_config;
extern hpbase_mode_t hpbase_mode;
extern uint8_t hpbase_lost; //1 indicates lost link with hpsub
extern uint8_t hpbase_stop; //requested by remote hpsub
extern uint8_t hpbase_vlow;
extern uint8_t hpbase_lost_tick_send; //433 not send

void hpbase_print_card(const hpbase_card_t *card);
void hpbase_print_card_with_cnds(const hpbase_card_t *card);
void hpbase_print_card_all(void);

int hpbase_is_warned(void);
void hpbase_warn_base(int mS);
void hpbase_mode_update(void);

extern uint8_t hpbase_cards_used;
extern uint8_t hpbase_cards_active;

void hpbase_warn_card(int cid);
int hpbase_cards_init(void);
hpbase_card_t* hpbase_card_search(uint16_t cid);
hpbase_card_t* hpbase_card_insert(uint16_t cid);
void hpbase_card_add(const hpos_card_txmsg_t *msg);

#endif
