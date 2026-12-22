/* Native Wyoming on cronos. Use the built-in media output and a separate call microphone.
 * Count returned slots only. A silent padding slot is not evidence that a reply played. */
#ifndef HASSMIC_WY_VOICE_H
#define HASSMIC_WY_VOICE_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static inline int wy_media_allowed(int call_mic, int a2dp, int settled, int phone_mode)
{
    return call_mic && !a2dp && settled && !phone_mode;
}

struct wy_meter { int peak; long long nonzero; };

static inline int wy_peak(const char *pcm, size_t bytes)
{
    int peak = 0;
    for (size_t i = 0; i + 1 < bytes; i += 2) {
        int16_t v;
        memcpy(&v, pcm + i, sizeof v);
        if (abs(v) > peak) peak = abs(v);
    }
    return peak;
}

static inline void wy_consumed(struct wy_meter *meter, int peak, unsigned bytes)
{
    if (peak > meter->peak) meter->peak = peak;
    if (peak) meter->nonzero += bytes;
}

#endif
