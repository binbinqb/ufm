/**
 * @file    can_trcv.h
 * @brief   CAN transceiver base class and common operating-mode state machine.
 * @details Header-only base class. A part-specific subclass embeds cantrcv_t as
 *          its first member and provides the hardware operations through
 *          cantrcv_ops_t. The inline functions below own pointer checks, the
 *          state machine and the only writes to @c state.
 *
 *          The mode model follows AUTOSAR CP CanTrcv (SWS CAN Transceiver
 *          Driver). UNINIT is the NOT_ACTIVE state; STANDBY, NORMAL and SLEEP
 *          are the active sub-states. A temporary hardware mode such as
 *          Go-to-Sleep or Listen-only stays inside a subclass and is never a
 *          public state.
 *
 *          @c state records the last successfully issued mode request.
 *          It is not a hardware readback; a pending wake can prevent actual
 *          Sleep. A failed hardware access puts the instance in UNKNOWN;
 *          only cantrcv_cfg() may recover it.
 *
 * @par File type
 * Platform driver interface.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-23
 * @note    One serialized foreground context owns each instance and its
 *          control pins. The base does not lock or read back the physical mode.
 */
#ifndef ULP_CAN_TRCV_H
#define ULP_CAN_TRCV_H

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Mode known to the driver for one transceiver. */
typedef enum {
  CAN_TRCV_STATE_UNINIT = 0, /* bound to pins/ops, cantrcv_cfg() not yet OK */
  CAN_TRCV_STATE_STANDBY, /**< Requested standby; normal traffic disabled, wake
                             monitoring may remain. */
  CAN_TRCV_STATE_NORMAL,  /* active: full bus communication */
  CAN_TRCV_STATE_SLEEP,   /**< Sleep request completed; physical Sleep requires
                             separate evidence. */
  CAN_TRCV_STATE_UNKNOWN  /* hardware access failed; mode not trustworthy */
} cantrcv_state_t;

/** @brief Result of a transceiver operation. */
enum {
  CAN_TRCV_OK = 0,
  CAN_TRCV_INVALID = -1,     /* Bad argument or transition not allowed now */
  CAN_TRCV_IO = -2,          /* GPIO or SPI access failed */
  CAN_TRCV_UNSUPPORTED = -3, /* Fitted part or this subclass lacks the mode */
};

typedef struct cantrcv cantrcv_t;

/**
 * @brief Part-specific hardware operations.
 *
 * @c cfg configures the control interface and requests STANDBY.
 * @c set writes the requested active mode. It returns UNSUPPORTED before any
 * hardware access when the part lacks that mode, and IO after a failed access.
 * A subclass never updates cantrcv_t.state.
 */
typedef struct {
  int (*cfg)(cantrcv_t *self);
  int (*set)(cantrcv_t *self, cantrcv_state_t mode);
} cantrcv_ops_t;

/** @brief Base object: ops table owned by the subclass and the driver state. */
struct cantrcv {
  const cantrcv_ops_t *ops;
  cantrcv_state_t
      state; /**< Last successfully issued mode request, never a pin read. */
};

/**
 * @brief Re-establish the control interface and request STANDBY.
 * @param[in,out] self The instance owned by the foreground caller.
 *
 * Valid only from UNINIT and UNKNOWN. Hardware access failure leaves the
 * state UNKNOWN; success sets STANDBY. UNSUPPORTED means no control interface
 * was available and the old state is kept.
 *
 * @return CAN_TRCV_OK, CAN_TRCV_INVALID, CAN_TRCV_IO or CAN_TRCV_UNSUPPORTED.
 */
static inline int cantrcv_cfg(cantrcv_t *self) {
  int result;

  if (!self || !self->ops || !self->ops->cfg)
    return CAN_TRCV_INVALID;
  if (self->state != CAN_TRCV_STATE_UNINIT &&
      self->state != CAN_TRCV_STATE_UNKNOWN)
    return CAN_TRCV_INVALID;
  result = self->ops->cfg(self);
  if (result == CAN_TRCV_OK) {
    self->state = CAN_TRCV_STATE_STANDBY;
  } else if (result != CAN_TRCV_UNSUPPORTED) {
    self->state = CAN_TRCV_STATE_UNKNOWN;
  }
  return result;
}

/**
 * @brief Request one active mode.
 * @param[in,out] self The configured instance.
 * @param[in] mode Requested mode, not physical feedback.
 *
 * Legal transitions follow the AUTOSAR CanTrcv state machine:
 *   STANDBY -> NORMAL, SLEEP
 *   NORMAL  -> STANDBY
 *   SLEEP   -> NORMAL
 * A request for the current mode is a no-op that returns CAN_TRCV_OK.
 * NORMAL -> SLEEP must pass through STANDBY; SLEEP -> STANDBY is not allowed.
 * UNINIT and UNKNOWN accept no mode request.
 *
 * UNSUPPORTED leaves the state unchanged. IO (or any unexpected subclass
 * failure other than UNSUPPORTED) sets UNKNOWN so a partly written set of
 * pins or SPI frames is never reported as the previous mode.
 *
 * @return CAN_TRCV_OK, CAN_TRCV_INVALID, CAN_TRCV_IO or CAN_TRCV_UNSUPPORTED.
 */
static inline int cantrcv_set(cantrcv_t *self, cantrcv_state_t mode) {
  int result;

  if (!self || !self->ops || !self->ops->set)
    return CAN_TRCV_INVALID;
  if (mode != CAN_TRCV_STATE_STANDBY && mode != CAN_TRCV_STATE_NORMAL &&
      mode != CAN_TRCV_STATE_SLEEP)
    return CAN_TRCV_INVALID;
  switch (self->state) {
  case CAN_TRCV_STATE_STANDBY:
    if (mode == CAN_TRCV_STATE_STANDBY)
      return CAN_TRCV_OK;
    break;
  case CAN_TRCV_STATE_NORMAL:
    if (mode == CAN_TRCV_STATE_SLEEP)
      return CAN_TRCV_INVALID;
    if (mode == CAN_TRCV_STATE_NORMAL)
      return CAN_TRCV_OK;
    break;
  case CAN_TRCV_STATE_SLEEP:
    if (mode == CAN_TRCV_STATE_STANDBY)
      return CAN_TRCV_INVALID;
    if (mode == CAN_TRCV_STATE_SLEEP)
      return CAN_TRCV_OK;
    break;
  default:
    return CAN_TRCV_INVALID;
  }
  result = self->ops->set(self, mode);
  if (result == CAN_TRCV_OK) {
    self->state = mode;
  } else if (result != CAN_TRCV_UNSUPPORTED) {
    self->state = CAN_TRCV_STATE_UNKNOWN;
  }
  return result;
}

/**
 * @brief Read the mode the driver last requested successfully.
 * @param[in] self The transceiver instance.
 * @param[out] mode Last known request; unchanged on failure.
 *
 * Only an active, known state is returned. UNINIT and UNKNOWN make this
 * function fail because there is no trustworthy operating mode to report.
 *
 * @retval CAN_TRCV_OK      @p mode updated.
 * @retval CAN_TRCV_INVALID Bad argument or state not known.
 */
static inline int cantrcv_get(const cantrcv_t *self, cantrcv_state_t *mode) {
  if (!self || !mode)
    return CAN_TRCV_INVALID;
  if (self->state != CAN_TRCV_STATE_STANDBY &&
      self->state != CAN_TRCV_STATE_NORMAL &&
      self->state != CAN_TRCV_STATE_SLEEP)
    return CAN_TRCV_INVALID;
  *mode = self->state;
  return CAN_TRCV_OK;
}

#ifdef __cplusplus
}
#endif
#endif /* ULP_CAN_TRCV_H */
