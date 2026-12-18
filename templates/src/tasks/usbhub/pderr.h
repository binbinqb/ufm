/*
 *  common err definition for usb-hub-pd project
 *  miaofng@2023-03-06 initial version
 */

#ifndef __PDERR_H__
#define __PDERR_H__

typedef enum {
	PDERR_OK,
	PDERR_LOST,
	PDERR_ESTP,
	PDERR_EEDAT,
	PDERR_SLAVE, //@plc: any of slave card has error
	PDERR_AUX, //@plc: aux is lost
} pderr_t;

#endif /* __PDERR_H__ */
