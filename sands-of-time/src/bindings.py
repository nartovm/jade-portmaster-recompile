"""Choosing buttons in Port Settings, Controls.

A new choice used to leave the action that had the button before with nothing,
and the line that waits for a button also took the stick that had just chosen
it: Jump on "L up", and the Prince could no longer walk forward. Now the two
actions trade places, and a stick is taken only for walking and the camera.

ROCKNIX reads the sticks in steps of the chip's ADC, 1024 of them, and the device
tree it shares with Arch R means millivolts, 1800 of them. A full push came out as
76 to 96 % of the way, the game takes a dead zone of 27 % off that, and the Prince
walked where he runs under Arch R. The launcher knows the driver and says so in
SANDS_STICK_COUNTS; the port then gives the same push the same number on both."""

STICKS = '''/* Sands (bindings.py): one stick of ROCKNIX's rocknix-singleadc-joypad, as Arch R's
 * odroidgo3-joypad would report it. Both double what they read and cut it at 1800;
 * the first took a round dead zone of 64 out of 1800 off and stretched the rest. */
#include <math.h>
static void sands_stick_counts(int32_t *axis)
{
    float x = axis[0] * (900.0f / 32767), y = axis[1] * (900.0f / 32767);
    float way = sqrtf(x * x + y * y), back;
    int i;
    if (way < 0.5f) return;
    back = (way * (1736.0f / 1800) + 64) / way * (1800.0f / 1024);
    for (i = 0; i < 2; i++) {
        float mv = (i ? y : x) * back, v = fabsf(mv) < 64 ? 0 : mv * (2 * 32767.0f / 1800);
        axis[i] = v > 32767 ? 32767 : v < -32767 ? -32767 : (int32_t)v;
    }
}

'''


def swap(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f'Unexpected controls anchor {old!r}')
    return text.replace(old, new)


def options(text):
    text = swap(text, 'static void assign_binding(int code)\n{\n',
                '/* Sands (bindings.py): codes 17-24 are the directions of the sticks. */\n'
                'static int sands_stick_action(int action)\n{\n'
                '    return action <= MOVE_RIGHT || (action >= CAMERA_UP && action <= CAMERA_RIGHT);\n}\n'
                'static void assign_binding(int code)\n{\n')
    text = swap(text, 'if (i != s_capture && code && bindings[i] == code) bindings[i] = 0;',
                'if (i != s_capture && code && bindings[i] == code) bindings[i] = bindings[s_capture];')
    text = swap(text, '    if (s_capture < 0) return;\n    for (i = 0; i < ACTIONS; i++)',
                '    if (s_capture < 0) return;\n'
                '    if (s_capture_tab && (code >= 17) != sands_stick_action(s_capture)) return;\n'
                '    for (i = 0; i < ACTIONS; i++)')
    # What earlier builds left without a button gets its own back while that is free.
    return swap(text, '    xbox_SetFrameLimit(s_fps);\n    xbox_SetVSync(s_vsync);\n',
                '    for (i = 0; i < ACTIONS; i++) {\n'
                '        int other = 0;\n'
                '        for (int j = 0; j < ACTIONS; j++) other |= s_joy[j] == s_default_joy[i];\n'
                '        if (!s_joy[i] && !other) s_joy[i] = s_default_joy[i];\n'
                '    }\n'
                '    xbox_SetFrameLimit(s_fps);\n    xbox_SetVSync(s_vsync);\n')


def pad(text):
    """The log says how the pad was understood and how far its sticks went."""
    text = swap(text, 'DWORD xbox_InputGetState(DWORD port, XBOX_INPUT_STATE *state)\n{\n',
                STICKS + 'DWORD xbox_InputGetState(DWORD port, XBOX_INPUT_STATE *state)\n{\n')
    text = swap(text, '            if (s_pads[i])\n                fprintf(stderr, "  [INPUT] gamepad %d: %s\\n", i, SDL_GetGamepadName(s_pads[i]));\n',
                '            if (s_pads[i]) {\n'
                '                char *mapping = SDL_GetGamepadMapping(s_pads[i]);\n'
                '                fprintf(stderr, "  [INPUT] gamepad %d: %s\\n", i, SDL_GetGamepadName(s_pads[i]));\n'
                '                if (mapping) fprintf(stderr, "  [INPUT] mapping: %s\\n", mapping);\n'
                '                SDL_free(mapping);\n'
                '            }\n')
    return swap(text, '        from_sdl(&state->Gamepad, axis, bits);\n        any = 1;\n    }\n    if (s_pad_lock)',
                '        if (port == 0) {\n'
                '            static int reached[4];   /* quarters of the way, at most 16 lines */\n'
                '            for (b = 0; b < 4; b++) {\n'
                '                int quarter = (abs(axis[b]) + 1600) / 8192;\n'
                '                if (quarter > reached[b]) {\n'
                '                    reached[b] = quarter;\n'
                '                    fprintf(stderr, "  [INPUT] %s stick, axis %d: %d of 32767\\n", b < 2 ? "left" : "right", b, abs(axis[b]));\n'
                '                }\n'
                '            }\n'
                '            static int counts = -1;\n'
                '            if (counts < 0) {\n'
                '                const char *e = getenv("SANDS_STICK_COUNTS");\n'
                '                counts = e && *e == \'1\';\n'
                '                if (counts) fprintf(stderr, "  [INPUT] sticks read in steps of the ADC, turned into millivolts\\n");\n'
                '            }\n'
                '            if (counts) { sands_stick_counts(axis); sands_stick_counts(axis + 2); }\n'
                '        }\n'
                '        from_sdl(&state->Gamepad, axis, bits);\n        any = 1;\n    }\n    if (s_pad_lock)')
