/* Another refresh rate of the panel while the game runs. Off unless
 * SANDS_PANEL_HZ names one.
 *
 * The system drives the R36S panel at 78.2 Hz, from the vendor's own timings;
 * spec sheets call it a 60 Hz panel. Its list also has 50 to 120 Hz, but those
 * modes are computed, not tested: ROCKNIX, where they come from, asks users
 * which of them work. On 22 December this file switched to 120 Hz by default
 * for a few hours, because 60, 40 and 30 FPS divide it evenly. That it cost no
 * frames says nothing about what the panel makes of it, so it is off now.
 *
 * The compositor (sway) switches the mode when asked over its socket. A small
 * shell waits for the end of a pipe that only this process holds, and then
 * asks for the old mode, so the menu of the console gets it back after a
 * crash too. */
#ifndef SANDS_PANEL_H
#define SANDS_PANEL_H
#include <fcntl.h>
#include <glob.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

typedef struct { char name[32]; int w, h, now, wanted; } SandsPanel;   /* rates in mHz */

/* The value of the next "key" in sway's JSON, or NULL. */
static const char *sands_json(const char *p, const char *key)
{
    size_t n = strlen(key);
    for (; p && (p = strchr(p, '"')) != NULL; p++)
        if (!strncmp(p + 1, key, n) && p[n + 1] == '"') return p + n + 2 + strspn(p + n + 2, " \t\r\n:");
    return NULL;
}

static int sands_json_mode(const char *p, int *w, int *h, int *rate)
{
    const char *a = sands_json(p, "width"), *b = sands_json(p, "height"), *c = sands_json(p, "refresh");
    if (!a || !b || !c) return 0;
    *w = atoi(a); *h = atoi(b); *rate = atoi(c);
    return *w > 0 && *h > 0 && *rate > 0;
}

/* The first output of get_outputs, its mode, and its mode nearest to `hz` at
 * the same size, within 1 Hz. 0: no such mode. */
static int sands_panel_read(const char *json, int hz, SandsPanel *panel)
{
    const char *name = sands_json(json, "name"), *now = sands_json(json, "current_mode");
    const char *mode = sands_json(json, "modes"), *end = mode ? strchr(mode, ']') : NULL;
    int w, h, rate, best = 1000;
    memset(panel, 0, sizeof *panel);
    if (!name || *name != '"' || !end || !now || !sands_json_mode(now, &panel->w, &panel->h, &panel->now)) return 0;
    snprintf(panel->name, sizeof panel->name, "%.*s", (int)strcspn(name + 1, "\""), name + 1);
    if (!panel->name[0] || strspn(panel->name, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_") != strlen(panel->name)) return 0;
    for (mode = strchr(mode, '{'); mode && mode < end; mode = strchr(mode + 1, '{'))
        if (sands_json_mode(mode, &w, &h, &rate) && w == panel->w && h == panel->h && abs(rate - hz * 1000) < best) {
            best = abs(rate - hz * 1000);
            panel->wanted = rate;
        }
    return panel->wanted != 0;
}

/* One request over sway's socket; its reply, to be freed. A compositor that
 * does not answer holds the game up for a second at most. */
static char *sands_sway(const char *path, uint32_t type, const char *text)
{
    struct sockaddr_un at = { .sun_family = AF_UNIX };
    struct timeval limit = { 1, 0 };
    char head[14] = "i3-ipc", *reply = NULL;
    uint32_t size = (uint32_t)strlen(text), got = 0;
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return NULL;
    snprintf(at.sun_path, sizeof at.sun_path, "%s", path);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof limit);
    memcpy(head + 6, &size, 4);
    memcpy(head + 10, &type, 4);
    if (connect(fd, (struct sockaddr *)&at, sizeof at) == 0 && send(fd, head, sizeof head, MSG_NOSIGNAL) == sizeof head &&
        (!size || send(fd, text, size, MSG_NOSIGNAL) == (ssize_t)size) &&
        recv(fd, head, sizeof head, MSG_WAITALL) == sizeof head && !memcmp(head, "i3-ipc", 6)) {
        memcpy(&size, head + 6, 4);
        if (size < 1u << 20 && (reply = malloc(size + 1)) != NULL) {
            while (got < size) {
                ssize_t n = recv(fd, reply + got, size - got, 0);
                if (n <= 0) break;
                got += (uint32_t)n;
            }
            reply[got] = 0;
            if (got != size) { free(reply); reply = NULL; }
        }
    }
    close(fd);
    return reply;
}

/* Asks for the old mode when this process is gone. */
static int sands_panel_keeper(const char *path, const SandsPanel *panel)
{
    char mode[48];
    int end[2];
    pid_t pid;
    if (pipe2(end, O_CLOEXEC)) return 0;
    snprintf(mode, sizeof mode, "%dx%d@%d.%03dHz", panel->w, panel->h, panel->now / 1000, panel->now % 1000);
    if ((pid = fork()) == 0) {
        setsid();
        signal(SIGTERM, SIG_IGN);
        dup2(end[0], 0);
        execl("/bin/sh", "sh", "-c", "read -r x; swaymsg -q -s \"$1\" output \"$2\" mode \"$3\"", "sands-panel",
              path, panel->name, mode, (char *)NULL);
        _exit(127);
    }
    close(end[0]);
    if (pid < 0) close(end[1]);
    return pid > 0;      /* end[1] stays open for the life of the game */
}

/* Before the window and before any thread. */
static void sands_panel(void)
{
    const char *e = getenv("SANDS_PANEL_HZ"), *path = getenv("SWAYSOCK"), *run = getenv("XDG_RUNTIME_DIR");
    int hz = e && *e ? atoi(e) : 0;
    char pattern[128], text[96], *reply;
    SandsPanel panel;
    glob_t found = {0};
    if (hz <= 0) return;
    if (!path || !*path) {
        snprintf(pattern, sizeof pattern, "%s/sway-ipc.*", run && *run ? run : "/run/0-runtime-dir");
        if (glob(pattern, 0, NULL, &found) == 0 && found.gl_pathc) path = found.gl_pathv[0];
    }
    if (path && *path && (reply = sands_sway(path, 3, "")) != NULL) {
        int known = sands_panel_read(reply, hz, &panel);
        free(reply);
        if (!known) fprintf(stderr, "[VIDEO] panel: no %d Hz mode\n", hz);
        else if (panel.now == panel.wanted) fprintf(stderr, "[VIDEO] panel %s: %.1f Hz already\n", panel.name, panel.now / 1000.0);
        else if (sands_panel_keeper(path, &panel)) {
            snprintf(text, sizeof text, "output %s mode %dx%d@%d.%03dHz", panel.name, panel.w, panel.h,
                     panel.wanted / 1000, panel.wanted % 1000);
            reply = sands_sway(path, 0, text);
            fprintf(stderr, "[VIDEO] panel %s: %.1f -> %.1f Hz until the game ends%s\n", panel.name, panel.now / 1000.0,
                    panel.wanted / 1000.0, reply && strstr(reply, "true") ? "" : ": refused");
            free(reply);
        }
    }
    globfree(&found);
}
#endif
