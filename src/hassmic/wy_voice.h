/* Fire OS on cronos (Android 7.1), speaker curves from dumpsys media.audio_policy (index 0..30).
 * A voice track uses the same index as music, but is much louder at low indices. Apply
 * only the difference to the PCM. Never change the system volume or amplify samples. */
#ifndef HASSMIC_WY_VOICE_H
#define HASSMIC_WY_VOICE_H

#include <math.h>

static inline float wy_voice_trim(int mixer)
{
    if (mixer <= 0 || mixer > 100) return 0;
    int index = (mixer * 30 + 50) / 100;
    if (!index) return 0;
    float x = index * (100.0f / 30);
    float music = x <= 20 ? -58 + (x - 1) * (18.0f / 19) :
                  x <= 60 ? -40 + (x - 20) * (23.0f / 40) : -17 + (x - 60) * (17.0f / 40);
    float voice = x <= 66 ? -24 + x * (8.0f / 33) : -8 + (x - 66) * (8.0f / 34);
    return powf(10, fminf(music - voice, 0) / 20);
}

#endif
