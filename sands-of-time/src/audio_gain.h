/* Output volume boost for the APU mix.
 *
 * The game's mix is quiet on the handheld: 10 s peaks of 425..6077 of 32767
 * (median 3038, wave I play log), with the system volume at 20%. The samples
 * handed to the sound card are multiplied by a gain, and whatever would pass
 * 3/4 of full scale is bent towards full scale instead of clipping. No state
 * and no look-ahead: no added latency, no pumping, the block timing is
 * untouched. SANDS_AUDIO_GAIN=2.5 (a multiplier, 0..8) or [Audio]
 * GainPercent=250 in resot-options.ini; 1 / 100 passes the mix through.
 */
#ifndef SANDS_AUDIO_GAIN_H
#define SANDS_AUDIO_GAIN_H

#include <stdint.h>
#include <stdlib.h>

#define SANDS_AUDIO_GAIN_DEFAULT 250   /* percent: +8 dB */
#define SANDS_AUDIO_GAIN_MAX 800
#define SANDS_AUDIO_KNEE 24576
#define SANDS_AUDIO_FULL 32767

/* A multiplier such as "2.5" as percent; anything else gives the fallback. */
static inline int sands_audio_gain_parse(const char *text, int fallback)
{
    char *end;
    double value;
    if (!text || !*text) return fallback;
    value = strtod(text, &end);
    if (end == text || *end || !(value >= 0.0 && value <= SANDS_AUDIO_GAIN_MAX / 100.0)) return fallback;
    return (int)(value * 100.0 + 0.5);
}

/* Linear up to the knee; above it T + S*e/(e+S), which starts with slope 1
 * and only approaches T + S = full scale. */
static inline int16_t sands_audio_limit(int32_t v)
{
    int32_t a = v < 0 ? -v : v;
    if (a > SANDS_AUDIO_KNEE) {
        const int64_t span = SANDS_AUDIO_FULL - SANDS_AUDIO_KNEE, over = a - SANDS_AUDIO_KNEE;
        a = SANDS_AUDIO_KNEE + (int32_t)(span * over / (over + span));
    }
    return (int16_t)(v < 0 ? -a : a);
}

static inline void sands_audio_boost(int16_t *dst, const int16_t *src, int count, int percent)
{
    int i;
    if (percent == 100) {
        for (i = 0; i < count; i++) dst[i] = src[i];
        return;
    }
    for (i = 0; i < count; i++) dst[i] = sands_audio_limit(src[i] * percent / 100);
}

#endif
