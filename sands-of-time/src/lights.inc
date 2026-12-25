/* The lights of a drawn object: sub_003080C0. The title walks all the lights of
 * the world for every object it draws and reads each from four scattered
 * places. Those fields are gathered once a frame, side by side. A light that
 * does not reach the object is left out by the title's own test (same
 * arithmetic, same order), and its code gets the list of the few others, which
 * lies in the gap between the thread data and the stack.
 *
 * eax: the list, +4 its length, +8 the lights. cdecl: object, the lights found,
 * their weights, their number, a mask of kinds to pass over, two more.
 * SANDS_LIGHTS=0 leaves it to the title, 2 runs both and compares. */
#ifdef LIGHTS_TEST
#define LIGHT_MEM(va) ((void *)(g_xbox_mem_offset + (uint32_t)(va)))
#else
#define LIGHT_MEM(va) sands_hook_ptr((uint32_t)(va))
#endif
#define L32(va) (*(uint32_t *)LIGHT_MEM(va))
#define LF(va) (*(float *)LIGHT_MEM(va))
enum { LIGHTS_MOST = 256, LIGHTS_TEMP = 0x00778000, LIGHTS_CLOCK = 0x007654D8, LIGHTS_LAST = 0x0074A538, LIGHTS_ALL = 0x00758E88 };
typedef struct { uint32_t light, data, flags; float at[3], reach; uint32_t unused; } RoomLight;
typedef struct { uint32_t list, count, array, frame; RoomLight of[LIGHTS_MOST]; } RoomLights;

static const RoomLights *room_lights(uint32_t list)
{
    static RoomLights rooms[4];
    static unsigned next;
    const uint32_t count = L32(list + 4), array = L32(list + 8), frame = L32(LIGHTS_CLOCK);
    RoomLights *r = NULL;
    if (!count || count > LIGHTS_MOST) return NULL;
    for (unsigned i = 0; i < 4; i++) if (rooms[i].list == list) r = &rooms[i];
    if (r && r->count == count && r->array == array && r->frame == frame) return r;
    if (!r) r = &rooms[next++ & 3];
    r->list = list; r->count = count; r->array = array; r->frame = frame;
    for (uint32_t i = 0; i < count; i++) {
        RoomLight *l = &r->of[i];
        const uint32_t o = L32(array + i * 4), d = L32(L32(o + 0x18) + 0x10), m = L32(o + 0x0C);
        l->light = o; l->data = d; l->flags = L32(d + 8); l->reach = LF(d + 0x14);
        l->at[0] = LF(m + 0x30); l->at[1] = LF(m + 0x34); l->at[2] = LF(m + 0x38);
    }
    return r;
}

/* sub_0007C050 for the light's place seen from the object: 0, the box is out of its reach. */
static inline __attribute__((always_inline)) int light_reaches(const RoomLight *l, const float *at, const float *box)
{
    for (int i = 0; i < 3; i++) {
        const float x = l->at[i] - at[i], low = box[i], high = box[3 + i];
        if (x > high) { if (x - high > l->reach) return 0; }
        else if (low > x && low - x > l->reach) return 0;
    }
    return 1;
}

extern void sub_003080C0_gen(void);
static void lights_few(uint32_t list, const RoomLights *r)
{
    const uint32_t obj = L32(g_esp + 4), mask = L32(g_esp + 20), bound = L32(obj + 0x10), m = L32(obj + 0x0C);
    const int all = *(uint8_t *)LIGHT_MEM(LIGHTS_ALL) == 0;
    float at[3], box[6];
    uint32_t n = 0;
    if (bound) { memcpy(at, LIGHT_MEM(m + 0x30), sizeof at); memcpy(box, LIGHT_MEM(bound), sizeof box); }
    for (uint32_t i = 0; i < r->count; i++) {
        const RoomLight *l = &r->of[i];
        const uint32_t kind = l->flags & 15u;
        if ((1u << (l->flags >> 24 & 31u)) & 0xFFu & mask) continue;
        if (bound && kind == 0 && !light_reaches(l, at, box)) continue;
        if ((kind == 1 || (kind == 0 && (l->flags & 0x2000u))) && !all && !(l->flags & 0x8000u)) continue;
        L32(LIGHTS_TEMP + 0x20 + n++ * 4) = l->light;
    }
    L32(LIGHTS_TEMP) = L32(list);
    L32(LIGHTS_TEMP + 4) = n;
    L32(LIGHTS_TEMP + 8) = LIGHTS_TEMP + 0x20;
    g_eax = LIGHTS_TEMP;
    sub_003080C0_gen();
    L32(LIGHTS_LAST) = r->of[r->count - 1].data;        /* where the title leaves the last light it looked at */
}

void sub_003080C0(void)
{
    static int mode = -1;
    const uint32_t list = g_eax;
    const RoomLights *r;
    if (mode < 0) { const char *e = getenv("SANDS_LIGHTS"); mode = e && *e ? atoi(e) : 1; }
    if (!mode || !(r = room_lights(list))) { sub_003080C0_gen(); return; }
    if (mode == 2) {
        static uint32_t calls, bad;
        const uint32_t sp = g_esp, to = L32(sp + 8), weights = L32(sp + 12), number = L32(sp + 16);
        uint32_t had[32], heavy[32], n, last, i;
        sub_003080C0_gen();
        n = L32(number); last = L32(LIGHTS_LAST);
        for (i = 0; i < n && i < 32; i++) { had[i] = L32(to + i * 4); heavy[i] = L32(weights + i * 4); }
        g_esp = sp;
        lights_few(list, r);
        for (i = 0; i < n && i < 32; i++) if (had[i] != L32(to + i * 4) || heavy[i] != L32(weights + i * 4)) break;
        if ((n != L32(number) || i < n || last != L32(LIGHTS_LAST)) && bad++ < 20)
            fprintf(stderr, "[LIGHTS] differs: %u lights of %u, now %u, first at %u\n", n, r->count, L32(number), i);
        if (++calls == 1000u || !(calls % 20000u)) fprintf(stderr, "[LIGHTS] %u calls compared, %u differ, %u lights in the room, %u taken\n", calls, bad, r->count, n);
        return;
    }
    lights_few(list, r);
}
