/* The volume boost: linear below the knee, soft above it, never clipping. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "audio_gain.h"

int main(void)
{
    static const int gains[] = {0, 100, 200, 250, 400, SANDS_AUDIO_GAIN_MAX};
    static int16_t in[65536], out[65536];
    for (int i = 0; i < 65536; i++) in[i] = (int16_t)(i - 32768);

    for (unsigned g = 0; g < sizeof gains / sizeof *gains; g++) {
        const int percent = gains[g];
        sands_audio_boost(out, in, 65536, percent);
        if (percent == 100) { assert(!memcmp(in, out, sizeof in)); continue; }
        for (int i = 0; i < 65536; i++) {
            const int x = in[i], y = out[i], linear = x * percent / 100;
            assert(y >= -SANDS_AUDIO_FULL && y <= SANDS_AUDIO_FULL);
            if (abs(linear) <= SANDS_AUDIO_KNEE) assert(y == linear);
            else assert(abs(y) >= SANDS_AUDIO_KNEE && abs(y) <= abs(linear) && (y < 0) == (x < 0));
            if (i) {   /* monotonic, and no step larger than the gain itself */
                assert(y >= out[i - 1]);
                assert(y - out[i - 1] <= percent / 100 + 1);
            }
            if (i && x > 0) assert(out[32768 - x] == -y);
        }
    }

    /* The measured mix at the default gain stays in the linear part. */
    assert(sands_audio_limit(6077 * SANDS_AUDIO_GAIN_DEFAULT / 100) == 15192);
    /* A full-scale sample stays below full scale at the default gain. */
    assert(sands_audio_limit(32767 * SANDS_AUDIO_GAIN_DEFAULT / 100) < SANDS_AUDIO_FULL);

    assert(sands_audio_gain_parse("2.5", 1) == 250);
    assert(sands_audio_gain_parse("1", 7) == 100);
    assert(sands_audio_gain_parse("0", 7) == 0);
    assert(sands_audio_gain_parse("8", 7) == 800);
    assert(sands_audio_gain_parse("250", 7) == 7);
    assert(sands_audio_gain_parse("-1", 7) == 7);
    assert(sands_audio_gain_parse("2x", 7) == 7);
    assert(sands_audio_gain_parse("nan", 7) == 7);
    assert(sands_audio_gain_parse("", 7) == 7);
    assert(sands_audio_gain_parse(NULL, 7) == 7);
    puts("audio gain: passthrough, linear range, soft knee and parsing OK");
    return 0;
}
