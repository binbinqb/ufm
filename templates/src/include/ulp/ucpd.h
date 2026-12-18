/* usb power delivery port management
 * miaofng@2022-12-10 init, with api refer to cros-ec
 */

#ifndef __UCPD_H__
#define __UCPD_H__

#include <stdbool.h>
#include <stdint.h>

/* Detected resistor values of port partner */
enum ucpd_voltage_status {
	UCPD_VOLT_OPEN = 0,

#if CONFIG_UCPD_WITH_SRC == 1
	UCPD_VOLT_RA = 1, /* Port partner is applying Ra */
	UCPD_VOLT_RD = 2, /* Port partner is applying Rd */
#endif

	UCPD_VOLT_RP_0A5 = 5, /* Port partner is applying Rp (0.5A) */
	UCPD_VOLT_RP_1A5 = 6, /* Port partner is applying Rp (1.5A) */
	UCPD_VOLT_RP_3A0 = 7, /* Port partner is applying Rp (3.0A) */
};

#define ucpd_voltage_status_name_list { \
	"OPEN", \
	"SRC(sink_Ra=1K)", "SRC(sink_Rd=5K1)", \
	"??", "??", \
	"SINK(src_Rp=0A5)", "SINK(src_Rp=1A5)", "SINK(src_Rp=3A0)" \
}

/* Resistor types we apply on our side of the CC lines */
enum ucpd_pull {
	UCPD_PULL_RA    = 0,
#if CONFIG_UCPD_WITH_SRC == 1
	UCPD_PULL_RP    = 1,
#endif
	UCPD_PULL_RD    = 2,
	UCPD_PULL_OPEN  = 3,

	UCPD_PULL_RA_RD = 4, /* Powered cable with Sink */
};

/* Pull-up values we apply as a SRC to advertise different current limits */
#if CONFIG_UCPD_WITH_SRC == 1
enum ucpd_rp_value {
	UCPD_RP_USB = 0,
	UCPD_RP_1A5 = 1,
	UCPD_RP_3A0 = 2,
	UCPD_RP_RESERVED = 3,
};
#endif

/*
 * Note: BIT(0) may be used to determine whether the polarity is CC1 or CC2,
 * regardless of whether a debug accessory is connected.
 */
enum ucpd_polarity {
	/*
	 * _CCx: is used to indicate the polarity while not connected to
	 * a Debug Accessory.  Only one CC line will assert a resistor and
	 * the other will be open.
	 */
	UCPD_POLARITY_CC1 = 0,
	UCPD_POLARITY_CC2 = 1,

	/*
	 * _CCx_DTS is used to indicate the polarity while connected to a
	 * SRC Debug Accessory.  Assert resistors on both lines.
	 */
	UCPD_POLARITY_CC1_DTS = 2,
	UCPD_POLARITY_CC2_DTS = 3,

	/*
	 * The current TCPC code relies on these specific POLARITY values.
	 * Adding in a check to verify if the list grows for any reason
	 * that this will give a hint that other places need to be
	 * adjusted.
	 */
	UCPD_POLARITY_COUNT,
};

/*
 * Types of PD data that can be sent or received. The values match the TCPCI bit
 * field values TRANSMIT[Transmit SOP* Message] (TCPCI r2.0 v1.2, table 4-38)
 * and RX_BUF_FRAME_TYPE[Received SOP* message] (table 4-37). Note that Hard
 * Reset, Cable Reset, and BIST Carrier Mode 2 are not really messages.
 */
enum ucpd_msg_type {
	UCPD_MSG_SOP  = 0,
	UCPD_MSG_SOP1 = 1,
	UCPD_MSG_SOP2 = 2,
	UCPD_MSG_SOP1_DEBUG  = 3,
	UCPD_MSG_SOP2_DEBUG  = 4,
	UCPD_MSG_CABLE_RESET = 5,
	UCPD_MSG_SOP1_EXT = 6,
	UCPD_MSG_SOP2_EXT = 7,

	/* Only a valid register setting for TRANSMIT */
	UCPD_MSG_HARD_RESET,
	UCPD_MSG_BIST_MODE_2,

	UCPD_MSG_CC1EVT,
	UCPD_MSG_CC2EVT,
	UCPD_MSG_INVALID     = 0xf,
};

enum {
	UCPD_IOCTL_ISR_RX,       //to set ucpd_isr_rx()
	UCPD_IOCTL_TX_IS_BUSY,   //tx_is_busy(&ecode), busy return -1
};

typedef struct ucpd_bus_s ucpd_bus_t;
typedef void (*ucpd_isr_rx_handle_t)(
	const ucpd_bus_t *ucpdx,
	enum ucpd_msg_type type,
	const void *payload,
	int size
);

struct ucpd_bus_s {
	int (*init)(const void *cfg);
	int (*ioctl)(int cmd, ...);

	/**
	 * Read the CC line status.
	 * @param cc1 pointer to CC status for CC1
	 * @param cc2 pointer to CC status for CC2
	 *
	 * @return EC_SUCCESS or error
	 */
	int (*get_cc)(enum ucpd_voltage_status *cc1,
		enum ucpd_voltage_status *cc2);

	/**
	 * Set the CC pull resistor. This sets our role as either source or
	 * sink.
	 * @param cc_pull One of enum ucpd_pull
	 *
	 * @return EC_SUCCESS or error
	 */
	int (*set_cc)(enum ucpd_pull cc_pull);

	/**
	 * Set polarity(select which CC line for communication)
	 * @param polarity port polarity
	 *
	 * @return EC_SUCCESS or error
	 */
	int (*set_polarity)(enum ucpd_polarity polarity);

	/**
	 * Set RX enable flag
	 * @enable true for enable, false for disable
	 *
	 * @return EC_SUCCESS or error
	 */
	int (*set_rx_enable)(int enable);

#if CONFIG_UCPD_WITH_SRC == 1
	/**
	 * Set the value of the CC pull-up used when we are a source.
	 * @param rp One of enum ucpd_rp_value
	 *
	 * @return EC_SUCCESS or error
	 */
	int (*select_rp_value)(enum ucpd_rp_value rp);
#endif

	/**
	 * Transmit PD message
	 * @param type Transmit type
	 * @param cnt Number of bytes in payload
	 * @param data Payload
	 *
	 * @return 0 or error
	 */
	int (*send)(enum ucpd_msg_type type,
		const void *data, int size);
};

extern const ucpd_bus_t *ucpd_cmd; //could be over-write by application
extern const ucpd_bus_t ucpd1;
extern const ucpd_bus_t ucpd2;

extern void UCPD1_IRQHandler(void);
extern void UCPD2_IRQHandler(void);

#if CONFIG_UCPD_TRAP == 1
int ucpd_trap_init(const ucpd_bus_t *);
#endif

#endif /* __UCPD_H__ */
