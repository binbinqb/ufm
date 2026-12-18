/* usb_cdc.c
 * USB CDC (Communication Device Class) driver implementation for CH32F20x
 */
#include "usb_cdc.h"
#include "usb_conf.h"
#include "ch32f20x.h"
#include "ulp/sys.h"
#include <string.h>

#if CONFIG_DRIVER_USB_CDC == 1

/* USB CDC State Variables */
static volatile usb_cdc_state_t usb_cdc_state = USB_CDC_STATE_DISCONNECTED;
static usb_cdc_line_coding_t line_coding = {
    .dwDTERate = 115200,    // Default baud rate
    .bCharFormat = 0,       // 1 stop bit
    .bParityType = 0,       // No parity
    .bDataBits = 8          // 8 data bits
};

/* USB CDC Buffers */
static volatile uint8_t usb_tx_buf[CONFIG_USB_CDC_TXFIFO_SZ];
static volatile uint8_t usb_rx_buf[CONFIG_USB_CDC_RXFIFO_SZ];
static volatile uint16_t tx_head = 0, tx_tail = 0;
static volatile uint16_t rx_head = 0, rx_tail = 0;

/* USB Control Variables */
static volatile uint16_t control_line_state = 0;
static volatile uint8_t usb_device_state = USB_STATE_DEFAULT;
static volatile uint8_t usb_configuration = 0;

/* Forward Declarations */
extern const uint8_t* USB_GetDescriptorData(uint8_t type, uint8_t index);
extern uint16_t USB_GetDescriptorLength(uint8_t type, uint8_t index);

/* USB Hardware Initialization */
static void usb_hw_init(void)
{
    /* Enable USB clock */
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USB, ENABLE);
    RCC_USBCLKConfig(RCC_USBCLKSource_PLLCLK_1Div5);  // 144MHz/3 = 48MHz
    
    /* Configure USB pins PA11(D-), PA12(D+) */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);
    
    GPIO_InitTypeDef GPIO_InitStructure;
    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_11 | GPIO_Pin_12;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_Init(GPIOA, &GPIO_InitStructure);
    
    /* Configure USB interrupt */
    NVIC_InitTypeDef NVIC_InitStructure;
    NVIC_InitStructure.NVIC_IRQChannel = USB_LP_CAN1_RX0_IRQn;
    NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 2;
    NVIC_InitStructure.NVIC_IRQChannelSubPriority = 0;
    NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&NVIC_InitStructure);
    
    /* Reset USB peripheral */
    USB_SetCNTR(CNTR_FRES);
    USB_SetCNTR(0);
    USB_SetISTR(0);
    
    /* Set buffer table address */
    USB_SetBTABLE(0x00);
    
    /* Enable USB interrupts */
    USB_SetCNTR(CNTR_RESETM | CNTR_SUSPM | CNTR_WKUPM | CNTR_CTRM);
    
    /* Connect USB */
    USB_SetCNTR(USB_GetCNTR() & (~CNTR_PDWN));
}

/* USB Buffer Management */
static uint16_t usb_tx_available(void)
{
    return (tx_tail - tx_head - 1 + CONFIG_USB_CDC_TXFIFO_SZ) % CONFIG_USB_CDC_TXFIFO_SZ;
}

static uint16_t usb_rx_available(void)
{
    return (rx_head - rx_tail + CONFIG_USB_CDC_RXFIFO_SZ) % CONFIG_USB_CDC_RXFIFO_SZ;
}

static void usb_tx_put(uint8_t data)
{
    if(usb_tx_available() > 0) {
        usb_tx_buf[tx_head] = data;
        tx_head = (tx_head + 1) % CONFIG_USB_CDC_TXFIFO_SZ;
    }
}

static uint8_t usb_rx_get(void)
{
    uint8_t data = 0;
    if(usb_rx_available() > 0) {
        data = usb_rx_buf[rx_tail];
        rx_tail = (rx_tail + 1) % CONFIG_USB_CDC_RXFIFO_SZ;
    }
    return data;
}

/* Console Interface Functions */
static int _cnsl_usb_send(struct console_s *cnsl, int data)
{
    if(usb_cdc_state != USB_CDC_STATE_READY) {
        return -1;  // USB not ready
    }
    
    if(usb_tx_available() > 0) {
        usb_tx_put((uint8_t)data);
        usb_cdc_tx_start();
        return data;
    }
    return -1;  // Buffer full
}

static int _cnsl_usb_recv(struct console_s *cnsl)
{
    if(usb_cdc_state != USB_CDC_STATE_READY) {
        return -1;  // USB not ready
    }
    
    if(usb_rx_available() > 0) {
        return usb_rx_get();
    }
    return -1;  // No data
}

static int _cnsl_usb_poll(struct console_s *cnsl)
{
    if(usb_cdc_state != USB_CDC_STATE_READY) {
        return 0;  // USB not ready
    }
    
    return usb_rx_available();
}

/* Public Functions */
void usb_cdc_init(void)
{
    /* Initialize buffers */
    tx_head = tx_tail = 0;
    rx_head = rx_tail = 0;
    
    /* Initialize hardware */
    usb_hw_init();
    
    usb_cdc_state = USB_CDC_STATE_CONNECTED;
}

void usb_cdc_deinit(void)
{
    /* Disconnect USB */
    USB_SetCNTR(CNTR_FRES | CNTR_PDWN);
    
    /* Disable USB clock */
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USB, DISABLE);
    
    usb_cdc_state = USB_CDC_STATE_DISCONNECTED;
}

usb_cdc_state_t usb_cdc_get_state(void)
{
    return usb_cdc_state;
}

void usb_cdc_tx_start(void)
{
    if(usb_cdc_state != USB_CDC_STATE_READY) {
        return;
    }
    
    /* Check if transmission is already in progress */
    if(USB_GetEPTxStatus(USB_CDC_DATA_IN_EP & 0x7F) == EP_TX_VALID) {
        return;
    }
    
    /* Prepare data to send */
    uint8_t tx_data[USB_CDC_DATA_PACKET_SIZE];
    uint16_t tx_len = 0;
    
    while(tx_len < USB_CDC_DATA_PACKET_SIZE && (tx_head != tx_tail)) {
        tx_data[tx_len++] = usb_tx_buf[tx_tail];
        tx_tail = (tx_tail + 1) % CONFIG_USB_CDC_TXFIFO_SZ;
    }
    
    if(tx_len > 0) {
        /* Copy data to USB buffer and start transmission */
        USB_CopyUserToPMABuf(tx_data, USB_GetEPTxAddr(USB_CDC_DATA_IN_EP & 0x7F), tx_len);
        USB_SetEPTxCount(USB_CDC_DATA_IN_EP & 0x7F, tx_len);
        USB_SetEPTxStatus(USB_CDC_DATA_IN_EP & 0x7F, EP_TX_VALID);
    }
}

void usb_cdc_rx_complete(uint8_t *data, uint16_t len)
{
    /* Copy received data to ring buffer */
    for(uint16_t i = 0; i < len; i++) {
        uint16_t next_head = (rx_head + 1) % CONFIG_USB_CDC_RXFIFO_SZ;
        if(next_head != rx_tail) {  // Buffer not full
            usb_rx_buf[rx_head] = data[i];
            rx_head = next_head;
        }
    }
}

void usb_cdc_tx_complete(void)
{
    /* Continue transmission if more data available */
    if(tx_head != tx_tail) {
        usb_cdc_tx_start();
    }
}

void usb_cdc_set_line_coding(usb_cdc_line_coding_t *new_line_coding)
{
    memcpy((void*)&line_coding, new_line_coding, sizeof(usb_cdc_line_coding_t));
}

void usb_cdc_get_line_coding(usb_cdc_line_coding_t *current_line_coding)
{
    memcpy(current_line_coding, (void*)&line_coding, sizeof(usb_cdc_line_coding_t));
}

void usb_cdc_set_control_line_state(uint16_t state)
{
    control_line_state = state;
    
    /* Update USB CDC state based on DTR/RTS */
    if(state & USB_CDC_DTR) {
        if(usb_cdc_state == USB_CDC_STATE_CONFIGURED) {
            usb_cdc_state = USB_CDC_STATE_READY;
        }
    } else {
        if(usb_cdc_state == USB_CDC_STATE_READY) {
            usb_cdc_state = USB_CDC_STATE_CONFIGURED;
        }
    }
}

console_t* console_register_usb_cdc(const char *name)
{
    console_t console;
    
    /* Initialize USB CDC hardware */
    usb_cdc_init();
    
    /* Setup console structure */
    console.name = name;
    console.send = _cnsl_usb_send;
    console.recv = _cnsl_usb_recv;
    console.poll = _cnsl_usb_poll;
    console.priv = NULL;
    console.on_halt_enter = NULL;
    console.on_halt_exit = NULL;
    
    return console_register(&console);
}

/* USB Interrupt Handler (to be called from USB_LP_CAN1_RX0_IRQHandler) */
void usb_cdc_irq_handler(void)
{
    uint16_t istr = USB_GetISTR();
    
    if(istr & ISTR_RESET) {
        /* USB Reset */
        USB_ClrISTR(ISTR_RESET);
        usb_device_state = USB_STATE_DEFAULT;
        usb_cdc_state = USB_CDC_STATE_CONNECTED;
        
        /* Setup endpoints */
        USB_SetEPType(0, EP_CONTROL);
        USB_SetEPTxStatus(0, EP_TX_STALL);
        USB_SetEPRxStatus(0, EP_RX_VALID);
    }
    
    if(istr & ISTR_CTR) {
        /* Correct Transfer */
        uint8_t ep_id = istr & ISTR_EP_ID;
        
        if(ep_id == 0) {
            /* Control endpoint */
            // Handle setup packets and control transfers
        } else if(ep_id == (USB_CDC_DATA_IN_EP & 0x7F)) {
            /* Data IN endpoint */
            USB_ClrEPTxFlag(ep_id);
            usb_cdc_tx_complete();
        } else if(ep_id == (USB_CDC_DATA_OUT_EP & 0x7F)) {
            /* Data OUT endpoint */
            USB_ClrEPRxFlag(ep_id);
            uint16_t rx_len = USB_GetEPRxCount(ep_id);
            if(rx_len > 0) {
                uint8_t rx_data[USB_CDC_DATA_PACKET_SIZE];
                USB_CopyPMAToUserBuf(rx_data, USB_GetEPRxAddr(ep_id), rx_len);
                usb_cdc_rx_complete(rx_data, rx_len);
            }
            USB_SetEPRxStatus(ep_id, EP_RX_VALID);
        }
    }
}

#endif /* CONFIG_DRIVER_USB_CDC */
