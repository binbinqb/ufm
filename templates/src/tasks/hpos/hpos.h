/**
 *  \file hpos.h
 *  \brief
 *  miaofng@2018/06/06 init version
 *  miaofng@2019/05/09
 *
 */

#ifndef __HPOS_H__
#define __HPOS_H__

#define CONFIG_HPRPT_RAND 1 //each base send rpt randomly then wait for hpsub echo
#define CONFIG_HPRPT_TDMA 0 //each base should sync to hpsub, and rpt in its self time slot

/* 2.4GHZ
*/
#define HPOS_24G_ALEN 3
#define HPOS_24G_ADDR 0xA12345
#define HPOS_24G_FREQ 2420       //unit: MHz
#define HPOS_24G_KBPS 2000       //unit: KBAUD 250/1000/2000
#define HPOS_24G_PDBM 0          //-12/-6/-4/0/1/3/4/7dbm

//for freq hop usage
#define HPOS_HOP_CH0 40 //0-127
#define HPOS_HOP_CH1 60
#define HPOS_HOP_CH2 80
#define HPOS_HOP_CH3 100

/* 433MHZ
band: 433.05-----434.79
note: msb@A7139 = 0x54!!!
*/
#define HPOS_433_ALEN 4

#if CONFIG_HPRPT_TDMA == 1
#define HPOS_433_ACMD(sid) (((0x5000|0x123) << 16) | (0x5000|0x456))
#define HPOS_433_ARPT(sid) (((0xA000|sid) << 16) | (0xA000|sid))
#endif

#if CONFIG_HPRPT_RAND == 1
#define HPOS_433_ACMD(bid) (((0x5000|bid) << 16) | (0x5000|bid))
#define HPOS_433_ARPT(sid) (((0xA000|sid) << 16) | (0xA000|sid))
#endif

#define HPOS_433_FREQ(ch)  (420.00 + (ch & 0x3F) * 0.500) //unit: MHz, 420~452MHz
#define HPOS_433_KBPS 100  //unit: Kbps
#define HPOS_433_PDBM 20   //unit: dbm
#define HPOS_433_CH_BROADCAST_DEF 0
#define HPOS_WARN_MS 10000  //warn_ALL/BASE duration, unit: mS

#define SID2SSID(x) hpos_sid_transform(x)
#define SSID2SID(x) hpos_sid_transform(x)
static inline int hpos_sid_transform(int x) {
	/*exchange bit0..2 with bit3..5
	then:
	SSID#00 -> SID#00
	SSID#01 -> SID#08 //delta_freq = 8*0.15625MHz = 1.25MHz
	SSID#02 -> SID#16
	SSID#03 -> SID#24
	*/
	int h =  x & (~0x3f);
	int m = (x & 0x38) >> 3;
	int l = (x & 0x07);
	return h | (l << 3) | m;
}

//hpsub defaults
#define HPSUB_TMS 1000     //broadcast hpsub self status
#define HPSUB_WMS HPOS_WARN_MS
#define HPSUB_BELL 30000   //bell duration, unit: mS
#define HPSUB_NBASE 4      //max nr of bases per sub
#define HPSUB_LOST 5000    //host lost timeout
#define HPSUB_BASE_LOST 5000 //remove the base from lost list

//hpbase defaults
#define HPBASE_WMS 3000
#define HPBASE_TICK 1000   //base I'm alive duration, unit: mS
#define HPBASE_LOST 3000   //base lost sub timeout, unit: mS

//hpcard defaults
#define HPCARD_TMS 100  //duration to report card status
#define HPCARD_QMS 1000 //duration to query base station info
#define HPCARD_WMS HPOS_WARN_MS

//CID range (MIN, MAX)
#define HPOS_CID_MIN 0
#define HPOS_CID_MAX (8192)
#define HPOS_CID_MSK (HPOS_CID_MAX - 1)
#define HPOS_CID_IS_VALID(cid) ((cid > HPOS_CID_MIN) && (cid < HPOS_CID_MAX))

//CID range (MIN, MAX)
#define HPOS_BID_MIN 0
#define HPOS_BID_MAX (1024)
#define HPOS_BID_MSK (HPOS_BID_MAX - 1)
#define HPOS_BID_IS_VALID(bid) ((bid > HPOS_BID_MIN) && (bid < HPOS_BID_MAX))

//SID range (MIN, MAX)
#define HPOS_SID_MIN 0
#define HPOS_SID_MAX (1024)
#define HPOS_SID_MSK (HPOS_SID_MAX - 1)
#define HPOS_SID_IS_VALID(sid) ((sid > HPOS_SID_MIN) && (sid < HPOS_SID_MAX))

//Base Station <> Card
typedef union {
	struct {
		uint16_t cid; //target card to rx current msg
		int8_t dbm : 8; //prefered card tx power, range: -128~127dbm
		//uint8_t motionless_y : 1; //base station knows card in motionless state
		//uint8_t alarm_y : 1; //base station knows card in alarm state
		uint8_t warn_card : 1; //<lsb>
		uint8_t warn_base : 1;
		uint8_t warn_all : 1;
		uint8_t : 4;
		uint8_t txmsg : 1; //<msb>
	};
	uint32_t word;
} hpos_card_rxmsg_t;

typedef union {
	struct {
		uint16_t cid;
		uint8_t vbat; //0..255, unit: *100mV

		uint8_t query : 1; //<lsb>
		uint8_t motionless : 1; //card in motionless state
		uint8_t alarm : 1; //card in alarm state
		uint8_t warn_y : 1; //card in warning state
		uint8_t freefall : 1; //press alarm key to exit
		uint8_t rssi: 1;
		uint8_t : 1;
		uint8_t txmsg : 1; //<msb> to avoid card conflict of the same id
	};
	uint32_t word;
} hpos_card_txmsg_t;

//hpbase <> hpsub
//little endian, lsb first, identify with hpos_card_txmsg_t!!!
typedef union {
	struct {
		uint16_t cid  : 13; //range: 1..8191
		uint16_t qosl : 3;

		uint16_t vbat : 6; //0..63, unit: *100mV
		uint16_t qosh : 2;

		uint8_t _alarm: 1; //<lsb> =!alarm
		uint8_t motionless : 1; //alarm - motionless
		uint8_t alarm : 1; //alarm - user
		uint8_t : 1;
		uint8_t freefall : 1; //alarm - free fall
		uint8_t rssi : 1;
		uint8_t : 1;
		uint8_t _freefall: 1; //<msb> =!freefall
	};
	uint32_t word;
} hp433_rpt_card_t;

typedef struct {
	uint32_t version;
} hp433_rpt_info_t;

#if CONFIG_HPRPT_TDMA == 1
//used by base to report status to hpsub
typedef union {
	struct {
		uint16_t bid  : 10;
		uint16_t vbat : 6; //0..63, unit: *100mV, base voltage

		uint16_t used : 8; //nr of cards inside base
		uint16_t ncid : 4; //range: 0-15, nr of cards following
		uint16_t warn : 1;
		uint16_t stop : 1;
	};
	uint32_t word;
} hp433_rpt_t;

//broadcast to base-stations cmd1@4bytes + cmd2@4bytes + [bid_list[4]@8bytes] + ncids*cid_list
typedef union { //4bytes
	struct {
		uint16_t sid  : 10;
		uint16_t nbid : 3; //nr of base
		uint16_t : 3;

		uint16_t rxch : 8; //current monitor ch
		uint16_t seqn : 3; //seq nr 0-7
		uint16_t stop : 1; //hpsub in lost state or no card in whole hpos system
		uint16_t ncid : 3; //nr of cid to be warned
	};
	uint32_t word;
} hp433_cmd_t;

typedef struct {
	uint16_t bid : 10;
	uint16_t warn : 1;
} hp433_cmd_base_t;
#endif

#if CONFIG_HPRPT_RAND == 1
//used by base to report status to hpsub
typedef union {
	struct {
		uint16_t bid  : 10;
		uint16_t vbat : 6; //0..63, unit: *100mV, base voltage

		uint16_t used : 8; //nr of cards inside base
		uint16_t ncid : 4; //range: 0-15, nr of cards following
		uint16_t warn : 1;
		uint16_t stop : 1;
		uint16_t head : 1; //this is 1st report of current tick(flag to recv warn cards from hpsub)
	};

	uint32_t word;
} hp433_rpt_t;

typedef union { //1bytes
	struct {
		uint8_t stop : 1; //hpsub in lost state or not any card in whole hpos system
		uint8_t warn : 1; //warn base
		uint8_t : 2;
		uint8_t ncid : 4; //nr of cid to be warned
	};
	uint16_t word;
} hp433_cmd_t;

//used by warn card list during 433 communication
typedef union {
	struct {
		uint16_t cid : 13;
		uint16_t crc : 3;
	};
	uint16_t word;
} hp433_cmd_card_t;
#endif
#endif