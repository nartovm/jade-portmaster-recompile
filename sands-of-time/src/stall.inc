/* The SDL event loop already wakes every 8 ms (about a tick on the R36S).
 * It owns the samples and does all the file, symbol and log work. */
#include "stall.h"
#include "writetrack.h"
#include <dlfcn.h>
#include <pthread.h>
#include <signal.h>
#include <ucontext.h>

extern int resot_scene_level(void);
extern int sands_stall_overlay(void);

_Atomic uint64_t sands_flip_counter;   /* ng_flip's existing SDL timestamp */
static _Atomic uint64_t s_movie, s_watched;
static uint32_t s_finished_frame;
static double s_finished_ms;

void sands_stall_movie(int on)
{
    /* Skip the interval containing the close as well as the film itself. */
    atomic_store(&s_movie, on ? UINT64_MAX : atomic_load(&sands_flip_counter));
}

/* Executor, only on long frames. Publish the exact [SPIKE] number and
 * duration before ng_flip publishes the next timestamp. */
void sands_stall_end(uint64_t start, uint32_t frame, double ms, int video)
{
    if (atomic_load(&s_watched) != start) return;
    s_finished_frame = frame;
    s_finished_ms = video || atomic_load(&s_movie) >= start ? 0 : ms;
    atomic_store(&s_watched, 0);
}

static pthread_t s_title;
static char s_stat_path[64];
static _Atomic int s_ready;
static _Atomic uintptr_t s_stack_lo, s_stack_hi;
static struct {
    _Atomic uint64_t request;
    _Atomic uint32_t title_frame;
    _Atomic uintptr_t pc, lr, saved;
} s_reply;

_Static_assert(ATOMIC_INT_LOCK_FREE == 2 && ATOMIC_LONG_LOCK_FREE == 2 && ATOMIC_LLONG_LOCK_FREE == 2,
               "signal needs lock-free words");

/* One request outstanding. Never unwind through guest pages or call a
 * library here, even if we interrupted the write fault handler itself. */
static void stall_signal(int sig, siginfo_t *info, void *context)
{
    (void)sig;
    if (info->si_code != SI_QUEUE || info->si_value.sival_ptr != &s_reply) return;
    uint64_t start = atomic_load_explicit(&s_reply.request, memory_order_acquire);
    if (!start) return;
    mcontext_t *m = &((ucontext_t *)context)->uc_mcontext;
    uintptr_t fp = m->regs[29], saved = 0;
    /* In a leaf LR is the caller. After a call it can be a return
     * within this routine, so keep the frame's saved LR too. */
    if (!(fp & 15) && fp >= m->sp && fp >= atomic_load_explicit(&s_stack_lo, memory_order_relaxed)
        && fp < atomic_load_explicit(&s_stack_hi, memory_order_relaxed))
        saved = ((const uintptr_t *)fp)[1];
    atomic_store_explicit(&s_reply.saved, saved, memory_order_relaxed);
    atomic_store_explicit(&s_reply.lr, m->regs[30], memory_order_relaxed);
    if (atomic_load(&sands_flip_counter) != start || atomic_load(&s_movie) >= start ||
        SANDS_TRACK_LOAD(&g_sands_heap_track.frame) != atomic_load(&s_reply.title_frame))
        atomic_store_explicit(&s_reply.pc, 0, memory_order_relaxed);
    else
        atomic_store_explicit(&s_reply.pc, m->pc, memory_order_relaxed);
    atomic_store_explicit(&s_reply.request, 0, memory_order_release);
}

/* game_main, on the title thread. SIGUSR2 belongs to the CPU profiler. */
void sands_stall_init(void)
{
    const char *e = getenv("SANDS_STALL");
    struct sigaction action = {0}, old;
    pthread_attr_t attr;
    sigset_t mask;
    void *base;
    size_t bytes;
    if (e && *e == '0') return;
    if (sigaction(SIGUSR1, NULL, &old) || old.sa_handler != SIG_DFL ||
        pthread_sigmask(SIG_SETMASK, NULL, &mask) || sigismember(&mask, SIGUSR1)) return;
    s_title = pthread_self();
    if (!pthread_getattr_np(s_title, &attr)) {
        if (!pthread_attr_getstack(&attr, &base, &bytes) && bytes >= 16) {
            atomic_store(&s_stack_lo, (uintptr_t)base);
            atomic_store(&s_stack_hi, (uintptr_t)base + bytes - 15);
        }
        pthread_attr_destroy(&attr);
    }
    snprintf(s_stat_path, sizeof s_stat_path, "/proc/self/task/%ld/stat", syscall(SYS_gettid));
    action.sa_sigaction = stall_signal;
    action.sa_flags = SA_SIGINFO | SA_RESTART;
    sigemptyset(&action.sa_mask);
    if (!sigaction(SIGUSR1, &action, NULL)) atomic_store(&s_ready, 1);
}

static StallStat stall_read(void)
{
    char buf[512];
    int fd = open(s_stat_path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return (StallStat){0};
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0) return (StallStat){0};
    buf[n] = 0;
    return stall_stat(buf);
}

static void stall_name(char *out, uintptr_t address)
{
    Dl_info info;
    if (!dladdr((void *)address, &info) || !info.dli_fname) {
        snprintf(out, STALL_NAME, "?+0x%" PRIxPTR, address);
        return;
    }
    const char *base = strrchr(info.dli_fname, '/');
    snprintf(out, STALL_NAME, "%.56s+0x%" PRIxPTR, base ? base + 1 : info.dli_fname,
             address - (uintptr_t)info.dli_fbase);
}

static void stall_poll(uint64_t now)
{
    static uint64_t sampling, skipped;
    static unsigned frames, sent, n;
    static int pending;
    static StallPlace samples[STALL_SAMPLES];
    static StallStat first, last, when;
    uint64_t start = atomic_load_explicit(&sands_flip_counter, memory_order_acquire);
    if (now <= start + STALL_NS && !sampling) return;

    if (pending && !atomic_load_explicit(&s_reply.request, memory_order_acquire)) {
        uintptr_t pc = atomic_load(&s_reply.pc);
        if (pc) {
            samples[n++] = (StallPlace){pc, atomic_load(&s_reply.lr), atomic_load(&s_reply.saved)};
            if (n == 1) first = when;
            last = when;
        }
        pending = 0;
    }
    if (sampling && sampling != start) {
        if (!atomic_load(&s_watched) && s_finished_ms && sampling != skipped) {
            char line[2560];
            stall_line(line, sizeof line, s_finished_frame, s_finished_ms, samples, n, first, last, stall_name);
            fprintf(stderr, "%s\n", line);
        }
        frames++;
        sampling = sent = n = pending = 0;
    }
    if (!stall_due(start, now, sent, frames) || !atomic_load(&s_ready)) return;
    if (sands_dark() || atomic_load(&s_movie) >= start || sands_stall_overlay() || !resot_scene_level())
        skipped = start;
    if (skipped == start || pending || atomic_load(&s_reply.request)) return;

    /* nv2a_direct_flip_wait advances this on the title thread. It can
     * start the next frame before the executor reaches the flip token. */
    uint32_t title = SANDS_TRACK_LOAD(&g_sands_heap_track.frame);
    if (sampling && title != atomic_load(&s_reply.title_frame)) return;

    /* Read before the signal wakes a sleeping thread. Don't queue a burst
     * for a thread stuck in the kernel. A late reply cannot cross a flip. */
    when = stall_read();
    if (!sampling) {
        atomic_store(&s_reply.title_frame, title);
        atomic_store(&s_watched, start);
        first = last = when;
    }
    if (atomic_load(&sands_flip_counter) != start || atomic_load(&s_movie) >= start) return;
    sampling = start;
    atomic_store(&s_reply.request, start);
    if (pthread_sigqueue(s_title, SIGUSR1, (union sigval){.sival_ptr = &s_reply})) {
        atomic_store(&s_reply.request, 0);
        skipped = start;
        return;
    }
    pending = 1;
    sent++;
}
