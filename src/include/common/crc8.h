/*
 * 	miaofng@2022-03-09 initial version
 *
 */
#ifndef __CRC8_H__
#define __CRC8_H__

#include <stdint.h>
#include <stddef.h>

uint8_t crc8_accumulate(uint8_t crc, const void *data, size_t data_len);
#define crc8(data, n) crc8_accumulate(0, data, n)
#define crc8_u32(x) crc8_accumulate(0, &(x), 4)
#define crc8_u16(x) crc8_accumulate(0, &(x), 2)

#endif /*__CRC8_H__*/
