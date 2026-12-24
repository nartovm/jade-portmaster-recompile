/* The state commands of a recorded pushbuffer, worked out once.
 *
 * A recorded mesh sets its whole material before its draws: about 75 command
 * words, most of them the register combiners, the same on every frame, and
 * then up to a hundred empty commands that fill the buffer. The executor took
 * every one of them through the command switch: on map 3101 209 lists a frame,
 * 170 ns a word (23 December). Here the commands between two draws become the
 * values they end in: pieces of neighbouring words of the state, each word
 * once, and without the ones an earlier part of the same list has set. */
#ifndef SANDS_PB_STATE_H
#define SANDS_PB_STATE_H
#include <stdint.h>

typedef uint32_t __attribute__((__may_alias__)) SandsWord;   /* the state has floats too */

enum { SANDS_PB_WORDS = 512 };              /* of the state, at most */
typedef struct {
    uint64_t has[SANDS_PB_WORDS / 64];
    uint32_t value[SANDS_PB_WORDS];
} SandsPbState;

static inline void sands_pb_set(SandsPbState *s, uint32_t at, uint32_t value)
{
    s->has[at / 64] |= 1ull << at % 64;
    s->value[at] = value;
}

static inline int sands_pb_has(const SandsPbState *s, uint32_t at)
{
    return (int)(s->has[at / 64] >> at % 64 & 1);
}

/* Leaves in `s` only what `known` does not hold yet, and adds that to `known`. */
static inline void sands_pb_news(SandsPbState *s, SandsPbState *known)
{
    for (uint32_t k = 0; k < SANDS_PB_WORDS / 64; k++)
        for (uint64_t left = s->has[k]; left; left &= left - 1) {
            const uint32_t at = k * 64 + (uint32_t)__builtin_ctzll(left);
            if (sands_pb_has(known, at) && known->value[at] == s->value[at]) s->has[k] &= ~(1ull << at % 64);
            else sands_pb_set(known, at, s->value[at]);
        }
}

/* The pieces, in order: a word with the first place and, from bit 16 on, the
 * number of values, then the values. Returns their length; `out` may be NULL.
 * No piece crosses `edge`, where the next part of the state begins. */
static inline uint32_t sands_pb_pieces(const SandsPbState *s, uint32_t edge, uint32_t *out)
{
    uint32_t n = 0, head = 0, next = SANDS_PB_WORDS;
    for (uint32_t k = 0; k < SANDS_PB_WORDS / 64; k++)
        for (uint64_t left = s->has[k]; left; left &= left - 1) {
            const uint32_t at = k * 64 + (uint32_t)__builtin_ctzll(left);
            if (at != next || at == edge) {
                head = n++;
                if (out) out[head] = at;
            }
            if (out) { out[head] += 1u << 16; out[n] = s->value[at]; }
            n++;
            next = at + 1;
        }
    return n;
}
#endif
