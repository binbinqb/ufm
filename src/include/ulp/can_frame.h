/**
 * @file    can_frame.h
 * @brief   Classic CAN frame with a pure identifier and explicit format bits.
 * @details DLC is the data-frame payload length or the requested data length
 *          for a remote frame (0..8 bytes); a remote frame has no data payload.
 *          IDE selects an 11-bit or 29-bit identifier. A valid frame
 *          representation does not imply every controller supports its TX mode.
 * @par File type
 * Platform frame interface.
 * @author  binbina <qingbinjia@qq.com>
 */
#ifndef ULP_CAN_FRAME_H
#define ULP_CAN_FRAME_H

#include <stdint.h>

/* 经典 CAN 帧。id 只存标识符，帧类型单独存放。 */
typedef struct {
    uint32_t id;
    uint8_t data[8];
    uint8_t dlc;  /* 有效字节数，0 到 8 */
    uint8_t ide;  /* 0 标准帧，1 扩展帧 */
    uint8_t rtr;  /* 0 数据帧，1 远程帧 */
} can_frame_t;

#endif
