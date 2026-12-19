// windowsloader - runs Windows arcade games with emulated cabinet hardware
// Copyright (C) 2026 Benjamin Maurin - njz3
// License: GNU General Public License version 3 (GPL v3)
//
// This program is free software: you can redistribute it and/or modify it under the terms of
// the GNU General Public License version 3 as published by the Free Software Foundation.
// It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even
// the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the LICENSE
// file for the full text. The author reserves the right to change the license of this code.
//
// Code taken from MAME, linuxloader, sm2-emu, Flycast or segatools stays under the license of
// its own project; such code is marked with its origin.

// controls.ini as the DLL (src/hook/controls.cpp) and the picker (src/launcher/pads.cpp) both read
// and write it, so that a binding made in one is the same input in the other: its syntax, its
// defaults, which controller is player n (JOY<n>, GC<n>) and the capture of an input pressed.
// The syntax is described in src/hook/controls.h.

#pragma once

#include <windows.h>
#include <SDL3/SDL.h>
#include <stddef.h>

#define WL_CTL_MAX_PLAYERS 8

enum SourceKind
{
    SRC_KEY,
    SRC_JOY_BUTTON,
    SRC_JOY_HAT,
    SRC_JOY_AXIS,
    SRC_GC_BUTTON,
    SRC_GC_AXIS
};

enum AxisPart
{
    PART_FULL,
    PART_POSITIVE,      // half an axis as a button
    PART_NEGATIVE,
    PART_POSITIVE_HALF, // half an axis as a pedal: 0 at the axis' centre, 1 at its end, the other half at
    PART_NEGATIVE_HALF  // rest (_POSITIVE_SIDE / _NEGATIVE_SIDE, linuxloader's names; _HALF also read)
};

struct WlSource
{
    SourceKind kind;
    int player;
    int index; // key: virtual key; button, axis, hat number; gamepad: SDL enum
    int hatDir;
    AxisPart part;
    int inverted;
};

// One binding string ("JOY0_AXIS_1_INVERTED"), 0 when it is not understood
int wl_ctl_parse_source(const char *text, WlSource *s);
// A key's name as a binding writes it (KEY_<name>), 0 for a key that has none (Tab, the menu's)
int wl_ctl_vk_name(int vk, char *out, size_t size);

// A source of a player's device: an axis -1..1 (turned over when inverted), pressed or not (a key only
// with keyboard set: the program's window in front, or read in the background)
double wl_ctl_source_axis(const WlSource *s, SDL_Joystick *joy, SDL_Gamepad *pad);
int wl_ctl_source_pressed(const WlSource *s, SDL_Joystick *joy, SDL_Gamepad *pad, int keyboard);

// A new controls.ini, as written when missing (the DLL merges it into an existing one)
extern const char *const g_wlControlsDefaults;
// A key's value in it, 0 for none; its place in its section (the keys it lacks: 100000)
int wl_ctl_default_row(const char *section, const char *key, char *out, size_t size);
int wl_ctl_default_order(const char *section, const char *key);
// Spaces and tabs off both ends
void wl_ctl_trim(char *s);

// Player n's device: the one whose GUID is [ControllerGUIDs] P<n+1>_GUID of ini, then the others in
// ids' order (SDL_GetJoysticks'); players[n] 0 for none
void wl_ctl_assign_players(const SDL_JoystickID *ids, int count, const wchar_t *ini, SDL_JoystickID players[WL_CTL_MAX_PLAYERS]);

// The capture of the settings' "Lier": the first input of one device that changes from how it was
// when the capture started
enum
{
    WL_CAPTURE_BUTTON,   // a key, a button, a hat, half an axis
    WL_CAPTURE_STEERING, // an axis turned to the left
    WL_CAPTURE_PEDAL     // an axis pressed from its rest
};
struct WlCaptureBase
{
    int started;
    unsigned char keys[256];
    double axes[WL_CTL_MAX_PLAYERS][16];
    unsigned char buttons[WL_CTL_MAX_PLAYERS][64];
    unsigned char hats[WL_CTL_MAX_PLAYERS][4];
};
// Called while capturing: the first call notes the devices (base->started 0 starts again), the next
// ones look for a change of device's (-1 the keyboard, read only with keyboard set). 1 and the
// binding in out once found
int wl_ctl_capture_step(WlCaptureBase *base, SDL_Joystick *const joys[WL_CTL_MAX_PLAYERS], int device, int kind, int keyboard, char *out,
                        size_t size);

// The settings' view of controls.ini (the DLL's controls.cpp, the picker's pads.cpp)
struct WlControlDevice
{
    int player;  // -1 the keyboard (KEY_), else JOY<player>_ (and GC<player>_ for a gamepad)
    int gamepad; // SDL sees a gamepad
    int ffb;     // the force feedback is played on it
    char name[128];
};
int wl_controls_devices(WlControlDevice *out, int max); // the keyboard, then the controllers connected

struct WlControlRow
{
    char key[64];    // P1_Steer, GearUp...
    char value[512]; // KEY_Left, JOY0_AXIS_0, GC0_BUTTON_START + GC0_BUTTON_BACK...
};
// A section's rows of ini ('#' and ';' lines left out), then in a new file's order (the clutch after
// the brake...), whatever the order of the user's file; the keys it lacks after, in their own order
int wl_ctl_read_rows(const wchar_t *ini, const char *section, WlControlRow *rows, int max);
void wl_ctl_sort_rows(const char *section, WlControlRow *rows, int n);

int wl_controls_running(void); // the controllers are read: the capture can run
int wl_controls_rows(const char *section, WlControlRow *rows, int max);              // in a new file's order
void wl_controls_set_row(const char *section, const char *key, const char *value);   // saved, then reloaded
int wl_controls_default_row(const char *section, const char *key, char *out, size_t size); // a new file's; 0 for none
// A binding's input now: 0 not there, 1 pressed or not in *on (a key, a button, a hat, half an
// axis, a combination), 2 an axis, its raw value -32768..32767 in *raw
int wl_controls_input_state(const char *token, int *on, int *raw);
void wl_controls_capture(int player, int kind);         // waits for an input of one device (-1 the keyboard)
int wl_controls_capture_result(char *out, size_t size); // 1 once captured
void wl_controls_capture_cancel(void);
