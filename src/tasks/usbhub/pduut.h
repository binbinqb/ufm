/*
 *  pd system header file
 *  miaofng@2023-03-15 initial version
 */

#ifndef __PDUUT_H__
#define __PDUUT_H__

//note: seq must identify with bsp_mode()@pdsig_bsp.c
typedef enum {
	UUT_MODE_GDET,
	UUT_MODE_OFF,
	UUT_MODE_REV,
	UUT_MODE_IQZ,
	UUT_MODE_IDL,
	UUT_MODE_PMK,
	UUT_MODE_PMKC,
	UUT_MODE_JLR,
	UUT_MODE_PMK1,
	UUT_MODE_PMK2,
	UUT_MODE_PMK3,
	UUT_MODE_PMK2C,
	UUT_MODE_PMK3C,
	UUT_MODE_H21,
	UUT_MODE_H12,
	UUT_MODE_H13,
	UUT_MODE_H12C,
	UUT_MODE_H13C,
	UUT_MODE_CDP,
	UUT_MODE_VDP,

	UUT_NR_OF_MODES,
} uut_mode_t;

#define UUT_MODE_NAMES { \
	"gdet", "off" , "rev" , "iqz"  , "idl" , \
	"pmk" , "pmkc", "jlr" , \
	"pmk1", "pmk2", "pmk3", "pmk2c", "pmk3c", \
	"h21" , "h12" , "h13" , "h12c" , "h13c" , \
	"cdp" , "vdp" \
}

typedef enum {
	UUT_PMOD_OFF,
	UUT_PMOD_REV,
	UUT_PMOD_IQZ,
	UUT_PMOD_IDL,
	UUT_PMOD_RUN,

	UUT_NR_OF_PMODS,
} uut_power_mode_t;

#define UUT_PMOD_NAMES { \
	"off", "rev", "iqz", "idl", "run", \
}

#endif /* __PDUUT_H__ */
