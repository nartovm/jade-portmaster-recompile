/* Included in apu_vp.c. Consume from the front by index. Before each
 * refill and on return, reproduce even the dead bytes of input[]: a run
 * of one-frame shifts leaves copies of the final stereo pair in its wake.
 * Longer skips (large pitch, including a pitch change) still move once. */
static inline void sands_compact(ResotAudioResampler *s, unsigned head)
{
    if (!head) return;
    unsigned count = s->count;
    float last[2];
    memcpy(last, s->input[head + count - 1], sizeof(last));
    if (count <= 3) {
        for (unsigned i = 0; i < count; ++i)
            memcpy(s->input[i], s->input[head + i], sizeof(last));
    } else {
        memmove(s->input, s->input + head, count * sizeof(last));
    }
    for (unsigned i = count; i < count + head; ++i)
        memcpy(s->input[i], last, sizeof(last));
}

static inline void sands_interpolate(float dst[2], const float a[2], const float b[2],
                                     float fraction)
{
    for (unsigned ch = 0; ch < 2; ++ch)
        dst[ch] = a[ch] + fraction * (b[ch] - a[ch]);
}

static int sands_resample(ResotAudioResampler *s, float out[][2], int frames,
                          double ratio, ResotAudioRead read, void *ctx)
{
    if (!(ratio > 0.0) || !isfinite(ratio)) return -1;
    double step = 1.0 / ratio;
    if (!isfinite(step)) return -1;

    bool stalled = false;
    unsigned head = 0;
    int n = 0;
    while (n < frames) {
        if (s->phase >= 1.0 && s->count) {
            if (s->phase < 2.0) {
                ++head;
                --s->count;
                s->phase -= 1.0;
            } else {
                sands_compact(s, head);
                head = 0;
                unsigned skip = s->phase >= s->count ? s->count : (unsigned)s->phase;
                s->count -= skip;
                s->phase -= skip;
                memmove(s->input, s->input + skip, s->count * sizeof(s->input[0]));
            }
        }
        if (s->phase < 1.0 && s->count && (s->count >= 2 || s->ended || stalled)) {
            /* Exact phase sequences 0,0,... and 0,1/2,0,1/2,...
             * Only use a complete run with lookahead already available.
             * Keep the interpolation even for fraction zero (signed zero).
             * The final +step leaves phase 1, with one skip still pending. */
            unsigned left = frames - n;
            if (s->phase == 0.0 && step == 1.0 && s->count > left) {
                for (unsigned i = 0; i < left; ++i)
                    for (int c = 0; c < 2; ++c) {
                        float x = s->input[head+i][c];
                        out[n+i][c] = x + 0.0f * (s->input[head+i+1][c] - x);
                    }
                head += left - 1;
                s->count -= left - 1;
                s->phase = 1.0;
                n = frames;
                break;
            }
            if (s->phase == 0.0 && step == 0.5 && !(left & 1) && s->count > left/2) {
                for (unsigned i = 0; i < left/2; ++i)
                    for (int c = 0; c < 2; ++c) {
                        float x = s->input[head+i][c];
                        float delta = s->input[head+i+1][c] - x;
                        out[n+2*i][c] = x + 0.0f * delta;
                        out[n+2*i+1][c] = x + 0.5f * delta;
                    }
                head += left/2 - 1;
                s->count -= left/2 - 1;
                s->phase = 1.0;
                n = frames;
                break;
            }
            /* Stay in registers while both interpolation samples exist.
             * Leave the last step unconsumed, even at a block boundary. */
            unsigned end = head + s->count;
            double phase = s->phase;
            /* With both operands below 1 their sum cannot round to 2.
             * Check lookahead once for a whole VP frame. Each of at most
             * 31 additions errs by at most 2^-52, subtracting 1 is exact,
             * and the two operations estimating the last position each
             * err by at most 2^-48. Keep a wider margin at the boundary.
             * Only the check uses the estimate, never the phase itself. */
            if (step < 1.0 && left <= 32 &&
                phase + (left - 1) * step < s->count - 1.0 - 0x1p-44) {
                do {
                    if (phase >= 1.0) {
                        ++head;
                        phase -= 1.0;
                    }
                    const float (*pair)[2] = s->input + head;
                    sands_interpolate(out[n], pair[0], pair[1], (float)phase);
                    phase += step;
                } while (++n < frames);
                s->phase = phase;
                s->count = end - head;
                break;
            }
            do {
                unsigned next = head + (head + 1 < end);
                sands_interpolate(out[n], s->input[head], s->input[next], (float)phase);
                ++n;
                phase += step;
                if (n == frames || phase >= 2.0) break;
                if (phase >= 1.0) {
                    ++head;
                    phase -= 1.0;
                }
            } while (head + 1 < end);
            s->phase = phase;
            s->count = end - head;
            continue;
        }

        sands_compact(s, head);
        head = 0;
        if (s->ended || stalled) return n ? n : (s->ended ? 0 : -1);
        /* Same demand, same reads and notifications as apu_resample.h. */
        double demand = ceil(s->phase + (frames - n - 1) * step) + 2;
        int room = RESOT_AUDIO_INPUT_FRAMES - (int)s->count;
        int wanted = demand >= RESOT_AUDIO_INPUT_FRAMES ? room : (int)demand - (int)s->count;
        if (wanted > room) wanted = room;
        if (wanted < 1) wanted = 1;
        bool ended = false;
        int count = read(ctx, s->input + s->count, wanted, &ended);
        s->ended = ended;
        if (count > 0) s->count += (unsigned)count;
        else stalled = true;
    }
    sands_compact(s, head);
    return n;
}
