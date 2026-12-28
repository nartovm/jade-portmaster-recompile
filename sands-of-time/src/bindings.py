"""Choosing buttons in Port Settings, Controls.

A new choice used to leave the action that had the button before with nothing,
and the line that waits for a button also took the stick that had just chosen
it: Jump on "L up", and the Prince could no longer walk forward. Now the two
actions trade places, and a stick is taken only for walking and the camera."""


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
                '        }\n'
                '        from_sdl(&state->Gamepad, axis, bits);\n        any = 1;\n    }\n    if (s_pad_lock)')
