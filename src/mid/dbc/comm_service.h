/* Generic communication service (mini COM/RTE runtime).
 *
 * It is independent of any DBC or application: comm_signals.h (generated per
 * project) is the only link between this service and a concrete DBC.
 *
 * Typical use:
 *   Check dbc_bind_init(send, &failedNode) before enabling RX.
 *   comm_service_init();
 *   every 1 ms:
 *       dbc_bind_run();               (RX timeouts, periodic TX)
 *       comm_service_poll(now_ms);    (new valid frames -> comm_value_t cache)
 *       app_signal_read_...(...);     (generated typed accessors)
 *       app_signal_write_...(...);
 */
#ifndef ULP_COMM_SERVICE_H
#define ULP_COMM_SERVICE_H

#include <stdbool.h>
#include <stdint.h>

#include "comm_signals.h"

/* Latest value of one communication signal.
 * raw is the zero-extended raw bus value; signed signals keep their bit
 * pattern (use comm_service_read_signed()/the generated app accessor).
 * physical is raw * scale + offset (informational; raw keeps full precision).
 * generation increments on every newly accepted valid value.
 */
typedef struct {
    uint64_t raw;
    float physical;
    uint32_t generation;
    uint32_t updated_ms;
    bool valid;
} comm_value_t;

/* Reset all cached values/generations. Call after dbc_bind_init()/enabling RX. */
void comm_service_init(void);

/* Read back the latest raw value with full precision. */
bool comm_service_read(comm_signal_id_t id, comm_value_t *out);

/* Write TX signals. write_raw() takes the raw bus value; write_physical()
 * converts with the signal's scale/offset and rejects out-of-range values. */
bool comm_service_write_raw(comm_signal_id_t id, uint64_t raw);
/* Check representability without changing the TX message. */
bool comm_service_encode_physical(comm_signal_id_t id, float physical, uint64_t *raw);
bool comm_service_write_physical(comm_signal_id_t id, float physical);

/* Call after dbc_bind_run() every 1 ms. Detects new valid RX frames through the
 * generated valid counters, updates generation/time stamps and marks a signal
 * invalid when its message times out or RX is disabled. */
void comm_service_poll(uint32_t now_ms);

#endif
