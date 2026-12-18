/* usb_conf.h
 * USB Configuration for CH32F20x USB CDC Device
 */
#ifndef __USB_CONF_H_
#define __USB_CONF_H_

#include "ch32f20x.h"

/* USB Device Configuration */
#define USB_DEVICE_DESCRIPTOR_TYPE              0x01
#define USB_CONFIGURATION_DESCRIPTOR_TYPE       0x02
#define USB_STRING_DESCRIPTOR_TYPE              0x03
#define USB_INTERFACE_DESCRIPTOR_TYPE           0x04

#define USB_ENDPOINT_DESCRIPTOR_TYPE            0x05

/* USB CDC Class Codes */
#define USB_DEVICE_CLASS_COMMUNICATIONS         0x02
#define USB_DEVICE_SUBCLASS_ABSTRACT_CONTROL    0x02
#define USB_DEVICE_PROTOCOL_AT_COMMANDS         0x01

/* USB CDC Functional Descriptors */
#define USB_CDC_HEADER_TYPE                     0x00
#define USB_CDC_CALL_MANAGEMENT_TYPE            0x01
#define USB_CDC_ABSTRACT_CONTROL_MANAGEMENT_TYPE 0x02
#define USB_CDC_UNION_TYPE                      0x06

/* USB Endpoint Configuration */
#define USB_CDC_CMD_EP                          0x82  // IN endpoint for commands
#define USB_CDC_DATA_IN_EP                      0x81  // IN endpoint for data
#define USB_CDC_DATA_OUT_EP                     0x01  // OUT endpoint for data

#define USB_CDC_CMD_PACKET_SIZE                 8     // Command endpoint packet size
#define USB_CDC_DATA_PACKET_SIZE                64    // Data endpoint packet size

/* USB CDC Control Requests */
#define USB_CDC_SEND_ENCAPSULATED_COMMAND       0x00
#define USB_CDC_GET_ENCAPSULATED_RESPONSE       0x01
#define USB_CDC_SET_COMM_FEATURE                0x02
#define USB_CDC_GET_COMM_FEATURE                0x03
#define USB_CDC_CLEAR_COMM_FEATURE              0x04
#define USB_CDC_SET_LINE_CODING                 0x20
#define USB_CDC_GET_LINE_CODING                 0x21
#define USB_CDC_SET_CONTROL_LINE_STATE          0x22
#define USB_CDC_SEND_BREAK                      0x23

/* USB String Indices */
#define USB_STRING_LANGID                       0x00
#define USB_STRING_MANUFACTURER                 0x01
#define USB_STRING_PRODUCT                      0x02
#define USB_STRING_SERIAL                       0x03
#define USB_STRING_CONFIG                       0x04
#define USB_STRING_INTERFACE                    0x05

/* USB Device States */
#define USB_STATE_DEFAULT                       0
#define USB_STATE_ADDRESSED                     1
#define USB_STATE_CONFIGURED                    2

/* Control Line State bits */
#define USB_CDC_DTR                             0x01
#define USB_CDC_RTS                             0x02

/* USB Device Vendor/Product ID */
#ifndef CONFIG_USB_VID
#define CONFIG_USB_VID 0x1A86  // WCH Vendor ID
#endif

#ifndef CONFIG_USB_PID
#define CONFIG_USB_PID 0x5537  // Product ID for CDC device
#endif

#ifndef CONFIG_USB_CDC_TXFIFO_SZ
#define CONFIG_USB_CDC_TXFIFO_SZ 128
#endif

#ifndef CONFIG_USB_CDC_RXFIFO_SZ
#define CONFIG_USB_CDC_RXFIFO_SZ 128
#endif

/* USB Buffer Sizes */
#define USB_MAX_PACKET_SIZE                     64
#define USB_CDC_RX_BUFFER_SIZE                  CONFIG_USB_CDC_RXFIFO_SZ
#define USB_CDC_TX_BUFFER_SIZE                  CONFIG_USB_CDC_TXFIFO_SZ

#endif /* __USB_CONF_H_ */
