/* The title's lists of actors (actors.py): 8 bytes an entry, the actor first.
 * It goes down them several times a frame, one cold line after another: actor,
 * its parts (+0x18), its scripts' state (+4 there). Reading eight, six and four
 * entries ahead lets the lines come in while the actors before them run. What
 * is read here is what the title itself reads of the entry, under the same
 * conditions; a hint of a wrong address does nothing. */
#ifndef SANDS_ACTORS_H
#define SANDS_ACTORS_H
#if defined(__aarch64__)
#define ACTOR_SOON(va) __asm__ volatile("prfm pldl1keep, [%0]" :: "r"((const char *)g_xbox_mem_offset + (uint32_t)(va)))
#else
#define ACTOR_SOON(va) ((void)(va))
#endif
static inline __attribute__((always_inline)) uint32_t sands_actor_parts(uint32_t at)
{
    const uint32_t actor = MEM32(at);
    if (!actor || (actor & 3) == 1) return 0;
    return MEM32(actor + 4) & 0x40000 ? MEM32(actor + 0x18) : 0;
}
/* at: the entry in hand, last: the last one. */
static inline __attribute__((always_inline)) void sands_actors_ahead(uint32_t at, uint32_t last)
{
    uint32_t parts, state;
    if (at + 64 <= last) ACTOR_SOON(MEM32(at + 64));
    if (at + 48 <= last && (parts = sands_actor_parts(at + 48))) { ACTOR_SOON(parts + 4); ACTOR_SOON(parts + 0x2E); }
    if (at + 32 <= last && (parts = sands_actor_parts(at + 32)) && (state = MEM32(parts + 4))) { ACTOR_SOON(state); ACTOR_SOON(state + 0x48); }
}
#endif
