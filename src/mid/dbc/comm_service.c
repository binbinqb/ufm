/* Generic communication service (mini COM/RTE runtime). See comm_service.h. */
#include "comm_service.h"

#include <limits.h>
#include <stddef.h>
#include <string.h>

static comm_value_t comm_values[COMM_SIGNAL_COUNT];
static uint32_t comm_last_valid_count[COMM_RX_MESSAGE_COUNT];

static uint64_t comm_mask(const comm_signal_desc_t *desc)
{
    if (desc->bit_length >= 64u)
        return UINT64_MAX;
    return (1ULL << desc->bit_length) - 1u;
}

static float comm_physical_from_raw(const comm_signal_desc_t *desc, uint64_t raw)
{
    const uint64_t mask = comm_mask(desc);
    raw &= mask;
    if (desc->is_signed) {
        int64_t signed_value;
        if (desc->bit_length < 64u && (raw & (1ULL << (desc->bit_length - 1u))))
            signed_value = (int64_t)(raw | ~mask);
        else
            signed_value = (int64_t)raw;
        return (float)((double)signed_value * (double)desc->scale + (double)desc->offset);
    }
    return (float)((double)raw * (double)desc->scale + (double)desc->offset);
}

void comm_service_init(void)
{
    memset(comm_values, 0, sizeof(comm_values));
    memset(comm_last_valid_count, 0, sizeof(comm_last_valid_count));
}

void comm_service_poll(uint32_t now_ms)
{
    unsigned i;
    unsigned j;

    for (i = 0; i < COMM_RX_MESSAGE_COUNT; ++i) {
        const comm_rx_message_desc_t *msg = &comm_rx_message_descs[i];

        if (!msg->rx_enabled()) {
            for (j = 0; j < msg->signal_count; ++j)
                comm_values[msg->signals[j]].valid = false;
            continue;
        }

        if (msg->valid_count != NULL && *msg->valid_count != comm_last_valid_count[i]) {
            comm_last_valid_count[i] = *msg->valid_count;
            for (j = 0; j < msg->signal_count; ++j) {
                const comm_signal_id_t id = msg->signals[j];
                const comm_signal_desc_t *desc = &comm_signal_descs[id];
                comm_value_t *value = &comm_values[id];
                uint64_t raw;

                if (!comm_signal_catalog_read(id, &raw))
                    continue;
                value->raw = raw & comm_mask(desc);
                value->physical = comm_physical_from_raw(desc, value->raw);
                value->generation++;
                value->updated_ms = now_ms;
                value->valid = true;
            }
        }

        if (msg->timeout != NULL && msg->timeout()) {
            for (j = 0; j < msg->signal_count; ++j)
                comm_values[msg->signals[j]].valid = false;
        }
    }
}

bool comm_service_read(comm_signal_id_t id, comm_value_t *out)
{
    if (out == NULL || (unsigned)id >= COMM_SIGNAL_COUNT)
        return false;
    *out = comm_values[id];
    if (comm_signal_descs[id].is_tx)
    {
        if (!comm_signal_catalog_read(id, &out->raw))
        {
            return false;
        }
        out->physical = comm_physical_from_raw(&comm_signal_descs[id], out->raw);
    }
    return true;
}

bool comm_service_write_raw(comm_signal_id_t id, uint64_t raw)
{
    comm_value_t *value;

    if ((unsigned)id >= COMM_SIGNAL_COUNT || !comm_signal_descs[id].is_tx)
        return false;
    raw &= comm_mask(&comm_signal_descs[id]);
    if (!comm_signal_catalog_write(id, raw))
        return false;
    value = &comm_values[id];
    value->raw = raw;
    value->physical = comm_physical_from_raw(&comm_signal_descs[id], raw);
    value->generation++;
    value->valid = true;
    return true;
}

bool comm_service_encode_physical(comm_signal_id_t id, float physical, uint64_t *raw)
{
    const comm_signal_desc_t *desc;
    double raw_value;
    int64_t rounded;

    if ((unsigned)id >= COMM_SIGNAL_COUNT || !comm_signal_descs[id].is_tx)
        return false;
    desc = &comm_signal_descs[id];
    if (!raw || desc->scale == 0.0f)
        return false;

    raw_value = ((double)physical - (double)desc->offset) / (double)desc->scale;
    /* Reject NaN, infinity and overflow before converting to an integer. */
    if (!(raw_value >= -9223372036854775808.0 && raw_value < 9223372036854775808.0))
        return false;
    rounded = (raw_value >= 0.0) ? (int64_t)(raw_value + 0.5)
                                 : (int64_t)(raw_value - 0.5);

    if (desc->is_signed) {
        int64_t min_raw;
        int64_t max_raw;
        if (desc->bit_length >= 64u) {
            min_raw = INT64_MIN;
            max_raw = INT64_MAX;
        } else {
            min_raw = -(int64_t)(1ULL << (desc->bit_length - 1u));
            max_raw = (int64_t)((1ULL << (desc->bit_length - 1u)) - 1u);
        }
        if (rounded < min_raw || rounded > max_raw)
            return false;
        *raw = (uint64_t)rounded;
        return true;
    }

    if (rounded < 0 || (uint64_t)rounded > comm_mask(desc))
        return false;
    *raw = (uint64_t)rounded;
    return true;
}

bool comm_service_write_physical(comm_signal_id_t id, float physical)
{
    uint64_t raw;
    return comm_service_encode_physical(id, physical, &raw) && comm_service_write_raw(id, raw);
}
