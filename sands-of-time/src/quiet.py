"""What the port writes down while it runs.

Every part counted its work and printed it every two to ten seconds: 22 MB in
two hours on the console's card (23 December). SANDS_STATS=1 still asks for all
of it. Otherwise a game leaves one line in ten seconds, [PLAY], the frames that
took long up to a limit (spike_diag.h), losses of sound, and what happens once.

The second half lets the game sleep while the console's screen is off
(sands_dark in linux.c)."""


def change(text, old, new, count=1):
    if text.count(old) != count:
        raise ValueError(f'quiet: {text.count(old)} places for {old!r}')
    return text.replace(old, new)


def bridge(text):
    """kernel_bridge.c: calls of the Xbox kernel, reads of files, waits."""
    text = change(text, '        if (now - last_summary_tick >= 2000 && g_kernel_call_count > 200) {\n',
                  '        extern int sands_verbose(void);\n'
                  '        if (now - last_summary_tick >= 2000 && g_kernel_call_count > 200 && sands_verbose()) {\n')
    text = change(text, '        if (poff)\n            fprintf(stderr, "  [READ] from=0x%08X ev=',
                  '        extern int sands_verbose(void);\n'
                  '        if (!sands_verbose()) (void)p;\n'
                  '        else if (poff)\n            fprintf(stderr, "  [READ] from=0x%08X ev=')
    return text


def layout(text):
    """xbox_memory_layout.c: the thread that takes the title's commands."""
    text = change(text, 'static void kick_report(void)\n{\n',
                  'extern int sands_verbose(void);\nstatic void kick_report(void)\n{\n    if (!sands_verbose()) return;\n')
    return text


def executor(text):
    """nv2a_pb_exec.c: the report of the executor, or one line instead."""
    return change(text, 'void nv2a_pb_exec_report(void)\n{\n', '''extern int sands_verbose(void);
static void sands_play_line(void)
{
    extern double sands_worst_frame(void);
    static uint32_t last_flips;
    static DWORD last_ms;
    DWORD now = GetTickCount();
    int heat = 0;
    FILE *f = fopen("/sys/class/thermal/thermal_zone0/temp", "r");
    if (f) { if (fscanf(f, "%d", &heat) != 1) heat = 0; fclose(f); }
    if (last_ms && now > last_ms)
        fprintf(stderr, "[PLAY] %.1f FPS over %.0f s, longest frame %.0f ms, %d C\\n",
                (s_gpu.flips - last_flips) * 1000.0 / (now - last_ms), (now - last_ms) / 1000.0, sands_worst_frame(), heat / 1000);
    last_flips = s_gpu.flips;
    last_ms = now;
}

void nv2a_pb_exec_report(void)
{
    if (!sands_verbose()) { sands_play_line(); return; }
''')


def scan(text):
    """nv2a_pb_scan.c"""
    return change(text, '        fprintf(stderr, "[PB] %u pushbuffer calls followed\\n", s_tot_calls);\n',
                  '        extern int sands_verbose(void);\n'
                  '        if (sands_verbose()) fprintf(stderr, "[PB] %u pushbuffer calls followed\\n", s_tot_calls);\n')


def halos(text):
    """nv2a_hw_d3d11.inc: lights, for comparing renderers."""
    return change(text, '    if (s_gpu.flips % 600u == 0)\n        fprintf(stderr, "[HALO-',
                  '    extern int sands_verbose(void);\n'
                  '    if (s_gpu.flips % 600u == 0 && sands_verbose())\n        fprintf(stderr, "[HALO-', 2)


def native(text):
    """nv2a_hw_native.inc: SDL's messages, the renderer's counts, every shader."""
    said = '    fprintf(stderr,"[SDL GPU] %s\\n",message); fflush(stderr);\n'
    text = change(text, said, '    extern int sands_verbose(void);\n'
                  '    if (!sands_verbose() && strstr(message, "Vulkan blocks=")) return;\n' + said)
    text = change(text, '    else if (now-last_log >= 5000) {\n',
                  '    extern int sands_verbose(void);\n    if (last_log != now && now-last_log >= 5000 && sands_verbose()) {\n')
    text = change(text, '    int log_begin = compile_id<=16 || s_ng_compact_pipelines;\n',
                  '    extern int sands_verbose(void);\n    int log_begin = sands_verbose();\n')
    # Twice a draw: the counter itself instead of the library's clock, and a
    # plain read where nothing is compared or swapped.
    text = change(text, '    QueryPerformanceCounter(&t0);\n    EnterCriticalSection(&s_hw.lock);\n    ng_boot_stage(2,"first guest resources begin (GPU vertex program)");',
                  '    t0.QuadPart = (LONGLONG)sands_mono_ns();\n    EnterCriticalSection(&s_hw.lock);\n    ng_boot_stage(2,"first guest resources begin (GPU vertex program)");')
    text = change(text, '    LeaveCriticalSection(&s_hw.lock);\n    QueryPerformanceCounter(&t1);\n    s_hw_stat_draw_ticks +=',
                  '    LeaveCriticalSection(&s_hw.lock);\n    t1.QuadPart = (LONGLONG)sands_mono_ns();\n    s_hw_stat_draw_ticks +=')
    text = change(text, 'int percent = (int)InterlockedCompareExchange(&s_render_percent,0,0);',
                  'int percent = (int)__atomic_load_n(&s_render_percent, __ATOMIC_ACQUIRE);')
    return change(text, '        if(entry->shader) fprintf(stderr,"[HW native] translated vertex:',
                  '        extern int sands_verbose(void);\n'
                  '        if(entry->shader && sands_verbose()) fprintf(stderr,"[HW native] translated vertex:')


def flips(text):
    """nv2a_direct.inc: every kind of token and draw since the start."""
    old = '    if (now.QuadPart - last.QuadPart < 5 * frequency.QuadPart) return;\n    last = now;\n'
    return change(text, old, old + '    extern int sands_verbose(void);\n    if (!sands_verbose()) return;\n')


def sound(text):
    """apu_core.c: ten seconds without a loss need no line; the thread sleeps with the screen."""
    text = change(text, '                xa2_get_stats(&queued, &dropped, &starved);\n',
                  '                xa2_get_stats(&queued, &dropped, &starved);\n'
                  '                extern int sands_verbose(void);\n'
                  '                static int lost;\n'
                  '                int tell = sands_verbose() || dropped + starved != lost;\n'
                  '                lost = dropped + starved;\n')
    text = change(text, '                fprintf(stderr, "[APU] output over %.0f s:',
                  '                if (tell) fprintf(stderr, "[APU] output over %.0f s:')
    text = change(text, '                sands_audio_report();\n', '                if (tell) sands_audio_report();\n')
    # Without the lock, or the title's threads would wait for this one.
    text = change(text, '''    int64_t now_us = qemu_clock_get_us(QEMU_CLOCK_REALTIME);

    if (s_apu_block_start_us) sands_audio_block_end(''', '''    {
        extern int sands_dark(void);
        extern uint64_t sands_dark_wait(void);
        if (sands_dark()) {
            qemu_mutex_unlock(&d->lock);
            sands_dark_wait();
            qemu_mutex_lock(&d->lock);
            s_apu_block_start_us = d->next_frame_time_us = 0;
        }
    }
    int64_t now_us = qemu_clock_get_us(QEMU_CLOCK_REALTIME);

    if (s_apu_block_start_us) sands_audio_block_end(''')
    return text


FILES = {'kernel_bridge.c': bridge, 'xbox_memory_layout.c': layout, 'nv2a_pb_exec.c': executor, 'nv2a_pb_scan.c': scan,
         'nv2a_direct.inc': flips, 'nv2a_hw_d3d11.inc': halos, 'nv2a_hw_native.inc': native, 'apu_core.c': sound}
