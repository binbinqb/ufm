/* usb_desc.c
 * USB Device Descriptors for CH32F20x CDC Device
 */
#include "usb_conf.h"
#include "usb_cdc.h"

/* Device Descriptor */
const uint8_t USB_DeviceDescriptor[] = {
    0x12,                           // bLength
    USB_DEVICE_DESCRIPTOR_TYPE,     // bDescriptorType
    0x00, 0x02,                     // bcdUSB (USB 2.0)
    USB_DEVICE_CLASS_COMMUNICATIONS,// bDeviceClass (CDC)
    0x00,                           // bDeviceSubClass
    0x00,                           // bDeviceProtocol
    0x40,                           // bMaxPacketSize0 (64 bytes)
    (CONFIG_USB_VID & 0xFF), (CONFIG_USB_VID >> 8),  // idVendor
    (CONFIG_USB_PID & 0xFF), (CONFIG_USB_PID >> 8),  // idProduct
    0x00, 0x01,                     // bcdDevice (1.0)
    USB_STRING_MANUFACTURER,        // iManufacturer
    USB_STRING_PRODUCT,             // iProduct
    USB_STRING_SERIAL,              // iSerialNumber
    0x01                            // bNumConfigurations
};

/* Configuration Descriptor */
const uint8_t USB_ConfigDescriptor[] = {
    // Configuration Descriptor
    0x09,                           // bLength
    USB_CONFIGURATION_DESCRIPTOR_TYPE, // bDescriptorType
    0x43, 0x00,                     // wTotalLength (67 bytes)
    0x02,                           // bNumInterfaces
    0x01,                           // bConfigurationValue
    USB_STRING_CONFIG,              // iConfiguration
    0xC0,                           // bmAttributes (self-powered)
    0x32,                           // bMaxPower (100mA)

    // Interface Descriptor (Communication Interface)
    0x09,                           // bLength
    USB_INTERFACE_DESCRIPTOR_TYPE,  // bDescriptorType
    0x00,                           // bInterfaceNumber
    0x00,                           // bAlternateSetting
    0x01,                           // bNumEndpoints
    USB_DEVICE_CLASS_COMMUNICATIONS,// bInterfaceClass
    USB_DEVICE_SUBCLASS_ABSTRACT_CONTROL, // bInterfaceSubClass
    USB_DEVICE_PROTOCOL_AT_COMMANDS,// bInterfaceProtocol
    USB_STRING_INTERFACE,           // iInterface

    // CDC Header Functional Descriptor
    0x05,                           // bLength
    0x24,                           // bDescriptorType (CS_INTERFACE)
    USB_CDC_HEADER_TYPE,            // bDescriptorSubtype
    0x10, 0x01,                     // bcdCDC (1.10)

    // CDC Call Management Functional Descriptor
    0x05,                           // bLength
    0x24,                           // bDescriptorType (CS_INTERFACE)
    USB_CDC_CALL_MANAGEMENT_TYPE,   // bDescriptorSubtype
    0x00,                           // bmCapabilities
    0x01,                           // bDataInterface

    // CDC Abstract Control Management Functional Descriptor
    0x04,                           // bLength
    0x24,                           // bDescriptorType (CS_INTERFACE)
    USB_CDC_ABSTRACT_CONTROL_MANAGEMENT_TYPE, // bDescriptorSubtype
    0x02,                           // bmCapabilities

    // CDC Union Functional Descriptor
    0x05,                           // bLength
    0x24,                           // bDescriptorType (CS_INTERFACE)
    USB_CDC_UNION_TYPE,             // bDescriptorSubtype
    0x00,                           // bMasterInterface
    0x01,                           // bSlaveInterface

    // Endpoint Descriptor (Command IN)
    0x07,                           // bLength
    USB_ENDPOINT_DESCRIPTOR_TYPE,   // bDescriptorType
    USB_CDC_CMD_EP,                 // bEndpointAddress
    0x03,                           // bmAttributes (Interrupt)
    USB_CDC_CMD_PACKET_SIZE, 0x00,  // wMaxPacketSize
    0x10,                           // bInterval (16ms)

    // Interface Descriptor (Data Interface)
    0x09,                           // bLength
    USB_INTERFACE_DESCRIPTOR_TYPE,  // bDescriptorType
    0x01,                           // bInterfaceNumber
    0x00,                           // bAlternateSetting
    0x02,                           // bNumEndpoints
    0x0A,                           // bInterfaceClass (Data)
    0x00,                           // bInterfaceSubClass
    0x00,                           // bInterfaceProtocol
    0x00,                           // iInterface

    // Endpoint Descriptor (Data OUT)
    0x07,                           // bLength
    USB_ENDPOINT_DESCRIPTOR_TYPE,   // bDescriptorType
    USB_CDC_DATA_OUT_EP,            // bEndpointAddress
    0x02,                           // bmAttributes (Bulk)
    USB_CDC_DATA_PACKET_SIZE, 0x00, // wMaxPacketSize
    0x00,                           // bInterval

    // Endpoint Descriptor (Data IN)
    0x07,                           // bLength
    USB_ENDPOINT_DESCRIPTOR_TYPE,   // bDescriptorType
    USB_CDC_DATA_IN_EP,             // bEndpointAddress
    0x02,                           // bmAttributes (Bulk)
    USB_CDC_DATA_PACKET_SIZE, 0x00, // wMaxPacketSize
    0x00                            // bInterval
};

/* String Descriptors */
const uint8_t USB_StringLangID[] = {
    0x04,                           // bLength
    USB_STRING_DESCRIPTOR_TYPE,     // bDescriptorType
    0x09, 0x04                      // wLANGID (English US)
};

const uint8_t USB_StringManufacturer[] = {
    0x0E,                           // bLength
    USB_STRING_DESCRIPTOR_TYPE,     // bDescriptorType
    'W', 0, 'C', 0, 'H', 0, ' ', 0, 'L', 0, 't', 0, 'd', 0  // "WCH Ltd"
};

const uint8_t USB_StringProduct[] = {
    0x18,                           // bLength
    USB_STRING_DESCRIPTOR_TYPE,     // bDescriptorType
    'C', 0, 'H', 0, '3', 0, '2', 0, 'F', 0, '2', 0, '0', 0, 'x', 0,
    ' ', 0, 'C', 0, 'D', 0, 'C', 0  // "CH32F20x CDC"
};

const uint8_t USB_StringSerial[] = {
    0x1A,                           // bLength
    USB_STRING_DESCRIPTOR_TYPE,     // bDescriptorType
    '2', 0, '0', 0, '2', 0, '5', 0, '0', 0, '1', 0, '0', 0, '1', 0,
    '0', 0, '0', 0, '0', 0, '1', 0  // "202501010001"
};

const uint8_t USB_StringConfig[] = {
    0x20,                           // bLength
    USB_STRING_DESCRIPTOR_TYPE,     // bDescriptorType
    'C', 0, 'D', 0, 'C', 0, ' ', 0, 'C', 0, 'o', 0, 'n', 0, 'f', 0,
    'i', 0, 'g', 0, 'u', 0, 'r', 0, 'a', 0, 't', 0, 'i', 0, 'o', 0, 'n', 0
};

const uint8_t USB_StringInterface[] = {
    0x16,                           // bLength
    USB_STRING_DESCRIPTOR_TYPE,     // bDescriptorType
    'C', 0, 'D', 0, 'C', 0, ' ', 0, 'I', 0, 'n', 0, 't', 0, 'e', 0,
    'r', 0, 'f', 0, 'a', 0, 'c', 0, 'e', 0  // "CDC Interface"
};

/* String Descriptor Table */
const uint8_t* USB_StringDescriptors[] = {
    USB_StringLangID,
    USB_StringManufacturer,
    USB_StringProduct,
    USB_StringSerial,
    USB_StringConfig,
    USB_StringInterface
};

/* Get descriptor length */
uint16_t USB_GetDescriptorLength(uint8_t type, uint8_t index)
{
    switch(type) {
        case USB_DEVICE_DESCRIPTOR_TYPE:
            return sizeof(USB_DeviceDescriptor);
        case USB_CONFIGURATION_DESCRIPTOR_TYPE:
            return sizeof(USB_ConfigDescriptor);
        case USB_STRING_DESCRIPTOR_TYPE:
            if(index < sizeof(USB_StringDescriptors)/sizeof(USB_StringDescriptors[0])) {
                return USB_StringDescriptors[index][0];
            }
            break;
    }
    return 0;
}

/* Get descriptor data */
const uint8_t* USB_GetDescriptorData(uint8_t type, uint8_t index)
{
    switch(type) {
        case USB_DEVICE_DESCRIPTOR_TYPE:
            return USB_DeviceDescriptor;
        case USB_CONFIGURATION_DESCRIPTOR_TYPE:
            return USB_ConfigDescriptor;
        case USB_STRING_DESCRIPTOR_TYPE:
            if(index < sizeof(USB_StringDescriptors)/sizeof(USB_StringDescriptors[0])) {
                return USB_StringDescriptors[index];
            }
            break;
    }
    return NULL;
}
