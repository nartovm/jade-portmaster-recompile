"""Choosing buttons: two actions trade places, a stick stays a stick, and a
full push is the same push under ROCKNIX and Arch R."""
from pathlib import Path
import subprocess
import tempfile

import bindings

STUB = '''#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
enum { MOVE_UP, MOVE_DOWN, MOVE_LEFT, MOVE_RIGHT, WALK, JUMP, SWORD, DAGGER,
       SPECIAL, CANCEL, REWIND, LOOK, ALT_VIEW, RESET_CAMERA, PAUSE, BACK,
       MENU_UP, MENU_DOWN, MENU_LEFT, MENU_RIGHT, CAMERA_UP, CAMERA_DOWN,
       CAMERA_LEFT, CAMERA_RIGHT, LEFT_CLICK, ACTIONS };
static const int s_default_joy[ACTIONS] = {17,18,19,20,0,1,3,4,8,2,7,6,5,12,9,10,13,14,15,16,21,22,23,24,11};
static int s_keys[ACTIONS], s_joy[ACTIONS], s_capture = -1, s_capture_tab, s_native_capture, s_fps, s_vsync, saved;
static void save_config(void) { saved++; }
static void xbox_SetFrameLimit(int v) { (void)v; }
static void xbox_SetVSync(int v) { (void)v; }
'''
# What bindings.py expects of reSOT's options_android.c.
OURS = '''static void assign_binding(int code)
{
    int i, *bindings = s_capture_tab ? s_joy : s_keys;
    if (s_capture < 0) return;
    for (i = 0; i < ACTIONS; i++) if (i != s_capture && code && bindings[i] == code) bindings[i] = 0;
    bindings[s_capture] = code;
    s_capture = -1; s_native_capture = 0;
    save_config();
}
static void load(void)
{
    int i;
    xbox_SetFrameLimit(s_fps);
    xbox_SetVSync(s_vsync);
}
'''
MAIN = '''
/* rocknix-singleadc-joypad.c and odroidgo3-joypad.c: c is the reading less the middle. */
static int cut(int v) { return v > 1800 ? 1800 : v < -1800 ? -1800 : v; }
static void rocknix(int x, int y, int32_t *out)
{
    int mag = (int)sqrt(x * x + y * y);
    out[0] = mag <= 64 ? 0 : cut(1800 * x / mag * (mag - 64) / 1736 * 200 / 100);
    out[1] = mag <= 64 ? 0 : cut(1800 * y / mag * (mag - 64) / 1736 * 200 / 100);
}
static void archr(int x, int y, int32_t *out)
{
    x = x * 1800 / 1024; y = y * 1800 / 1024;
    out[0] = abs(x) < 64 ? 0 : cut(x * 200 / 100);
    out[1] = abs(y) < 64 ? 0 : cut(y * 200 / 100);
}
static void choose(int action, int code) { s_capture = action; s_capture_tab = 1; assign_binding(code); }
int main(void)
{
    memcpy(s_joy, s_default_joy, sizeof s_joy);
    choose(JUMP, 17);                               /* the stick that chose the line */
    assert(s_capture == JUMP && s_joy[MOVE_UP] == 17 && s_joy[JUMP] == 1 && !saved);
    assign_binding(2);
    assert(s_capture == -1 && s_joy[JUMP] == 2 && s_joy[CANCEL] == 1 && saved == 1);
    choose(MOVE_UP, 1);
    assert(s_joy[MOVE_UP] == 17 && saved == 1);     /* and no button walks */
    choose(MOVE_UP, 21);
    assert(s_joy[MOVE_UP] == 21 && s_joy[CAMERA_UP] == 17);
    choose(WALK, 11);
    assert(s_joy[WALK] == 11 && s_joy[LEFT_CLICK] == 0);
    s_capture = JUMP; s_capture_tab = 0; assign_binding(65);   /* keys have no sticks */
    assert(s_keys[JUMP] == 65);
    /* The file a player's console had after the old way. */
    memcpy(s_joy, s_default_joy, sizeof s_joy);
    s_joy[MOVE_UP] = s_joy[MOVE_DOWN] = s_joy[CANCEL] = s_joy[PAUSE] = 0; s_joy[JUMP] = 9;
    load();
    assert(s_joy[MOVE_UP] == 17 && s_joy[MOVE_DOWN] == 18 && s_joy[CANCEL] == 2);
    assert(s_joy[JUMP] == 9 && s_joy[PAUSE] == 0);  /* Start is taken, by choice */
    /* The two drivers side by side, the same stick of 10 bits in both. */
    int worst = 0;
    for (int cx = -512; cx < 512; cx += 7) for (int cy = -512; cy < 512; cy += 5) {
        int32_t r[2], a[2];
        rocknix(2 * cx, 2 * cy, r);
        archr(2 * cx, 2 * cy, a);
        if (abs(r[0]) == 1800 || abs(r[1]) == 1800) continue;    /* cut off there already */
        for (int i = 0; i < 2; i++) r[i] = r[i] * 32767 / 1800, a[i] = a[i] * 32767 / 1800;
        sands_stick_counts(r);
        for (int i = 0; i < 2; i++) {
            int off = abs(r[i] - a[i]);
            if (abs(a[i]) < 6000) assert(abs(r[i]) < 6000);      /* the game begins at 9000 */
            else if (off > worst) worst = off;
        }
    }
    assert(worst < 100);                                         /* 0.3 % of the way */
    /* The farthest a console went, of 1800: right 1368, left 1651, down 1722, up 1530. */
    static const int most[4][2] = {{1368, 0}, {-1651, 0}, {0, 1722}, {0, -1530}};
    for (int k = 0; k < 4; k++) {
        int32_t r[2] = {most[k][0] * 32767 / 1800, most[k][1] * 32767 / 1800};
        sands_stick_counts(r);
        assert(abs(r[k / 2]) == 32767 && r[!(k / 2)] == 0);
    }
    int32_t rest[2] = {0, 0};
    sands_stick_counts(rest);
    assert(!rest[0] && !rest[1]);
    return 0;
}
'''
with tempfile.TemporaryDirectory() as d:
    source = Path(d) / 't.c'
    source.write_text(STUB + bindings.options(OURS) + bindings.STICKS + MAIN)
    subprocess.run(['cc', '-fsanitize=address,undefined', '-Wall', '-Werror', '-Wno-unused-function', '-o', f'{d}/t', source, '-lm'], check=True)
    subprocess.run([f'{d}/t'], check=True)
print('bindings: ok')
