/**
 *  \file hpsub.h
 *  \brief
 *  miaofng@2020/10/04 init version
 *
 */

#ifndef __HPSUB_H__
#define __HPSUB_H__

#include "shell/shell.h"
#include "../hpos.h"
#include "linux/list.h"
#include "common/circbuf.h"

typedef struct {
	uint16_t sid;
	uint16_t kbps;
	int8_t pdbm;
	uint8_t txch; //range: 0-63, 433 public broadcast channel
	uint32_t rasp; //for rasp use
	uint8_t reserved[3];

#define HPSUB_CONFIG_MAGIC 0x21 //inc 1 when this struct is changed
	uint8_t magic;
} hpsub_config_t;

typedef struct {
	uint16_t bid;
	uint16_t cid;
	uint16_t y;
	uint16_t bid_y : 1;
	uint16_t cid_y : 1;

	uint16_t list_base : 1; //list base info
	uint16_t list_card : 1;
	uint16_t list_stat : 1;
	uint16_t list_echo : 1;
} hpsub_debug_t;

typedef struct hpsub_base_s {
	union {
		struct {
			uint16_t bid : 10;
		};
		hp433_rpt_t info;
	};

	//info
	uint32_t version; //base soft version

	//base management
	struct list_head list;
	time_t timer_lost; //0->lost
	time_t timer_warn; //0->no warn
	time_t timer_tick; //timer to expect base report

	//card management
	circbuf_t cardq;

	//433 downstream command header
	//hp433_cmd_t cmd;
} hpsub_base_t;

extern hpsub_base_t hpsub_bases[];
extern hpsub_debug_t hpsub_debug;
extern uint8_t hpsub_stop;
void hpsub_bases_init(void);
int hpsub_warn_base(uint16_t bid);

typedef hp433_rpt_card_t hpsub_card_t;
void hpsub_print_card(const hpsub_card_t *card, uint16_t bid);
void hpsub_print_base(const hpsub_base_t *base);

//pls always do value copy
hpsub_base_t *hpsub_add_base(const hp433_rpt_t *info);
int hpsub_add_card(hpsub_base_t *base, const hp433_rpt_card_t *card);
hpsub_base_t* hpsub_base_search(uint16_t bid);

#if CONFIG_HPRPT_TDMA == 1
int hpsub_get_base(hp433_cmd_base_t *base_list); //to be used by hp433
#endif

//for cmd i/f
hpsub_base_t *hpsub_bases_search_not_empty(void);
int hpsub_pop_card(hpsub_base_t *base, hp433_rpt_card_t *card);

//warn card process
void hpsub_warn_card_empty_all(void);
int hpsub_warn_card(uint16_t cid);

extern hpsub_config_t hpsub_config;
//extern void hpsub_on_base_change(hpsub_base_t *base_list, int nitems);

#endif
