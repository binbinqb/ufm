/* usb power delivery port management
 * miaofng@2022-12-10 init, with api refer to cros-ec
 */

#ifndef __USB_PD_H__
#define __USB_PD_H__

#define USBPD_REV30_SUPPORT 1
#define USBPD_REV31_SUPPORT 1

#define USB_PD_PPS_MS 5000

typedef enum //header.nr_of_data_objs == 0 indicates a ctrl msg
{
	USB_PD_CTRL_GOOD_CRC             = 0x01,
	USB_PD_CTRL_GOTO_MIN             = 0x02,
	USB_PD_CTRL_ACCEPT               = 0x03,
	USB_PD_CTRL_REJECT               = 0x04,
	USB_PD_CTRL_PING                 = 0x05,
	USB_PD_CTRL_PS_RDY               = 0x06,
	USB_PD_CTRL_GET_SRC_CAP          = 0x07,
	USB_PD_CTRL_GET_SNK_CAP          = 0x08,
	USB_PD_CTRL_DR_SWAP              = 0x09,
	USB_PD_CTRL_PR_SWAP              = 0x0A,
	USB_PD_CTRL_VCONN_SWAP           = 0x0B,
	USB_PD_CTRL_WAIT                 = 0x0C,
	USB_PD_CTRL_SOFT_RESET           = 0x0D,
#if USBPD_REV30_SUPPORT == 1
	USB_PD_CTRL_DATA_RESET           = 0x0E,
	USB_PD_CTRL_DATA_RESET_COMPLETE  = 0x0F,
	USB_PD_CTRL_NOT_SUPPORTED        = 0x10,
	USB_PD_CTRL_GET_SRC_CAP_EXT      = 0x11,
	USB_PD_CTRL_GET_STATUS           = 0x12,
	USB_PD_CTRL_FR_SWAP              = 0x13,
	USB_PD_CTRL_GET_PPS_STATUS       = 0x14,
	USB_PD_CTRL_GET_COUNTRY_CODES    = 0x15,
	USB_PD_CTRL_GET_SNK_CAP_EXT      = 0x16,
	USB_PD_CTRL_GET_REVISION         = 0x18,
#endif
} usb_pd_ctrl_msg_type_t;

typedef enum //header.nr_of_data_objs != 0 indicates a data msg
{
	USB_PD_DATA_SRC_CAP              = 0x01,
	USB_PD_DATA_REQUEST              = 0x02,
	USB_PD_DATA_BIST                 = 0x03,
	USB_PD_DATA_SNK_CAP              = 0x04,
#if USBPD_REV30_SUPPORT == 1
	USB_PD_DATA_BATTERY_STATUS       = 0x05,
	USB_PD_DATA_ALERT                = 0x06,
	USB_PD_DATA_GET_COUNTRY_INFO     = 0x07,
	USB_PD_DATA_ENTER_USB            = 0x08,
#endif
#if USBPD_REV31_SUPPORT == 1
	USB_PD_DATA_EPR_REQUEST          = 0x09,
	USB_PD_DATA_EPR_MODE             = 0x0A,
	USB_PD_DATA_SRC_INFO             = 0x0B,
#endif
	USB_PD_DATA_REVISION             = 0x0C,
	USB_PD_DATA_VENDOR_DEFINED       = 0x0F,
} usb_pd_data_msg_type_t;

/*
 * max size of a pd packet(unit in bits):
 *    16-bit header + 0..7 32-bit data objects
 */
typedef struct {
	uint16_t type                    :  5; //ref usb_pd_ctrl_msg_type_t or data_msg_type_t
	uint16_t                         :  1;
	uint16_t version                 :  2; //0=V1.0, 1=V2.0, 2=V3.0, 3=undef

	uint16_t cable_plug              :  1; //=1 if msg originated from a cable plug
	uint16_t message_id              :  3; //rolling counter
	uint16_t nr_of_data_objs         :  3; //0~7
	uint16_t extend                  :  1; //=1 if extended message
} usb_pd_header_cable_t; //used by SOP' and SOP''

/*Every Extended Message(indicated by the Extended field being set in the Message Header) Shall
containan Extended Message Header. The Extended Message Header is used to support Extended Messages
containing Data Blocks of Data Size either sent in a single Message or as a series of Chunks.
When the Data Block is sent as a series of Chunks, each Chunk in the series, except for the last Chunk,
Shall contain MaxExtendedMsgChunkLen bytes. The last Chunk in the series Shall contain the remainder
of the Data Block and so could be less than MaxExtendedMsgChunkLen bytes and Shall be padded to the
next 4-byte Data Object boundary.*/
typedef struct {
	uint16_t data_size               :  9;
	uint16_t                         :  1;
	uint16_t chunk_request           :  1;
	uint16_t chunk_number            :  4;
	uint16_t chunked                 :  1; //always 1 in case of a extended msg
} usb_pd_header_ext_t; //used by SOP

typedef union {
	struct {
		uint16_t type                :  5; //ref usb_pd_ctrl_msg_type_t or data_msg_type_t
		uint16_t data_role           :  1; //1=DFP, 0=UFP
		uint16_t version             :  2; //0=V1.0, 1=V2.0, 2=V3.0, 3=undef
		uint16_t power_role          :  1; //1=src, 0=sink
		uint16_t message_id          :  3; //rolling counter
		uint16_t nr_of_data_objs     :  3; //0~7
		uint16_t extend              :  1; //=1 if extended message
	};
	usb_pd_header_cable_t cable;
	usb_pd_header_ext_t ext;
} usb_pd_header_t; //used by SOP

typedef enum {
	USB_PD_PDO_TYPE_FIXED,
	USB_PD_PDO_TYPE_BATTERY,
	USB_PD_PDO_TYPE_VARIABLE,
#if USBPD_REV30_SUPPORT == 1
	USB_PD_PDO_TYPE_APDO,  //Augmented Power Data Object
#endif
} usb_pd_pdo_type_t;

enum {
	/* overload is not allowed*/
	USB_PD_PDO_OVERLOAD_0,

	/*
	1, Peak current equals 150% IOC for 1ms @  5% duty cycle (low current equals 97% IOC for 19ms)
	2, Peak current equals 125% IOC for 2ms @ 10% duty cycle (low current equals 97% IOC for 18ms)
	3, Peak current equals 110% IOC for 10ms@ 50% duty cycle (low current equals 90% IOC for 10ms)
	*/
	USB_PD_PDO_OVERLOAD_1,

	/*
	1, Peak current equals 200% IOC for 1ms @ 5% duty cycle (low current equals 95% IOC for 19ms)
	2, Peak current equals 150% IOC for 2ms @ 10% duty cycle (low current equals 94% IOC for 18ms)
	3, Peak current equals 125% IOC for 10ms @ 50% duty cycle (low current equals 75% IOC for 10ms)
	*/
	USB_PD_PDO_OVERLOAD_2,

	/*
	1, Peak current equals 200% IOC for 1ms @ 5% duty cycle (low current equals 95% IOC for 19ms)
	2, Peak current equals 175% IOC for 2ms @ 10% duty cycle (low current equals 92% IOC for 18ms)
	3, Peak current equals 150% IOC for 10ms @ 50% duty cycle (low current equals 50% IOC for 10ms)
	*/
	USB_PD_PDO_OVERLOAD_3,
};

#if USBPD_REV30_SUPPORT == 1
typedef struct
{
	uint32_t i_50mA                    :  7;
	uint32_t                           :  1;
	uint32_t v_min_100mV               :  8;
	uint32_t                           :  1;
	uint32_t v_max_100mV               :  8;
	uint32_t                           :  3;
	uint32_t apdo_type                 :  2; //00->pps, others are not defined
	usb_pd_pdo_type_t power_type       :  2;
} usb_pd_pdo_apdo_t;
#endif

typedef union {
	struct {
		uint32_t i_10mA                : 10; //max 1024*10mA=10A
		uint32_t v_50mV                : 10; //max 1024*50mV=50V
		uint32_t overload              :  2; //=USB_PD_PDO_OVERLOAD_0/1/2/3

	#if USBPD_REV30_SUPPORT == 1
		uint32_t                       :  2;
		uint32_t unchunked_extend      :  1;
	#else
		uint32_t                       :  3;
	#endif /* USBPD_REV30_SUPPORT */

		uint32_t data_dualrole         :  1;
		uint32_t data_capable          :  1;
		uint32_t power_unconstrained   :  1; //=1 if ac powered source
		uint32_t power_suspend         :  1;
		uint32_t power_dualrole        :  1;
		usb_pd_pdo_type_t power_type   :  2;
	};

#if USBPD_REV30_SUPPORT == 1
	usb_pd_pdo_apdo_t apdo;
#endif
} usb_pd_pdo_t;

#if USBPD_REV30_SUPPORT == 1
typedef struct
{
	uint32_t i_50mA                    :  7; //128*50mA=6.4A
	uint32_t                           :  2;
	uint32_t v_20mV                    : 11; //2048*20mV=40V96

	uint32_t                           :  3;
	uint32_t unchunked_extend          :  1;
	uint32_t no_usb_suspend            :  1;
	uint32_t communication_capable     :  1;
	uint32_t capability_mismatch       :  1; //mismatch, but better than nothing
	uint32_t                           :  1;
	uint32_t object_position           :  3; //!!!
	uint32_t                           :  1;
} usb_pd_rdo_apdo_t;
#endif

typedef union{
	struct {
		uint32_t i_10mA_max            : 10; //1024*10mA=10A
		uint32_t i_10mA                : 10; //1024*10mA=10A

#if USBPD_REV30_SUPPORT == 1
		uint32_t                       :  3;
		uint32_t unchunked_extend      :  1;
#else
		uint32_t                       :  4;
#endif
		uint32_t no_usb_suspend        :  1;
		uint32_t communication_capable :  1;
		uint32_t capability_mismatch   :  1; //mismatch, but better than nothing
		uint32_t giveback_flag         :  1; //indicate sink will respond GotoMin
		uint32_t object_position       :  3; //!!!
		uint32_t                       :  1;
	};

#if USBPD_REV30_SUPPORT == 1
	usb_pd_rdo_apdo_t apdo;
#endif
} usb_pd_rdo_t;

typedef enum {
	USB_PD_VENDOR_CMD_DISCOVER_IDENTITY = 1,
	USB_PD_VENDOR_CMD_DISCOVER_SVIDS,
	USB_PD_VENDOR_CMD_DISCOVER_MODES,
	USB_PD_VENDOR_CMD_ENTER_MODE,
	USB_PD_VENDOR_CMD_EXIT_MODE,
	USB_PD_VENDOR_CMD_ATTENTION,

	/*07-15 reserved, shall not be used*/
	/*16-31 svid specific commands*/
} usb_pd_vendor_command_t;

typedef enum {
	USB_PD_VENDOR_CMD_TYPE_REQ,  //request from initiator port
	USB_PD_VENDOR_CMD_TYPE_ACK,  //ack resp from responder port
	USB_PD_VENDOR_CMD_TYPE_NAK,  //nak resp from responder port
	USB_PD_VENDOR_CMD_TYPE_BUSY, //bsy resp from responder port
} usb_pd_vendor_command_type_t;

//vendor defined message
typedef union {
	struct { //structured
		uint32_t command               :  5; //@usb_pd_vendor_command_t
		uint32_t                       :  1;
		uint32_t command_type          :  2; //@usb_pd_vendor_command_type_t
		uint32_t object_position       :  3;
		uint32_t                       :  2;
		uint32_t vdm_version           :  2;
		uint32_t vdm_type              :  1; //=1
		uint32_t svid                  : 16;
	};

	struct { //unstructured
		uint32_t vendor_defined        : 15;
		uint32_t vdm_type              :  1; //=0
		uint32_t svid                  : 16;
	} unstructured;
} usb_pd_vdm_t;

typedef struct {
	struct {
		uint32_t usb_speed             :  3; //0@usb_2.0, 1@usb_3.2 ..
		uint32_t                       :  2;
		uint32_t imax                  :  2; //1@3A, 1@5A
		uint32_t                       :  2;
		uint32_t vmax                  :  2; //0@20v, 1@30v, 2@40v, 3@50v
		uint32_t termination           :  2;
		uint32_t latency               :  4; //n*10nS(10nS=>1m)
		uint32_t epr_capable           :  1;
		uint32_t c2c_or_captive        :  2;
		uint32_t                       :  1;
		uint32_t vdo_version           :  3;
		uint32_t sw_version            :  4;
		uint32_t hw_version            :  4;
	} passive_cable;
} usb_pd_vdm_vdo_t;

#endif //__USB_PD_H__
