/* The last 64 KB of the guest's 4 GB lie below its first byte once more, and
 * the first 64 KB above its last byte. guest_addr.cpp adds field offsets to a
 * host address, which does not wrap at 32 bits: a field of an object at a
 * wrapped address (a list link of 0, less 0x4C) must reach the same bytes. */
#ifndef SANDS_GUEST_EDGES_H
#define SANDS_GUEST_EDGES_H

enum { SANDS_EDGE = 0x10000 };

/* base: guest address 0; ram: its mapping from guest address 0; top: whether
 * the guest has memory at 0xFFFF0000. The edges must be reserved. */
static int sands_guest_edges(uint8_t *base, HANDLE ram, int top)
{
    uint8_t *end = base + 0x100000000ull;
    HANDLE rom;
    if (!MapViewOfFileEx(ram, FILE_MAP_ALL_ACCESS, 0, 0, SANDS_EDGE, end)) return 0;
    if (!top) return 1; /* faults in both places */
    rom = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, SANDS_EDGE, NULL);
    return rom && MapViewOfFileEx(rom, FILE_MAP_ALL_ACCESS, 0, 0, SANDS_EDGE, end - SANDS_EDGE) &&
           MapViewOfFileEx(rom, FILE_MAP_ALL_ACCESS, 0, 0, SANDS_EDGE, base - SANDS_EDGE);
}
#endif
