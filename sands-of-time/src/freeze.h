/* The event thread can still report a frame that never reaches ng_flip.
 * Use its existing clock and the flip stamp even after [STALL] stops sampling. */
#ifndef SANDS_FREEZE_H
#define SANDS_FREEZE_H
#include "stall.h"
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>

#define FREEZE_NS 5000000000ull

typedef struct { uint64_t paused, reported; } SandsFreeze;

static int freeze_due(SandsFreeze *watch, uint64_t now, uint64_t flip, int playing)
{
    /* A loading movie may itself last several seconds without a flip. */
    if (!playing) { watch->paused = UINT64_MAX; return 0; }
    if (watch->paused == UINT64_MAX) watch->paused = now;
    uint64_t start = flip > watch->paused ? flip : watch->paused;
    if (!start || start == watch->reported || now < start + FREEZE_NS) return 0;
    watch->reported = start;
    return 1;
}

/* The thread may have moved or exited by the time we read its stack.
 * Ask the kernel to copy the word so an unmapped address cannot fault us. */
static int freeze_read(void *out, const void *at, size_t bytes)
{
    int fd = open("/proc/self/mem", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    ssize_t n = pread(fd, out, bytes, (off_t)(uintptr_t)at);
    close(fd);
    return n == (ssize_t)bytes;
}

/* Only one request at a time. A blocked signal may arrive after the next
 * request, so claim its number before touching the shared reply. */
static _Atomic unsigned freeze_request;
static _Atomic uintptr_t freeze_pc, freeze_lr, freeze_fp, freeze_sp;
_Static_assert(ATOMIC_INT_LOCK_FREE == 2 && ATOMIC_LONG_LOCK_FREE == 2, "signal needs lock-free words");

static void freeze_signal(int sig, siginfo_t *info, void *ctx)
{
    (void)sig;
    if (info->si_code != SI_QUEUE) return;
    unsigned id = info->si_value.sival_int;
    if (!id || id == UINT32_MAX || !atomic_compare_exchange_strong(&freeze_request, &id, UINT32_MAX)) return;
    mcontext_t *m = &((ucontext_t *)ctx)->uc_mcontext;
#if defined(__aarch64__)
    freeze_pc = m->pc;
    freeze_lr = m->regs[30];
    freeze_fp = m->regs[29];
    freeze_sp = m->sp;
#elif defined(__x86_64__)
    freeze_pc = m->gregs[REG_RIP];
    freeze_fp = m->gregs[REG_RBP];
    freeze_sp = m->gregs[REG_RSP];
#endif
    atomic_store(&freeze_request, 0);
}

/* Leave both profiler signals alone. Keep the handler for late deliveries. */
static int freeze_install(void)
{
    struct sigaction action = {0}, old;
    int sig = SIGRTMAX;
    if (sigaction(sig, NULL, &old)) return 0;
    if (old.sa_handler != SIG_DFL)
        return (old.sa_flags & SA_SIGINFO) && old.sa_sigaction == freeze_signal ? sig : 0;
    action.sa_sigaction = freeze_signal;
    action.sa_flags = SA_SIGINFO | SA_RESTART;
    sigemptyset(&action.sa_mask);
    return sigaction(sig, &action, NULL) ? 0 : sig;
}

static StallPlace freeze_sample(int sig, int tid)
{
    static unsigned serial;
    StallPlace place = {0};
    if (!sig || atomic_load(&freeze_request)) return place;
    siginfo_t info = {.si_signo = sig, .si_code = SI_QUEUE, .si_pid = getpid(), .si_uid = getuid()};
    info.si_value.sival_int = ++serial;
    atomic_store(&freeze_request, serial);
    if (!syscall(SYS_rt_tgsigqueueinfo, getpid(), tid, sig, &info)) {
        for (int i = 0; i < 20 && atomic_load(&freeze_request); i++) usleep(1000);
        if (!atomic_load(&freeze_request)) {
            place.pc = freeze_pc;
            place.lr = freeze_lr;
            uintptr_t fp = freeze_fp, sp = freeze_sp;
            if (!(fp & 15) && fp >= sp && fp - sp < (8u << 20))
                freeze_read(&place.saved, (void *)(fp + sizeof(uintptr_t)), sizeof place.saved);
            return place;
        }
    }
    unsigned expected = serial;
    atomic_compare_exchange_strong(&freeze_request, &expected, 0);
    return place;
}

static int freeze_proc(int tid, const char *file, char *out, size_t size)
{
    char path[80];
    snprintf(path, sizeof path, "/proc/self/task/%d/%s", tid, file);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    ssize_t n = read(fd, out, size - 1);
    close(fd);
    if (n <= 0) return 0;
    out[n] = 0;
    return 1;
}

static void freeze_threads(FILE *log, StallName name, int title)
{
    DIR *dir = opendir("/proc/self/task");
    if (!dir) { perror("[FREEZE] /proc/self/task"); return; }
    int sig = freeze_install();
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        int tid = atoi(entry->d_name);
        char buf[512], pc[STALL_NAME] = "?", lr[STALL_NAME] = "?", saved[STALL_NAME] = "";
        /* Read the state before the signal wakes a sleeper. */
        if (!tid || !freeze_proc(tid, "stat", buf, sizeof buf)) continue;
        StallStat stat = stall_stat(buf);
        char *first = strchr(buf, '('), *last = strrchr(buf, ')');
        if (last) *last = 0;
        StallPlace p = freeze_sample(sig, tid);
        if (p.pc) name(pc, p.pc);
        else freeze_proc(tid, "wchan", pc, sizeof pc);
        if (p.lr) name(lr, p.lr);
        if (p.saved && p.saved != p.lr) name(saved, p.saved);
        fprintf(log, "[FREEZE] tid=%d %s%s state=%c (%s) %s=%s lr=%s%s%s\n",
                tid, first ? first + 1 : "?", tid == title ? " (title)" : "",
                stat.state ? stat.state : '?', stall_state(stat.state), p.pc ? "pc" : "wchan",
                pc, lr, *saved ? " fp=" : "", saved);
    }
    closedir(dir);
}
#endif
