/* What the title counts in frames.
 *
 * On the Xbox a frame of play was always 1/30 s, and some of its code relies on
 * it. Here a frame is as long as it took, so the port says how many of the
 * console's frames this one stands for:
 *   - animated sprites, flames above all, change their picture when a counter is
 *     found to be full, and look at it once a frame: above 30 frames a second they
 *     burned too fast, below too slowly;
 *   - ropes and chains lose a share of their speed once a frame, and the pull on
 *     their end and the push of the prince last a frame; they also never move by
 *     more than 1/30 s at a time, so below 30 frames a second they hung in treacle;
 *   - water loses 3 % of its motion at every step and takes a step a frame: above 30
 *     frames a second its waves died at once.
 * SANDS_PACE=0: as the title does it. The addresses come from pace.py. */
#include <math.h>
uint32_t g_sands_ticks = 1;                 /* frames of the console that began in this frame */
static float s_pace = 1.0f, s_pace_sum, s_pace_gain;
static float s_pace_rope = 1.0f, s_pace_went = 1.0f;    /* frames of the console in a step of the ropes, now and in the last frame */
static int s_pace_off = -1, s_pace_steps = 1;           /* steps of the ropes in this frame */

extern void PACE_CLOCK_GEN(void);
void PACE_CLOCK(void)
{
    float frames;
    PACE_CLOCK_GEN();
    if (s_pace_off < 0) { const char *e = getenv("SANDS_PACE"); s_pace_off = e && *e == '0'; }
    if (s_pace_off) return;
    frames = GMEMF(PACE_REAL) * 30.0f;       /* before slow motion */
    if (!(frames > 0.0f)) frames = 0.0f;
    if (frames > 5.0f) frames = 5.0f;
    s_pace = frames > 0.05f ? frames : 0.05f;
    s_pace_sum += frames;
    g_sands_ticks = (uint32_t)(s_pace_sum + 0.02f);
    s_pace_sum -= (float)g_sands_ticks;
    s_pace_went = s_pace_rope;
    for (s_pace_steps = 1; s_pace_steps < 3 && s_pace / (float)s_pace_steps > 1.05f; ) s_pace_steps++;
    s_pace_rope = s_pace / (float)s_pace_steps;
    if (s_pace_rope > 1.0f) s_pace_rope = 1.0f;
}

/* The counter of a sprite runs in 1/120 s: the time of the object, slow motion
 * included, in this frame, for one frame of the console. */
void sands_sprite_time(float seconds) { s_pace_gain = 120.0f * fabsf(seconds) / s_pace; }

/* A sprite of an emitter: +0 bits 8..14 the picture, 15 going back, 16..23 the
 * counter. Kinds: 4 there and back, 2 any picture, 1 round and round. */
void sands_sprite(uint32_t at, uint32_t kind, uint32_t pictures, uint32_t delay)
{
    static uint32_t dice = 0x2545F491u;
    uint32_t word = GMEM32(at), n = g_sands_ticks;
    const float gain = s_pace_off > 0 ? s_pace_gain * s_pace : s_pace_gain;
    for (; n; n--) {
        const uint32_t count = word >> 16 & 0xFFu;
        int picture = (int)(word >> 8 & 0x7Fu);
        if (count < delay) {
            word = (word & 0xFF00FFFFu) | ((uint32_t)((float)count + gain) & 0xFFu) << 16;
            continue;
        }
        word &= 0xFF0080FFu;
        if (kind & 4u) {
            if (word & 0x8000u) {
                if (--picture < 0) { picture = 1; word &= ~0x8000u; }
            } else if (++picture >= (int)pictures) { picture = (int)pictures - 2; word |= 0x8000u; }
        } else if (kind & 2u) {
            dice = dice * 1664525u + 1013904223u;
            picture = (int)((dice >> 16) * (pictures - 1u) >> 16);
        } else if (++picture >= (int)pictures) picture = kind & 1u ? 0 : (int)pictures - 1;
        word |= (uint32_t)(picture & 0x7F) << 8;
    }
    GMEM32(at) = word;
}

/* The ropes. A point: +0 its kind, +4 its place or +8 the object that has it, +0x1C
 * where it was. It goes on by as much as it went last time, whatever the time. */
static void pace_rope_went(uint32_t rope, float ratio)
{
    const uint32_t count = GMEM32(rope + PACE_ROPE_COUNT);
    uint32_t point = GMEM32(rope + PACE_ROPE_COUNT + 4u), i, k;
    if (count > 512u || !point) return;
    for (i = 0; i < count; i++, point += 0x38u) {
        const uint32_t kind = GMEM32(point);
        uint32_t place = point + 4u;
        if (kind == 1u) continue;
        if (kind != 8u && kind != 4u) {
            const uint32_t object = GMEM32(point + 8u);
            if (!object || !GMEM32(object + 0xCu)) continue;
            place = GMEM32(object + 0xCu) + 0x30u;
        }
        for (k = 0; k < 12u; k += 4u) {
            const float now = GMEMF(place + k);
            GMEMF(point + 0x1Cu + k) = now - (now - GMEMF(point + 0x1Cu + k)) * ratio;
        }
    }
}

extern void PACE_ROPE_GEN(void);
void PACE_ROPE(void)
{
    const uint32_t stack = g_esp, object = GMEM32(g_esp + 4u), rope = GMEM32(object + PACE_ROPE_AT);
    const float whole = GMEMF(PACE_STEP), pull = GMEMF(PACE_PULL);
    float lost, ratio;
    GuestRegs saved;
    const int steps = s_pace_steps;
    int i;
    if (s_pace_off || !rope || GMEM32(object + 4u) & 0x10000000u || !(whole > 0.0f)) { PACE_ROPE_GEN(); return; }
    lost = GMEMF(rope + 0x20u);
    ratio = s_pace_rope / s_pace_went;
    regs_save(&saved);
    if (fabsf(ratio - 1.0f) > 0.02f) pace_rope_went(rope, ratio);
    for (i = 0; i < steps; i++) {
        if (i) { regs_load(&saved); g_esp = stack; GMEM32(stack + 4u) = object; }      /* it keeps the seconds where its argument was */
        if (lost > 0.0f && lost < 1.0f) GMEMF(rope + 0x20u) = 1.0f - powf(1.0f - lost, s_pace_rope);
        GMEMF(PACE_PULL) = pull / s_pace_rope;
        GMEMF(PACE_STEP) = whole / (float)steps;
        PACE_ROPE_GEN();
        GMEMF(rope + 0x20u) = lost;
        GMEMF(PACE_PULL) = pull;
        GMEMF(PACE_STEP) = whole;
    }
}

/* The prince sets a rope swinging: a force for one step. */
extern void PACE_PUSH_GEN(void);
void PACE_PUSH(void)
{
    const uint32_t push = PACE_PUSH_AT;
    float was[3];
    int k;
    if (s_pace_off || !push) { PACE_PUSH_GEN(); return; }
    for (k = 0; k < 3; k++) { was[k] = GMEMF(push + 4u * k); GMEMF(push + 4u * k) = was[k] / s_pace_rope; }
    PACE_PUSH_GEN();
    for (k = 0; k < 3; k++) GMEMF(push + 4u * k) = was[k];
}

/* A patch of water (esi): a step for a frame of the console, of its 1/30 s. */
extern void PACE_WATER_GEN(void);
void PACE_WATER(void)
{
    const float step = GMEMF(PACE_WATER_STEP);
    if (s_pace_off) { PACE_WATER_GEN(); return; }
    if (!g_sands_ticks) { g_eax = 0; g_esp += 4; return; }
    GMEMF(PACE_WATER_STEP) = 0.033333998f;
    PACE_WATER_GEN();
    GMEMF(PACE_WATER_STEP) = step;
}
