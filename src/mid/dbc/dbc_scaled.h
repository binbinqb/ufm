#ifndef ULP_DBC_SCALED_H
#define ULP_DBC_SCALED_H

#include <stdbool.h>
#include <stdint.h>

/* Round to nearest, ties away from zero. Validate before converting to C integers. */
static inline bool dbc_encode_scaled(float physical, double scale, double offset,
                                     unsigned bits, bool is_signed, uint64_t *raw)
{
    if (!raw || scale == 0.0)
    {
        return false;
    }
    if (bits == 0 || bits > 64u)
    {
        return false;
    }

    const double value = ((double)physical - offset) / scale;
    double rounded;
    if (value >= 0.0)
    {
        rounded = value + 0.5;
    }
    else
    {
        rounded = value - 0.5;
    }
    if (is_signed)
    {
        if (!(rounded >= -0x1p63 && rounded < 0x1p63))
        {
            return false;
        }
        const int64_t result = (int64_t)rounded;
        if (bits < 64u)
        {
            const int64_t limit = (int64_t)(UINT64_C(1) << (bits - 1u));
            if (result < -limit || result >= limit)
            {
                return false;
            }
        }
        *raw = (uint64_t)result;
        return true;
    }

    if (!(rounded > -1.0 && rounded < 0x1p64))
    {
        return false;
    }
    const uint64_t result = (uint64_t)rounded;
    if (bits < 64u && result >= (UINT64_C(1) << bits))
    {
        return false;
    }
    *raw = result;
    return true;
}

#endif
