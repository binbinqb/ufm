/* ch32f20x_usb.c
 * CH32F20x USB Hardware Layer Driver
 */
#include "ch32f20x.h"
#include "usb_conf.h"
#include "usb_cdc.h"

#if CONFIG_DRIVER_USB_CDC == 1

/* USB Buffer Table Structure */
typedef struct {
    uint16_t ADDR_TX;
    uint16_t COUNT_TX;
    uint16_t ADDR_RX;
    uint16_t COUNT_RX;
} USB_BTABLE_TypeDef;

/* USB Buffer Table Base Address */
#define USB_BTABLE_BASE     0x40006000

/* USB Buffer Descriptor Table */
#define USB_BDT             ((USB_BTABLE_TypeDef*)(USB_BTABLE_BASE))

/* USB PMA (Packet Memory Area) Functions */
void USB_CopyUserToPMABuf(uint8_t *pbUsrBuf, uint16_t wPMABufAddr, uint16_t wNBytes)
{
    uint32_t *pdwVal = (uint32_t *)(USB_BTABLE_BASE + wPMABufAddr * 2);
    uint16_t i;
    
    for (i = (wNBytes + 1) >> 1; i != 0; i--) {
        *pdwVal = (uint16_t)*pbUsrBuf | ((uint16_t)*(pbUsrBuf + 1) << 8);
        pdwVal++;
        pbUsrBuf += 2;
    }
}

void USB_CopyPMAToUserBuf(uint8_t *pbUsrBuf, uint16_t wPMABufAddr, uint16_t wNBytes)
{
    uint32_t *pdwVal = (uint32_t *)(USB_BTABLE_BASE + wPMABufAddr * 2);
    uint16_t i;
    
    for (i = (wNBytes + 1) >> 1; i != 0; i--) {
        *(uint16_t*)pbUsrBuf = *pdwVal;
        pbUsrBuf += 2;
        pdwVal++;
    }
}

/* USB Endpoint Configuration Functions */
void USB_SetEPTxAddr(uint8_t bEpNum, uint16_t wAddr)
{
    USB_BDT[bEpNum].ADDR_TX = wAddr;
}

void USB_SetEPRxAddr(uint8_t bEpNum, uint16_t wAddr)
{
    USB_BDT[bEpNum].ADDR_RX = wAddr;
}

uint16_t USB_GetEPTxAddr(uint8_t bEpNum)
{
    return USB_BDT[bEpNum].ADDR_TX;
}

uint16_t USB_GetEPRxAddr(uint8_t bEpNum)
{
    return USB_BDT[bEpNum].ADDR_RX;
}

void USB_SetEPTxCount(uint8_t bEpNum, uint16_t wCount)
{
    USB_BDT[bEpNum].COUNT_TX = wCount;
}

void USB_SetEPRxCount(uint8_t bEpNum, uint16_t wCount)
{
    if (wCount > 62) {
        USB_BDT[bEpNum].COUNT_RX = ((wCount >> 5) - 1) << 10 | 0x8000;
    } else {
        USB_BDT[bEpNum].COUNT_RX = wCount << 10;
    }
}

uint16_t USB_GetEPTxCount(uint8_t bEpNum)
{
    return USB_BDT[bEpNum].COUNT_TX & 0x3FF;
}

uint16_t USB_GetEPRxCount(uint8_t bEpNum)
{
    return USB_BDT[bEpNum].COUNT_RX & 0x3FF;
}

/* USB Register Access Functions */
void USB_SetCNTR(uint16_t wRegValue)
{
    USB->CNTR = wRegValue;
}

uint16_t USB_GetCNTR(void)
{
    return USB->CNTR;
}

void USB_SetISTR(uint16_t wRegValue)
{
    USB->ISTR = wRegValue;
}

uint16_t USB_GetISTR(void)
{
    return USB->ISTR;
}

void USB_ClrISTR(uint16_t wRegValue)
{
    USB->ISTR = ~wRegValue;
}

void USB_SetBTABLE(uint16_t wOffset)
{
    USB->BTABLE = wOffset;
}

uint16_t USB_GetBTABLE(void)
{
    return USB->BTABLE;
}

void USB_SetDADDR(uint16_t wRegValue)
{
    USB->DADDR = wRegValue;
}

uint16_t USB_GetDADDR(void)
{
    return USB->DADDR;
}

/* USB Endpoint Register Functions */
void USB_SetEPType(uint8_t bEpNum, uint16_t wType)
{
    uint16_t wRegVal = USB_GetENDPOINT(bEpNum);
    wRegVal &= USB_EP_T_MASK;
    wRegVal |= wType;
    wRegVal |= USB_EP_CTR_TX | USB_EP_CTR_RX;
    USB_SetENDPOINT(bEpNum, wRegVal);
}

uint16_t USB_GetEPType(uint8_t bEpNum)
{
    return USB_GetENDPOINT(bEpNum) & USB_EP_T_FIELD;
}

void USB_SetEPTxStatus(uint8_t bEpNum, uint16_t wState)
{
    uint16_t wRegVal = USB_GetENDPOINT(bEpNum);
    wRegVal &= USB_EPTX_DTOGMASK;
    
    if ((wState & USB_EPTX_STAT) != (wRegVal & USB_EPTX_STAT)) {
        wRegVal ^= USB_EPTX_DTOG1;
    }
    if ((wState & USB_EPTX_STAT) != (wRegVal & USB_EPTX_STAT)) {
        wRegVal ^= USB_EPTX_DTOG2;
    }
    
    wRegVal |= USB_EP_CTR_TX | USB_EP_CTR_RX;
    USB_SetENDPOINT(bEpNum, wRegVal);
}

void USB_SetEPRxStatus(uint8_t bEpNum, uint16_t wState)
{
    uint16_t wRegVal = USB_GetENDPOINT(bEpNum);
    wRegVal &= USB_EPRX_DTOGMASK;
    
    if ((wState & USB_EPRX_STAT) != (wRegVal & USB_EPRX_STAT)) {
        wRegVal ^= USB_EPRX_DTOG1;
    }
    if ((wState & USB_EPRX_STAT) != (wRegVal & USB_EPRX_STAT)) {
        wRegVal ^= USB_EPRX_DTOG2;
    }
    
    wRegVal |= USB_EP_CTR_TX | USB_EP_CTR_RX;
    USB_SetENDPOINT(bEpNum, wRegVal);
}

uint16_t USB_GetEPTxStatus(uint8_t bEpNum)
{
    return USB_GetENDPOINT(bEpNum) & USB_EPTX_STAT;
}

uint16_t USB_GetEPRxStatus(uint8_t bEpNum)
{
    return USB_GetENDPOINT(bEpNum) & USB_EPRX_STAT;
}

void USB_ClrEPTxFlag(uint8_t bEpNum)
{
    uint16_t wRegVal = USB_GetENDPOINT(bEpNum);
    wRegVal &= ~USB_EP_CTR_TX & USB_EPREG_MASK;
    wRegVal |= USB_EP_CTR_RX;
    USB_SetENDPOINT(bEpNum, wRegVal);
}

void USB_ClrEPRxFlag(uint8_t bEpNum)
{
    uint16_t wRegVal = USB_GetENDPOINT(bEpNum);
    wRegVal &= ~USB_EP_CTR_RX & USB_EPREG_MASK;
    wRegVal |= USB_EP_CTR_TX;
    USB_SetENDPOINT(bEpNum, wRegVal);
}

void USB_SetENDPOINT(uint8_t bEpNum, uint16_t wRegValue)
{
    *((volatile uint16_t *)(USB_BASE + bEpNum * 4)) = wRegValue;
}

uint16_t USB_GetENDPOINT(uint8_t bEpNum)
{
    return *((volatile uint16_t *)(USB_BASE + bEpNum * 4));
}

/* USB Device Setup Functions */
void USB_DeviceInit(void)
{
    /* Reset all endpoints */
    for(int i = 0; i < 8; i++) {
        USB_SetENDPOINT(i, 0);
    }
    
    /* Clear interrupt status */
    USB_SetISTR(0);
    
    /* Set buffer table offset */
    USB_SetBTABLE(0x00);
    
    /* Setup endpoint 0 (Control) */
    USB_SetEPType(0, EP_CONTROL);
    USB_SetEPTxAddr(0, 0x40);
    USB_SetEPRxAddr(0, 0x80);
    USB_SetEPTxCount(0, 0);
    USB_SetEPRxCount(0, 64);
    USB_SetEPTxStatus(0, EP_TX_STALL);
    USB_SetEPRxStatus(0, EP_RX_VALID);
    
    /* Setup CDC Command endpoint */
    USB_SetEPType(USB_CDC_CMD_EP & 0x7F, EP_INTERRUPT);
    USB_SetEPTxAddr(USB_CDC_CMD_EP & 0x7F, 0xC0);
    USB_SetEPTxCount(USB_CDC_CMD_EP & 0x7F, 0);
    USB_SetEPTxStatus(USB_CDC_CMD_EP & 0x7F, EP_TX_NAK);
    
    /* Setup CDC Data IN endpoint */
    USB_SetEPType(USB_CDC_DATA_IN_EP & 0x7F, EP_BULK);
    USB_SetEPTxAddr(USB_CDC_DATA_IN_EP & 0x7F, 0x100);
    USB_SetEPTxCount(USB_CDC_DATA_IN_EP & 0x7F, 0);
    USB_SetEPTxStatus(USB_CDC_DATA_IN_EP & 0x7F, EP_TX_NAK);
    
    /* Setup CDC Data OUT endpoint */
    USB_SetEPType(USB_CDC_DATA_OUT_EP & 0x7F, EP_BULK);
    USB_SetEPRxAddr(USB_CDC_DATA_OUT_EP & 0x7F, 0x140);
    USB_SetEPRxCount(USB_CDC_DATA_OUT_EP & 0x7F, 64);
    USB_SetEPRxStatus(USB_CDC_DATA_OUT_EP & 0x7F, EP_RX_VALID);
    
    /* Enable device */
    USB_SetDADDR(DADDR_EF);
}

/* USB Interrupt Service Routine */
void USB_LP_CAN1_RX0_IRQHandler(void)
{
    usb_cdc_irq_handler();
}

#endif /* CONFIG_DRIVER_USB_CDC */
