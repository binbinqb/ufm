/*
*	miaofng@2019 initial version
*   note:
*   1, nrf pinmap are handled by itsself
*/
#ifndef __HPCARD_NFC_H_
#define __HPCARD_NFC_H_

#include "ulp/sys.h"

void nfc_init(void);
void nfc_halt(void);
void nfc_usr_rd(uint16_t addr, void *data, int bytes);
void nfc_usr_wr(uint16_t addr, const void *data, int bytes);
void nfc_sys_rd(uint16_t addr, void *data, int bytes);
void nfc_sys_wr(uint16_t addr, const void *data, int bytes);

#endif /*__HPCARD_NFC_H_*/

