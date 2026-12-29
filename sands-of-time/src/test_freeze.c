#define _GNU_SOURCE
#include <assert.h>
#include <pthread.h>
#include "freeze.h"

static _Atomic int done, worker;
static void *run(void *arg)
{
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGRTMAX);
    assert(!pthread_sigmask(arg ? SIG_BLOCK : SIG_UNBLOCK, &mask, NULL));
    assert(!pthread_setname_np(pthread_self(), "room ) worker"));
    atomic_store(&worker, syscall(SYS_gettid));
    while (!atomic_load(&done)) usleep(10000);
    /* Deliver any late request before exiting. */
    assert(!pthread_sigmask(SIG_UNBLOCK, &mask, NULL));
    return NULL;
}

static void name(char *out, uintptr_t address)
{
    snprintf(out, STALL_NAME, "0x%" PRIxPTR, address);
}

int main(void)
{
    SandsFreeze watch = {0};
    uint64_t flip = 9000000000ull, close = flip + 2 * FREEZE_NS;
    assert(!freeze_due(&watch, flip, 0, 0));             /* menu */
    assert(!freeze_due(&watch, close - 1, flip, 0));    /* long movie */
    assert(!freeze_due(&watch, close, flip, 1));
    assert(!freeze_due(&watch, close + FREEZE_NS - 1, flip, 1));
    assert(freeze_due(&watch, close + FREEZE_NS, flip, 1));
    assert(!freeze_due(&watch, close + 40 * FREEZE_NS, flip, 1));
    flip = close + 41 * FREEZE_NS;
    assert(!freeze_due(&watch, flip - 1, flip, 1));
    assert(!freeze_due(&watch, flip + FREEZE_NS - 1, flip, 1));
    assert(freeze_due(&watch, flip + FREEZE_NS, flip, 1));
    assert(!freeze_due(&watch, flip + FREEZE_NS + 1, flip, 1));

    uint64_t word;
    assert(freeze_read(&word, &flip, sizeof word) && word == flip);
    assert(!freeze_read(&word, (void *)1, sizeof word));
    alarm(5);
    int sig = freeze_install();
    assert(sig && freeze_install() == sig);
    for (int blocked = 0; blocked <= 1; blocked++) {
        pthread_t thread;
        atomic_store(&done, 0);
        atomic_store(&worker, 0);
        assert(!pthread_create(&thread, NULL, run, blocked ? &watch : NULL));
        while (!atomic_load(&worker)) usleep(1000);
        char *log = NULL;
        size_t bytes = 0;
        FILE *f = open_memstream(&log, &bytes);
        assert(f);
        freeze_threads(f, name, atomic_load(&worker));
        fclose(f);
        char *line = strstr(log, "room ) worker (title) state=");
        assert(line && !strstr(line + 1, "room ) worker"));
        line[strcspn(line, "\n")] = 0;
        assert(strstr(line, blocked ? " wchan=" : " pc=0x"));
        free(log);
        atomic_store(&done, 1);
        assert(!pthread_join(thread, NULL));
        assert(freeze_sample(sig, syscall(SYS_gettid)).pc);
    }
    return 0;
}
