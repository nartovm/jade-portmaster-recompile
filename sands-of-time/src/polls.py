"""Threads that only look whether something is due, and how often they look.

On the heaviest rooms they took a tenth of all the processor time, nearly all
of it for waking up: the thread of timers and the title's sound thread 900
times a second each, the window's events 250 times. The first now sleeps until
something is due (timer_wait.h), the second looks every 4 ms (polls.inc), the
third every 8 ms."""

import re


def change(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f'polls: {text.count(old)} places for {old!r}')
    return text.replace(old, new)


def timers(text):
    """kernel_bridge.c."""
    text = change(text, 'static PendingDpc g_dpc_queue[XBOX_MAX_PENDING_DPC];\n',
                  'static PendingDpc g_dpc_queue[XBOX_MAX_PENDING_DPC];\n'
                  '#include "timer_wait.h"\nstatic SandsTimerWait s_timer_wait;   /* Sands */\n')
    text = change(text, '    InterlockedIncrement(&g_dpc_diag[0]);\n    LeaveCriticalSection(&g_dpc_lock);\n    g_eax = 1;\n',
                  '    InterlockedIncrement(&g_dpc_diag[0]);\n    LeaveCriticalSection(&g_dpc_lock);\n'
                  '    sands_timer_tell(&s_timer_wait, 0);\n    g_eax = 1;\n')
    # The deadline of the vertical blank, for the sleep.
    a = text.index('static void kernel_vblank_tick(void)\n{')
    b = text.index('/* RE-SoT: the uniprocessor dispatch lock', a)
    body = change(text[a:b], '    static LARGE_INTEGER freq, next;\n', '')
    body = re.sub(r'\bnext\b(?=\.QuadPart|\))', 's_vblank_next', body)
    body = re.sub(r'\bfreq\b(?=\.QuadPart|\))', 's_vblank_freq', body)
    if body.count('s_vblank_next') != 5 or body.count('s_vblank_freq') != 4:
        raise ValueError('polls: unexpected kernel_vblank_tick')
    text = text[:a] + 'static LARGE_INTEGER s_vblank_freq, s_vblank_next;\n' + body + text[b:]
    text = change(text, 'static DWORD WINAPI kernel_timer_thread(LPVOID unused)\n{\n', '''/* Sands: ns until something is due. `deferred`: the title was at raised IRQL,
 * so what is due has to wait a little. */
static int64_t kernel_timer_left(int deferred)
{
    int64_t left = SANDS_TIMER_MOST, now;
    if (deferred || g_dpc_head != g_dpc_tail) return 1000000;
    if (s_vblank_freq.QuadPart) {
        LARGE_INTEGER count;
        QueryPerformanceCounter(&count);
        left = (int64_t)((double)(s_vblank_next.QuadPart - count.QuadPart) * 1e9 / (double)s_vblank_freq.QuadPart);
    }
    EnterCriticalSection(&g_timer_lock);
    now = sands_timer_now();
    for (int i = 0; i < XBOX_MAX_TIMERS; i++)
        if (g_timers[i].timer_va && g_timers[i].due_ms * 1000000 - now < left) left = g_timers[i].due_ms * 1000000 - now;
    LeaveCriticalSection(&g_timer_lock);
    return left;
}

static DWORD WINAPI kernel_timer_thread(LPVOID unused)
{
    int64_t left = 0;
    uint32_t seen = 0;
''')
    text = change(text, '        Sleep(1);              /* RE-SoT: was 10; the vblank clock needs 1 ms */\n',
                  '        sands_timer_sleep(&s_timer_wait, seen, left);\n        seen = sands_timer_awake(&s_timer_wait);\n')
    text = change(text, '        LeaveCriticalSection(&g_timer_lock); /* RE-SoT */\n        if (disp == 1)\n            xbox_DispatchLeave();\n',
                  '        LeaveCriticalSection(&g_timer_lock); /* RE-SoT */\n        if (disp == 1)\n            xbox_DispatchLeave();\n'
                  '        left = kernel_timer_left(!disp);\n')
    text = change(text, '        g_timers[free_slot].period_ms = period_ms;\n    }\n    LeaveCriticalSection(&g_timer_lock);\n',
                  '        g_timers[free_slot].period_ms = period_ms;\n    }\n    LeaveCriticalSection(&g_timer_lock);\n'
                  '    if (free_slot >= 0) sands_timer_tell(&s_timer_wait, ((long long)GetTickCount64() + delay_ms) * 1000000);\n')
    return text
