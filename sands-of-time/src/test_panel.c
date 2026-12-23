/* The panel's rate: reads sway's own reply, asks for the listed mode over a
 * socket, and a shell asks for the old one when the game is gone. */
#define _GNU_SOURCE
#include <assert.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <poll.h>
#include "panel.h"

/* swaymsg -t get_outputs on the console, shortened. */
static const char reply[] = "[ { \"id\": 3, \"type\": \"output\", \"rect\": { \"x\": 0, \"width\": 640, \"height\": 480 },\n"
    " \"name\": \"DSI-1\", \"modes\": [ { \"width\": 640, \"height\": 480, \"refresh\": 78209, \"picture_aspect_ratio\": \"none\" },\n"
    " { \"width\": 640, \"height\": 480, \"refresh\": 120000 }, { \"width\": 640, \"height\": 480, \"refresh\": 60099 },\n"
    " { \"width\": 320, \"height\": 240, \"refresh\": 50000 }, { \"width\": 640, \"height\": 480, \"refresh\": 60000 },\n"
    " { \"width\": 640, \"height\": 480, \"refresh\": 59940 } ], \"active\": true,\n"
    " \"current_mode\": { \"width\": 640, \"height\": 480, \"refresh\": 78209 }, \"focused\": true } ]";
static char dir[] = "/tmp/panelXXXXXX", place[96], asked[2][128];
static int door;

static void *sway(void *unused)
{
    (void)unused;
    for (int i = 0; i < 2; i++) {
        const char *answer = i ? "[ { \"success\": true } ]" : reply;
        char head[14], text[128] = {0};
        uint32_t size, type;
        int fd = accept(door, NULL, NULL);
        assert(fd >= 0 && recv(fd, head, 14, MSG_WAITALL) == 14 && !memcmp(head, "i3-ipc", 6));
        memcpy(&size, head + 6, 4);
        memcpy(&type, head + 10, 4);
        assert(size < sizeof text && (!size || recv(fd, text, size, MSG_WAITALL) == (ssize_t)size));
        assert(snprintf(asked[i], sizeof asked[i], "%u %.110s", type, text) > 0);
        size = (uint32_t)strlen(answer);
        memcpy(head + 6, &size, 4);
        assert(send(fd, head, 14, 0) == 14);
        for (uint32_t at = 0; at < size; at += 100)      /* in pieces */
            assert(send(fd, answer + at, size - at < 100 ? size - at : 100, 0) > 0);
        close(fd);
    }
    return NULL;
}

int main(void)
{
    SandsPanel p;
    struct sockaddr_un at = { .sun_family = AF_UNIX };
    pthread_t t;
    char text[256] = "", want[256], file[96];
    FILE *f;
    int status;
    assert(sands_panel_read(reply, 120, &p) && !strcmp(p.name, "DSI-1") && p.w == 640 && p.h == 480);
    assert(p.now == 78209 && p.wanted == 120000);
    assert(sands_panel_read(reply, 60, &p) && p.wanted == 60000);
    assert(!sands_panel_read(reply, 144, &p) && !sands_panel_read(reply, 50, &p));   /* 50 only at another size */
    assert(!sands_panel_read("[]", 120, &p) && !sands_panel_read("{\"name\": \"a; b\", \"modes\": [], \"current_mode\": {}}", 120, &p));

    assert(mkdtemp(dir));
    snprintf(place, sizeof place, "%s/sway-ipc.1.sock", dir);
    snprintf(file, sizeof file, "%s/swaymsg", dir);
    assert((f = fopen(file, "w")) != NULL);
    fprintf(f, "#!/bin/sh\necho \"$@\" >%s/said.part; mv %s/said.part %s/said\n", dir, dir, dir);
    fclose(f);
    chmod(file, 0755);
    snprintf(text, sizeof text, "%s:/usr/bin:/bin", dir);
    setenv("PATH", text, 1);
    setenv("XDG_RUNTIME_DIR", dir, 1);
    unsetenv("SWAYSOCK");
    unsetenv("SANDS_PANEL_HZ");
    snprintf(at.sun_path, sizeof at.sun_path, "%s", place);
    door = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    assert(door >= 0 && !bind(door, (struct sockaddr *)&at, sizeof at) && !listen(door, 4));
    sands_panel();                                  /* no rate named: the compositor is not even asked */
    assert(poll(&(struct pollfd){ .fd = door, .events = POLLIN }, 1, 50) == 0);
    setenv("SANDS_PANEL_HZ", "120", 1);
    assert(!pthread_create(&t, NULL, sway, NULL));
    pid_t game = fork();
    if (!game) {
        sands_panel();
        usleep(300000);
        snprintf(text, sizeof text, "%s/said", dir);
        _exit(access(text, F_OK) == 0 ? 3 : 0);     /* not while the game runs */
    }
    assert(waitpid(game, &status, 0) == game && WIFEXITED(status) && !WEXITSTATUS(status));
    pthread_join(t, NULL);
    assert(!strcmp(asked[0], "3 ") && !strcmp(asked[1], "0 output DSI-1 mode 640x480@120.000Hz"));
    snprintf(file, sizeof file, "%s/said", dir);
    for (int i = 0; i < 300 && access(file, F_OK); i++) usleep(10000);
    assert((f = fopen(file, "r")) != NULL && fgets(text, sizeof text, f));
    fclose(f);
    snprintf(want, sizeof want, "-q -s %s output DSI-1 mode 640x480@78.209Hz\n", place);
    assert(!strcmp(text, want));
    remove(file); remove(place);
    snprintf(file, sizeof file, "%s/swaymsg", dir);
    remove(file); rmdir(dir);
    puts("panel rate OK");
    return 0;
}
