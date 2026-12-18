/*
*	miaofng@2010/00/00 initial version
*	miaofng@2022/09/15 common api for eeprom device like at24c..
*/
#ifndef __EEPROM_H_
#define __EEPROM_H_

#include "ulp/i2c.h"

/* default with:
__weak const i2c_bus_t *eeprom_i2c = &i2c1;
__weak eeprom_chip_t eeprom_chip = EEPROM_CHIP_AT24C02;
__weak uint8_t eeprom_addr = 0x00; //chip addr pin input
*/

typedef enum {
	EEPROM_CHIP_AT24C02,
} eeprom_chip_t;

extern const i2c_bus_t *eeprom_i2c;
extern eeprom_chip_t eeprom_chip;
extern uint8_t eeprom_addr;

int eeprom_write(int addr, const void *buf, int bytes);
int eeprom_read(int addr, void *buf, int bytes);

//obsolete
#if 0
int __eeprom_wait_for_last_operation(void);
void __eeprom_program_byte(unsigned char __near * dst, unsigned char v);
void __eeprom_program_long(unsigned char __near * dst, unsigned long v);
#endif

#endif /*__EEPROM_H_*/
