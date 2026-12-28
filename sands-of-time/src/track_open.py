"""Pages opened behind the back of writetrack.h (26 December).

A texture whose pages are closed for writing is not read again. Two places
opened such pages with a bare VirtualProtect and left them noted as closed:
the contiguous allocator when it hands out a freed block, and
MmSetAddressProtect, which Direct3D calls on every texture it has filled. What
the title wrote next was never noticed. After a change of map in Warrior Within
(125_VegGoal to 085_SacrificeRoom) three textures of the old map stayed on the
new one: the fingerprints of the port and of guest memory differed, the clock of
the tracker stood at 0 and /proc/PID/maps showed the pages rw.

Vertices and index lists are watched by the same tracker."""


def once(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f'track_open: {text.count(old)} times {old[:70]!r}')
    return text.replace(old, new)


def layout(text):
    """xbox_ContiguousAlloc in xbox_memory_layout.c. Nothing may close a page between the opening and the last store."""
    return once(text, '''    if (reclaim) {
        DWORD old;
        VirtualProtect((void *)((uintptr_t)result + g_memory_offset), size,
                       PAGE_READWRITE, &old);
    }
    memset((void *)((uintptr_t)result + g_memory_offset), 0, size);
''', '''    sands_track_io_begin(&g_sands_track, (void *)((uintptr_t)result + g_memory_offset), size); /* Sands: track_open.py */
    if (reclaim) {
        DWORD old;
        VirtualProtect((void *)((uintptr_t)result + g_memory_offset), size,
                       PAGE_READWRITE, &old);
    }
    memset((void *)((uintptr_t)result + g_memory_offset), 0, size);
    sands_track_io_end(&g_sands_track);
''')


def bridge(text):
    """kernel_bridge.c, after direct.protect."""
    text = once(text, '''    xbox_MmSetAddressProtect(XBOX_TO_NATIVE(addr), size, prot);
''', '''    /* Sands (track_open.py): contiguous pages are always writable or closed by writetrack.h,
     * which has to know when one is opened. Nothing is left to do for them. */
    if (addr - XBOX_CONTIG_BASE < SANDS_TRACK_BYTES) { g_eax = 0; return; }
    xbox_MmSetAddressProtect(XBOX_TO_NATIVE(addr), size, prot);
''')
    # The same for NtProtectVirtualMemory: no page may close before its protection is set.
    text = once(text, '''    sands_track_io_begin(&g_sands_track, XBOX_TO_NATIVE(base_va), size);
    sands_track_io_end(&g_sands_track);
    sands_track_io_begin(&g_sands_heap_track, XBOX_TO_NATIVE(base_va), size);
    sands_track_io_end(&g_sands_heap_track);
    if (VirtualProtect(XBOX_TO_NATIVE(base_va), size, (DWORD)new_prot, &old)) {
''', '''    int done;
    sands_track_io_begin(&g_sands_track, XBOX_TO_NATIVE(base_va), size);
    sands_track_io_begin(&g_sands_heap_track, XBOX_TO_NATIVE(base_va), size);
    done = VirtualProtect(XBOX_TO_NATIVE(base_va), size, (DWORD)new_prot, &old);
    sands_track_io_end(&g_sands_heap_track);
    sands_track_io_end(&g_sands_track);
    if (done) {
''')
    return text
