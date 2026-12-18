/* usb_cdc.h
 * USB CDC (Communication Device Class) driver for CH32F20x
 * Support dual console interface (UART + USB CDC)
 */
#ifndef __USB_CDC_H_
#define __USB_CDC_H_

#include "ulp/console.h"

#if CONFIG_DRIVER_USB_CDC == 1

/* USB CDC Configuration */
#ifndef CONFIG_USB_CDC_TXFIFO_SZ
#define CONFIG_USB_CDC_TXFIFO_SZ 128
#endif

#ifndef CONFIG_USB_CDC_RXFIFO_SZ  
#define CONFIG_USB_CDC_RXFIFO_SZ 128
#endif

#ifndef CONFIG_USB_VID
#define CONFIG_USB_VID 0x1A86  // WCH Vendor ID
#endif

#ifndef CONFIG_USB_PID
#define CONFIG_USB_PID 0x5537  // Product ID for CDC device
#endif

/* USB CDC Device States */
typedef enum {
    USB_CDC_STATE_DISCONNECTED = 0,
    USB_CDC_STATE_CONNECTED,
    USB_CDC_STATE_CONFIGURED,
    USB_CDC_STATE_READY
} usb_cdc_state_t;

/* USB CDC Line Coding Structure */
typedef struct {
    uint32_t dwDTERate;     // Data terminal rate (baud rate)
    uint8_t bCharFormat;    // Stop bits (0=1bit, 1=1.5bits, 2=2bits)
    uint8_t bParityType;    // Parity (0=None, 1=Odd, 2=Even, 3=Mark, 4=Space)
    uint8_t bDataBits;      // Data bits (5,6,7,8,16)
} usb_cdc_line_coding_t;

/* Function Prototypes */
void usb_cdc_init(void);
void usb_cdc_deinit(void);
usb_cdc_state_t usb_cdc_get_state(void);

/* Console Interface Functions */
console_t* console_register_usb_cdc(const char *name);

/* Internal Functions (used by USB interrupt handlers) */
void usb_cdc_tx_start(void);
void usb_cdc_rx_complete(uint8_t *data, uint16_t len);
void usb_cdc_tx_complete(void);

/* USB Device Control Functions */
void usb_cdc_set_line_coding(usb_cdc_line_coding_t *line_coding);
void usb_cdc_get_line_coding(usb_cdc_line_coding_t *line_coding);
void usb_cdc_set_control_line_state(uint16_t state);

#endif /* CONFIG_DRIVER_USB_CDC */

#endif /* __USB_CDC_H_ */
