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

// controlsini.h: controls.ini's syntax, its defaults, the players' devices and the capture, the
// DLL's (src/hook/controls.cpp) and the picker's (src/launcher/pads.cpp)

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "controlsini.h"

// ------------------------------------------------------------------------------
// Syntax
// ------------------------------------------------------------------------------

struct KeyName
{
    const char *name;
    int vk;
};

static const KeyName g_keys[] = {
    {"LEFT", VK_LEFT}, {"ARROWLEFT", VK_LEFT}, {"RIGHT", VK_RIGHT}, {"ARROWRIGHT", VK_RIGHT}, {"UP", VK_UP}, {"ARROWUP", VK_UP},
    {"DOWN", VK_DOWN}, {"ARROWDOWN", VK_DOWN}, {"SPACE", VK_SPACE}, {"RETURN", VK_RETURN}, {"ENTER", VK_RETURN}, {"ESCAPE", VK_ESCAPE},
    {"ESC", VK_ESCAPE}, {"TAB", VK_TAB}, {"BACKSPACE", VK_BACK}, {"LSHIFT", VK_LSHIFT}, {"LEFTSHIFT", VK_LSHIFT}, {"RSHIFT", VK_RSHIFT},
    {"RIGHTSHIFT", VK_RSHIFT}, {"LCTRL", VK_LCONTROL}, {"LEFTCTRL", VK_LCONTROL}, {"RCTRL", VK_RCONTROL}, {"RIGHTCTRL", VK_RCONTROL},
    {"LALT", VK_LMENU}, {"LEFTALT", VK_LMENU}, {"RALT", VK_RMENU}, {"RIGHTALT", VK_RMENU}, {"INSERT", VK_INSERT}, {"DELETE", VK_DELETE},
    {"HOME", VK_HOME}, {"END", VK_END}, {"PAGEUP", VK_PRIOR}, {"PAGEDOWN", VK_NEXT}, {"COMMA", VK_OEM_COMMA}, {"PERIOD", VK_OEM_PERIOD},
};

// "Left Shift", "left_shift" and "LEFTSHIFT" are the same name
static void normalize(const char *in, char *out, size_t size)
{
    size_t o = 0;
    for (; *in && o + 1 < size; in++)
        if (*in != ' ' && *in != '_')
            out[o++] = (char)toupper((unsigned char)*in);
    out[o] = 0;
}

static int key_vk(const char *name)
{
    char n[32];
    normalize(name, n, sizeof n);
    if (n[0] && !n[1] && (isalpha((unsigned char)n[0]) || isdigit((unsigned char)n[0])))
        return n[0];
    if (n[0] == 'F' && isdigit((unsigned char)n[1]))
    {
        int f = atoi(n + 1);
        if (f >= 1 && f <= 24)
            return VK_F1 + f - 1;
    }
    if ((!strncmp(n, "KP", 2) || !strncmp(n, "KEYPAD", 6)) && isdigit((unsigned char)n[strlen(n) - 1]))
        return VK_NUMPAD0 + (n[strlen(n) - 1] - '0');
    for (int i = 0; i < (int)(sizeof g_keys / sizeof g_keys[0]); i++)
        if (!strcmp(n, g_keys[i].name))
            return g_keys[i].vk;
    return 0;
}

struct EnumName
{
    const char *name;
    int value;
};

static const EnumName g_gcButtons[] = {
    {"A", SDL_GAMEPAD_BUTTON_SOUTH}, {"B", SDL_GAMEPAD_BUTTON_EAST}, {"X", SDL_GAMEPAD_BUTTON_WEST}, {"Y", SDL_GAMEPAD_BUTTON_NORTH},
    {"BACK", SDL_GAMEPAD_BUTTON_BACK}, {"GUIDE", SDL_GAMEPAD_BUTTON_GUIDE}, {"START", SDL_GAMEPAD_BUTTON_START},
    {"LEFTSTICK", SDL_GAMEPAD_BUTTON_LEFT_STICK}, {"RIGHTSTICK", SDL_GAMEPAD_BUTTON_RIGHT_STICK}, {"LEFTSHOULDER", SDL_GAMEPAD_BUTTON_LEFT_SHOULDER},
    {"RIGHTSHOULDER", SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER}, {"DPUP", SDL_GAMEPAD_BUTTON_DPAD_UP}, {"DPDOWN", SDL_GAMEPAD_BUTTON_DPAD_DOWN},
    {"DPLEFT", SDL_GAMEPAD_BUTTON_DPAD_LEFT}, {"DPRIGHT", SDL_GAMEPAD_BUTTON_DPAD_RIGHT}, {"DPADUP", SDL_GAMEPAD_BUTTON_DPAD_UP},
    {"DPADDOWN", SDL_GAMEPAD_BUTTON_DPAD_DOWN}, {"DPADLEFT", SDL_GAMEPAD_BUTTON_DPAD_LEFT}, {"DPADRIGHT", SDL_GAMEPAD_BUTTON_DPAD_RIGHT},
};

static const EnumName g_gcAxes[] = {
    {"LEFTX", SDL_GAMEPAD_AXIS_LEFTX}, {"LEFTY", SDL_GAMEPAD_AXIS_LEFTY}, {"RIGHTX", SDL_GAMEPAD_AXIS_RIGHTX}, {"RIGHTY", SDL_GAMEPAD_AXIS_RIGHTY},
    {"LEFTTRIGGER", SDL_GAMEPAD_AXIS_LEFT_TRIGGER}, {"TRIGGERLEFT", SDL_GAMEPAD_AXIS_LEFT_TRIGGER}, {"RIGHTTRIGGER", SDL_GAMEPAD_AXIS_RIGHT_TRIGGER},
    {"TRIGGERRIGHT", SDL_GAMEPAD_AXIS_RIGHT_TRIGGER},
};

static int enum_of(const EnumName *table, int count, const char *name)
{
    char n[32];
    normalize(name, n, sizeof n);
    for (int i = 0; i < count; i++)
        if (!strcmp(n, table[i].name))
            return table[i].value;
    return -1;
}

// Strips a known suffix from the end of s, returns 1 when it was there
static int strip_suffix(char *s, const char *suffix)
{
    size_t n = strlen(s), m = strlen(suffix);
    if (n <= m || _stricmp(s + n - m, suffix))
        return 0;
    s[n - m] = 0;
    return 1;
}

// One binding string ("JOY0_AXIS_1_INVERTED"), 0 when it is not understood
int wl_ctl_parse_source(const char *text, WlSource *s)
{
    char t[64];
    size_t n = 0;
    while (*text == ' ')
        text++;
    for (; *text && n + 1 < sizeof t; text++)
        t[n++] = *text;
    while (n && t[n - 1] == ' ')
        n--;
    t[n] = 0;
    memset(s, 0, sizeof *s);

    if (!_strnicmp(t, "KEY_", 4))
    {
        s->kind = SRC_KEY;
        s->index = key_vk(t + 4);
        return s->index != 0;
    }

    int gc = !_strnicmp(t, "GC", 2);
    if (!gc && _strnicmp(t, "JOY", 3))
        return 0;
    char *p = t + (gc ? 2 : 3);
    s->player = atoi(p);
    while (isdigit((unsigned char)*p))
        p++;
    if (*p != '_')
        return 0;
    p++;

    s->inverted = strip_suffix(p, "_INVERTED");
    if (strip_suffix(p, "_POSITIVE_SIDE") || strip_suffix(p, "_POSITIVE_HALF"))
        s->part = PART_POSITIVE_HALF;
    else if (strip_suffix(p, "_NEGATIVE_SIDE") || strip_suffix(p, "_NEGATIVE_HALF"))
        s->part = PART_NEGATIVE_HALF;
    else if (strip_suffix(p, "_POSITIVE"))
        s->part = PART_POSITIVE;
    else if (strip_suffix(p, "_NEGATIVE"))
        s->part = PART_NEGATIVE;
    if (!s->inverted)
        s->inverted = strip_suffix(p, "_INVERTED");

    if (!_strnicmp(p, "BUTTON_", 7))
    {
        s->kind = gc ? SRC_GC_BUTTON : SRC_JOY_BUTTON;
        s->index = gc ? enum_of(g_gcButtons, sizeof g_gcButtons / sizeof g_gcButtons[0], p + 7) : atoi(p + 7);
        return s->index >= 0;
    }
    if (!_strnicmp(p, "AXIS_", 5))
    {
        s->kind = gc ? SRC_GC_AXIS : SRC_JOY_AXIS;
        s->index = gc ? enum_of(g_gcAxes, sizeof g_gcAxes / sizeof g_gcAxes[0], p + 5) : atoi(p + 5);
        return s->index >= 0;
    }
    if (!gc && !_strnicmp(p, "HAT", 3))
    {
        s->kind = SRC_JOY_HAT;
        s->index = atoi(p + 3);
        const char *dir = strchr(p, '_');
        if (!dir)
            return 0;
        dir++;
        s->hatDir = !_stricmp(dir, "UP") ? SDL_HAT_UP : !_stricmp(dir, "DOWN") ? SDL_HAT_DOWN : !_stricmp(dir, "LEFT") ? SDL_HAT_LEFT
                                                                                : !_stricmp(dir, "RIGHT") ? SDL_HAT_RIGHT : 0;
        return s->hatDir != 0;
    }
    return 0;
}


// Key names written by the capture, read back by key_vk
static const KeyName g_keyNamesOut[] = {
    {"Left", VK_LEFT},      {"Right", VK_RIGHT},    {"Up", VK_UP},          {"Down", VK_DOWN},     {"Space", VK_SPACE},
    {"Return", VK_RETURN},  {"Tab", VK_TAB},        {"Backspace", VK_BACK}, {"LShift", VK_LSHIFT}, {"RShift", VK_RSHIFT},
    {"LCtrl", VK_LCONTROL}, {"RCtrl", VK_RCONTROL}, {"LAlt", VK_LMENU},     {"RAlt", VK_RMENU},    {"Insert", VK_INSERT},
    {"Delete", VK_DELETE},  {"Home", VK_HOME},      {"End", VK_END},        {"PageUp", VK_PRIOR},  {"PageDown", VK_NEXT},
    {"Comma", VK_OEM_COMMA}, {"Period", VK_OEM_PERIOD},
};

int wl_ctl_vk_name(int vk, char *out, size_t size)
{
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9'))
    {
        snprintf(out, size, "%c", vk);
        return 1;
    }
    if (vk >= VK_F1 && vk <= VK_F24)
    {
        snprintf(out, size, "F%d", vk - VK_F1 + 1);
        return 1;
    }
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9)
    {
        snprintf(out, size, "KP%d", vk - VK_NUMPAD0);
        return 1;
    }
    for (int i = 0; i < (int)(sizeof g_keyNamesOut / sizeof g_keyNamesOut[0]); i++)
        if (g_keyNamesOut[i].vk == vk && vk != VK_TAB) // Tab is the menu's
        {
            snprintf(out, size, "%s", g_keyNamesOut[i].name);
            return 1;
        }
    return 0;
}


// ------------------------------------------------------------------------------
// Defaults
// ------------------------------------------------------------------------------

// The pedals: a gamepad's triggers, or the first joystick's Y and Z from their middle to their low
// end (BackForceFeeder's vJoy: the accelerator on Y-, the brake on Z-, at rest in the middle)
const char *const g_wlControlsDefaults =
    "# windowsloader controls, linuxloader's syntax (one file serves both). A line starting with # is a\r\n"
    "# comment. The comments and actions missing are added back at the next start, the bindings written\r\n"
    "# here are kept. The settings menu's controls page (Tab) binds them by pressing the input.\r\n"
    "#\r\n"
    "# ACTION followed by an equals sign and its bindings, separated by commas: any of them works;\r\n"
    "# A + B: both pressed together. Empty: the action is not bound.\r\n"
    "#   KEY_<name>                  a key (A to Z, 0 to 9, F1 to F24, KP0 to KP9, Left, Right, Up, Down,\r\n"
    "#                               Space, Return, Escape, Backspace, LShift, RShift, LCtrl, RCtrl, LAlt,\r\n"
    "#                               RAlt, Insert, Delete, Home, End, PageUp, PageDown, Comma, Period), read\r\n"
    "#                               only while the game's window has the focus\r\n"
    "#   JOY<n>_BUTTON_<b>           button b of player n's controller, numbered from 0 as SDL does (the\r\n"
    "#                               button Windows and vJoy call 1 is JOY0_BUTTON_0)\r\n"
    "#   JOY<n>_HAT<h>_UP            a hat's direction: _UP, _DOWN, _LEFT, _RIGHT\r\n"
    "#   JOY<n>_AXIS_<a>             axis a, from 0 (X, Y, Z, RX, RY, RZ, sliders)\r\n"
    "#   GC<n>_BUTTON_<name>         a gamepad's button: A, B, X, Y, BACK, START, GUIDE, LEFTSTICK,\r\n"
    "#                               RIGHTSTICK, LEFTSHOULDER, RIGHTSHOULDER, DPADUP, DPADDOWN, DPADLEFT,\r\n"
    "#                               DPADRIGHT\r\n"
    "#   GC<n>_AXIS_<name>           a gamepad's axis: LEFTX, LEFTY, RIGHTX, RIGHTY, LEFTTRIGGER,\r\n"
    "#                               RIGHTTRIGGER\r\n"
    "# An axis can end with: _INVERTED (turned over); _POSITIVE or _NEGATIVE (half of it as a button,\r\n"
    "# pressed past its middle); _POSITIVE_HALF or _NEGATIVE_HALF (half of it as a pedal, 0 at the middle);\r\n"
    "# _POSITIVE_SIDE or _NEGATIVE_SIDE (the same for a pedal resting in the middle of its axis, as\r\n"
    "# BackForceFeeder's vJoy pedals).\r\n"
    "# <n> is the player, from 0: JOY0 and GC0 are player 1's controller ([ControllerGUIDs] P1_GUID), the\r\n"
    "# other controllers follow in the order Windows gives them.\r\n"
    "\r\n"
    "[Config]\r\n"
    "# Dead zone of the steering wheel's axis, 0 to 32767 (32767 is the whole axis). Default: 500\r\n"
    "Steer_DeadZone = 500\r\n"
    "\r\n"
    "# Dead zone of the accelerator pedal's axis, 0 to 32767. Default: 500\r\n"
    "Gas_DeadZone = 500\r\n"
    "\r\n"
    "# Dead zone of the brake pedal's axis, 0 to 32767. Default: 500\r\n"
    "Brake_DeadZone = 500\r\n"
    "\r\n"
    "# A key or a button on an axis or a pedal (P1_Steer_Left, P1_Gas_Digital...): milliseconds to take it\r\n"
    "# all the way, as MAME's keys on an analog control; 0 at once. Default: 500\r\n"
    "Axis_Key_Ramp = 500\r\n"
    "\r\n"
    "# The same, back to the middle (or released) when let go or turned the other way. Default: 250\r\n"
    "Axis_Key_Return = 250\r\n"
    "\r\n"
    "# Force feedback strength, in percent of the game's force. Default: 100\r\n"
    "FFB_Strength = 100\r\n"
    "\r\n"
    "# 1 turns the force feedback's direction over, for a wheel that pushes the wrong way. Default: 0\r\n"
    "FFB_Invert = 0\r\n"
    "\r\n"
    "# The device the force feedback goes to: AUTO (player 1's wheel) or a device's name as the system\r\n"
    "# gives it (\"vJoy Device\"); while it is not connected, player 1's wheel. Default: AUTO\r\n"
    "FFB_Device = AUTO\r\n"
    "\r\n"
    "[Common]\r\n"
    "# The keys of the common actions are MAME's (F2 the test menu, 5 and 6 the coins, 1 and 2 the start\r\n"
    "# buttons, 9 and 0 the service buttons).\r\n"
    "#\r\n"
    "# The cabinet's test button (the game's test menu). Default: KEY_F2\r\n"
    "Test = KEY_F2\r\n"
    "\r\n"
    "# Player 1's coin. Default: KEY_5\r\n"
    "P1_Coin = KEY_5\r\n"
    "\r\n"
    "# Player 2's coin. Default: KEY_6\r\n"
    "P2_Coin = KEY_6\r\n"
    "\r\n"
    "# Player 1's start button. Default: KEY_1, GC0_BUTTON_START\r\n"
    "P1_Start = KEY_1, GC0_BUTTON_START\r\n"
    "\r\n"
    "# Player 2's start button. Default: KEY_2\r\n"
    "P2_Start = KEY_2\r\n"
    "\r\n"
    "# Player 1's service button. Default: KEY_9\r\n"
    "P1_Service = KEY_9\r\n"
    "\r\n"
    "# Player 2's service button. Default: KEY_0\r\n"
    "P2_Service = KEY_0\r\n"
    "\r\n"
    "# Ends the game and the programs started with it, as the settings menu's quit button. Default:\r\n"
    "# KEY_Escape, GC0_BUTTON_START + GC0_BUTTON_BACK\r\n"
    "ExitGame = KEY_Escape, GC0_BUTTON_START + GC0_BUTTON_BACK\r\n"
    "\r\n"
    "[Driving]\r\n"
    "# The steering wheel turned fully left, as a button. Default: KEY_Left\r\n"
    "P1_Steer_Left = KEY_Left\r\n"
    "\r\n"
    "# The steering wheel turned fully right, as a button. Default: KEY_Right\r\n"
    "P1_Steer_Right = KEY_Right\r\n"
    "\r\n"
    "# The accelerator pressed fully, as a button (left Ctrl: MAME's pedal 1). Default: KEY_Up, KEY_LCtrl\r\n"
    "P1_Gas_Digital = KEY_Up, KEY_LCtrl\r\n"
    "\r\n"
    "# The brake pressed fully, as a button. Default: KEY_Down\r\n"
    "P1_Brake_Digital = KEY_Down\r\n"
    "\r\n"
    "# The clutch pressed fully, as a button. Default: KEY_X\r\n"
    "P1_Clutch_Digital = KEY_X\r\n"
    "\r\n"
    "# Changes the view (Sega Rally 3, Daytona...). Default: KEY_V, GC0_BUTTON_Y\r\n"
    "ViewChange = KEY_V, GC0_BUTTON_Y\r\n"
    "\r\n"
    "# Handbrake (Sega Rally 3, Battle Gear 4...). Default: KEY_Space, GC0_BUTTON_X\r\n"
    "Handbrake = KEY_Space, GC0_BUTTON_X\r\n"
    "\r\n"
    "# Gear up, sequential shifter. Default: KEY_A, GC0_BUTTON_RIGHTSHOULDER\r\n"
    "GearUp = KEY_A, GC0_BUTTON_RIGHTSHOULDER, JOY0_BUTTON_4, JOY1_BUTTON_0\r\n"
    "\r\n"
    "# Gear down, sequential shifter. Default: KEY_Z, GC0_BUTTON_LEFTSHOULDER\r\n"
    "GearDown = KEY_Z, GC0_BUTTON_LEFTSHOULDER, JOY0_BUTTON_5, JOY1_BUTTON_1\r\n"
    "\r\n"
    "# Hazard lights button (Taito games: Battle Gear 4...). Default: KEY_H\r\n"
    "Hazard = KEY_H\r\n"
    "\r\n"
    "# Overtake button, a signal to the others: headlights (Taito games), horn (Let's Go Safari), bill\r\n"
    "# (SnoCross), chatter (Cars). Default: KEY_O, GC0_BUTTON_B\r\n"
    "Overtake = KEY_O, GC0_BUTTON_B\r\n"
    "\r\n"
    "# Nitro or boost button (GRID and DiRT Showdown's boost too). Default: KEY_LShift, GC0_BUTTON_A\r\n"
    "Nitro = KEY_LShift, GC0_BUTTON_A\r\n"
    "\r\n"
    "# Nitro on the shifter (Taito games). Default: KEY_J\r\n"
    "ShiftNitro = KEY_J\r\n"
    "\r\n"
    "# The game's action button: an item, a weapon, a jump (GTI Club 3, Mario Kart DX, Sonic & Sega\r\n"
    "# All-Stars Racing, Wangan Midnight, the Raw Thrills games; the Taito games' lever, Let's Go\r\n"
    "# Safari's firework). Default: KEY_C\r\n"
    "Action = KEY_C\r\n"
    "\r\n"
    "# Card held on the reader or put in the card unit (Aime: Sega ALLS games, SWDC, Initial D Zero; Initial D 6, 7 and 8's card;\r\n"
    "# Batman: the player's profile opened by its Aime card). Default: KEY_Insert\r\n"
    "P1_Card = KEY_Insert\r\n"
    "\r\n"
    "# Pauses the game, as its own pause button (the Codemasters games: GRID, DiRT Showdown). Default: KEY_P\r\n"
    "Pause = KEY_P\r\n"
    "\r\n"
    "# Puts the car back on the track (GRID, DiRT Showdown). Default: KEY_Backspace\r\n"
    "ResetCar = KEY_Backspace\r\n"
    "\r\n"
    "# Instant replay (GRID, DiRT Showdown). Default: KEY_I\r\n"
    "Replay = KEY_I\r\n"
    "\r\n"
    "# Looks behind (GRID, DiRT Showdown). Default: KEY_L\r\n"
    "LookBack = KEY_L\r\n"
    "\r\n"
    "# Next music, or the music button (GRID, DiRT Showdown, the Raw Thrills games). Default: KEY_T\r\n"
    "MusicUp = KEY_T\r\n"
    "\r\n"
    "# Previous music (GRID, DiRT Showdown). Default: KEY_G\r\n"
    "MusicDown = KEY_G\r\n"
    "\r\n"
    "# Volume up, the cabinet's volume button (the Raw Thrills games). Default: KEY_8\r\n"
    "VolumeUp = KEY_8\r\n"
    "\r\n"
    "# Volume down (the Raw Thrills games). Default: KEY_7\r\n"
    "VolumeDown = KEY_7\r\n"
    "\r\n"
    "# Puts the player's NESYS entry key in the cabinet's reader, or takes it out (Battle Gear 4\r\n"
    "# Tuned). Default: KEY_K\r\n"
    "EntryKey = KEY_K\r\n"
    "\r\n"
    "# Selection up, in the menus of the games that have selection buttons. Default: KEY_PageUp\r\n"
    "SelectUp = KEY_PageUp\r\n"
    "\r\n"
    "# Selection down. Default: KEY_PageDown\r\n"
    "SelectDown = KEY_PageDown\r\n"
    "\r\n"
    "# Selection left. Default: KEY_Home\r\n"
    "SelectLeft = KEY_Home\r\n"
    "\r\n"
    "# Selection right. Default: KEY_End\r\n"
    "SelectRight = KEY_End\r\n"
    "\r\n"
    "# Selection confirmed. Default: KEY_Return\r\n"
    "SelectEnter = KEY_Return\r\n"
    "\r\n"
    "# The menus' UP button of Initial D 6, 7, 8, Zero and THE ARCADE, besides SelectUp (apart from it: Sega\r\n"
    "# World Drivers Championship and Road Fighters 3D read SelectUp with View1, already on the d-pad).\r\n"
    "# Default: GC0_BUTTON_DPADUP\r\n"
    "MenuUp = GC0_BUTTON_DPADUP\r\n"
    "\r\n"
    "# The menus' DOWN button of Initial D, besides SelectDown. Default: GC0_BUTTON_DPADDOWN\r\n"
    "MenuDown = GC0_BUTTON_DPADDOWN\r\n"
    "\r\n"
    "# The menus' LEFT button of Initial D, besides SelectLeft. Default: GC0_BUTTON_DPADLEFT\r\n"
    "MenuLeft = GC0_BUTTON_DPADLEFT\r\n"
    "\r\n"
    "# The menus' RIGHT button of Initial D, besides SelectRight. Default: GC0_BUTTON_DPADRIGHT\r\n"
    "MenuRight = GC0_BUTTON_DPADRIGHT\r\n"
    "\r\n"
    "# View button 1, red (Daytona, Sega Racing Classic...); also Sega World Drivers Championship's red\r\n"
    "# button and Let's Go Safari's course button 1. Default: KEY_B, GC0_BUTTON_DPADUP\r\n"
    "View1 = KEY_B, GC0_BUTTON_DPADUP\r\n"
    "\r\n"
    "# View button 2, blue; also Sega World Drivers Championship's blue button and Let's Go Safari's\r\n"
    "# course button 2. Default: KEY_N, GC0_BUTTON_DPADRIGHT\r\n"
    "View2 = KEY_N, GC0_BUTTON_DPADRIGHT\r\n"
    "\r\n"
    "# View button 3, yellow; also Sega World Drivers Championship's yellow button and Let's Go Safari's\r\n"
    "# course button 3. Default: KEY_M, GC0_BUTTON_DPADDOWN\r\n"
    "View3 = KEY_M, GC0_BUTTON_DPADDOWN\r\n"
    "\r\n"
    "# View button 4, green; also Sega World Drivers Championship's green button and Let's Go Safari's\r\n"
    "# course button 4. Default: KEY_Comma, GC0_BUTTON_DPADLEFT\r\n"
    "View4 = KEY_Comma, GC0_BUTTON_DPADLEFT\r\n"
    "\r\n"
    "# H shifter, 1st gear (held while in gear). Default: KEY_Q\r\n"
    "Gear1 = KEY_Q\r\n"
    "\r\n"
    "# H shifter, 2nd gear. Default: KEY_W\r\n"
    "Gear2 = KEY_W\r\n"
    "\r\n"
    "# H shifter, 3rd gear. Default: KEY_E\r\n"
    "Gear3 = KEY_E\r\n"
    "\r\n"
    "# H shifter, 4th gear. Default: KEY_R\r\n"
    "Gear4 = KEY_R\r\n"
    "\r\n"
    "# H shifter, 5th gear. Default: KEY_Y\r\n"
    "Gear5 = KEY_Y\r\n"
    "\r\n"
    "# H shifter, 6th gear. Default: KEY_U\r\n"
    "Gear6 = KEY_U\r\n"
    "\r\n"
    "# A real Initial D lever pushed up, held as it is (Initial D 6, 7 and 8: their lever is sequential, up\r\n"
    "# shifts up; the lever on an encoder, not the menus' buttons: SelectUp...). Default: none\r\n"
    "LeverUp =\r\n"
    "\r\n"
    "# The lever pulled down (shifts down). Default: none\r\n"
    "LeverDown =\r\n"
    "\r\n"
    "# Left foot pedal of a motorbike (Frenzy Express). Default: KEY_Z, GC0_BUTTON_LEFTSHOULDER\r\n"
    "PedalLeft = KEY_Z, GC0_BUTTON_LEFTSHOULDER\r\n"
    "\r\n"
    "# Right foot pedal of a motorbike (Frenzy Express). Default: KEY_X, GC0_BUTTON_RIGHTSHOULDER\r\n"
    "PedalRight = KEY_X, GC0_BUTTON_RIGHTSHOULDER\r\n"
    "\r\n"
    "# Stops the motion seat (Crazy Ride's \"Pause Seat Motion\", Wasteland Racers 2071's STOP).\r\n"
    "# Default: KEY_Delete\r\n"
    "SeatStop = KEY_Delete\r\n"
    "\r\n"
    "# Windscreen wiper (Let's Go Safari). Default: KEY_F\r\n"
    "Wiper = KEY_F\r\n"
    "\r\n"
    "# The steering wheel, an axis turned left to right (a gamepad's left stick, else the first\r\n"
    "# controller's X). Default: GC0_AXIS_LEFTX, JOY0_AXIS_0\r\n"
    "P1_Steer = GC0_AXIS_LEFTX, JOY0_AXIS_0\r\n"
    "\r\n"
    "# The accelerator pedal: a gamepad's right trigger, else the first controller's Y from its middle\r\n"
    "# (released) to its low end (pressed), as BackForceFeeder's vJoy. Default: GC0_AXIS_RIGHTTRIGGER,\r\n"
    "# JOY0_AXIS_1_NEGATIVE_SIDE\r\n"
    "P1_Gas = GC0_AXIS_RIGHTTRIGGER, JOY0_AXIS_1_NEGATIVE_SIDE\r\n"
    "\r\n"
    "# The brake pedal: a gamepad's left trigger, else the first controller's Z from its middle (released)\r\n"
    "# to its low end (pressed). Default: GC0_AXIS_LEFTTRIGGER, JOY0_AXIS_2_NEGATIVE_SIDE\r\n"
    "P1_Brake = GC0_AXIS_LEFTTRIGGER, JOY0_AXIS_2_NEGATIVE_SIDE\r\n"
    "\r\n"
    "# The clutch pedal (Battle Gear 4 Tuned's Pro cabinet): an axis, as the brake's (JOY0_AXIS_3_NEGATIVE_SIDE:\r\n"
    "# the first controller's fourth axis from its middle to its low end). Default: none, the clutch\r\n"
    "# taken from P1_Clutch_Digital; bound with \"Lier\" on the controller's page\r\n"
    "P1_Clutch =\r\n"
    "\r\n"
    "[ControllerGUIDs]\r\n"
    "# P1_GUID, P2_GUID...: player <n>'s controller by its SDL GUID (the log gives each controller's), written\r\n"
    "# by hand. None: the controllers in the order Windows gives them.\r\n";

void wl_ctl_trim(char *s)
{
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = 0;
    size_t b = 0;
    while (s[b] == ' ' || s[b] == '\t')
        b++;
    memmove(s, s + b, n - b + 1);
}

// A key's place in a new controls.ini's section (g_wlControlsDefaults), the keys it lacks after them all
int wl_ctl_default_order(const char *section, const char *key)
{
    char line[256], current[64] = "";
    int order = 0;
    for (const char *d = g_wlControlsDefaults; *d;)
    {
        size_t n = strcspn(d, "\r\n");
        snprintf(line, sizeof line, "%.*s", (int)n, d);
        d += n;
        while (*d == '\r' || *d == '\n')
            d++;
        if (line[0] == '[')
        {
            snprintf(current, sizeof current, "%s", line + 1);
            char *end = strchr(current, ']');
            if (end)
                *end = 0;
            continue;
        }
        char *eq = strchr(line, '=');
        if (!eq || line[0] == '#' || _stricmp(current, section))
            continue;
        *eq = 0;
        wl_ctl_trim(line);
        if (!_stricmp(line, key))
            return order;
        order++;
    }
    return 100000;
}

int wl_ctl_default_row(const char *section, const char *key, char *out, size_t size)
{
    char line[256], current[64] = "";
    for (const char *d = g_wlControlsDefaults; *d;)
    {
        size_t n = strcspn(d, "\r\n");
        snprintf(line, sizeof line, "%.*s", (int)n, d);
        d += n;
        while (*d == '\r' || *d == '\n')
            d++;
        if (line[0] == '[')
        {
            snprintf(current, sizeof current, "%s", line + 1);
            char *end = strchr(current, ']');
            if (end)
                *end = 0;
            continue;
        }
        char *eq = strchr(line, '=');
        if (!eq || line[0] == '#' || _stricmp(current, section))
            continue;
        *eq = 0;
        wl_ctl_trim(line);
        if (_stricmp(line, key))
            continue;
        snprintf(out, size, "%s", eq + 1);
        wl_ctl_trim(out);
        return 1;
    }
    out[0] = 0;
    return 0;
}

// ------------------------------------------------------------------------------
// A source's state
// ------------------------------------------------------------------------------

double wl_ctl_source_axis(const WlSource *s, SDL_Joystick *joy, SDL_Gamepad *pad)
{
    double a = 0;
    if (s->kind == SRC_JOY_AXIS && joy)
        a = SDL_GetJoystickAxis(joy, s->index) / 32767.0;
    else if (s->kind == SRC_GC_AXIS && pad)
        a = SDL_GetGamepadAxis(pad, (SDL_GamepadAxis)s->index) / 32767.0;
    if (a < -1)
        a = -1;
    return s->inverted ? -a : a;
}

int wl_ctl_source_pressed(const WlSource *s, SDL_Joystick *joy, SDL_Gamepad *pad, int keyboard)
{
    switch (s->kind)
    {
    case SRC_KEY:
        return keyboard && (GetAsyncKeyState(s->index) & 0x8000);
    case SRC_JOY_BUTTON:
        return joy && SDL_GetJoystickButton(joy, s->index);
    case SRC_JOY_HAT:
        return joy && (SDL_GetJoystickHat(joy, s->index) & s->hatDir);
    case SRC_GC_BUTTON:
        return pad && SDL_GetGamepadButton(pad, (SDL_GamepadButton)s->index);
    default:
    {
        double a = wl_ctl_source_axis(s, joy, pad);
        return s->part == PART_NEGATIVE || s->part == PART_NEGATIVE_HALF ? a < -0.5 : a > 0.5;
    }
    }
}

// ------------------------------------------------------------------------------
// Devices: player n is the device whose GUID is P<n+1>_GUID, then the others in SDL's order
// ------------------------------------------------------------------------------

void wl_ctl_assign_players(const SDL_JoystickID *ids, int count, const wchar_t *ini, SDL_JoystickID players[WL_CTL_MAX_PLAYERS])
{
    memset(players, 0, sizeof(SDL_JoystickID) * WL_CTL_MAX_PLAYERS);
    int taken[64] = {0};
    char guid[64];
    for (int p = 0; p < WL_CTL_MAX_PLAYERS; p++)
    {
        wchar_t key[16], wguid[64];
        swprintf(key, 16, L"P%d_GUID", p + 1);
        if (!GetPrivateProfileStringW(L"ControllerGUIDs", key, L"", wguid, 64, ini))
            continue;
        if (!WideCharToMultiByte(CP_UTF8, 0, wguid, -1, guid, sizeof guid, NULL, NULL))
            continue;
        for (int i = 0; i < count && i < 64; i++)
        {
            char g[64];
            SDL_GUIDToString(SDL_GetJoystickGUIDForID(ids[i]), g, sizeof g);
            if (!taken[i] && !_stricmp(g, guid))
            {
                players[p] = ids[i];
                taken[i] = 1;
                break;
            }
        }
    }
    for (int i = 0, p = 0; i < count && i < 64; i++)
    {
        if (taken[i])
            continue;
        while (p < WL_CTL_MAX_PLAYERS && players[p])
            p++;
        if (p == WL_CTL_MAX_PLAYERS)
            break;
        players[p] = ids[i];
        taken[i] = 1;
    }
}

// ------------------------------------------------------------------------------
// The capture
// ------------------------------------------------------------------------------

// The first input of the device asked that changes, a key for the keyboard (-1), else a button, a
// hat or an axis of player n's device. An axis for the steering is the whole axis (_INVERTED when
// it was turned right, the left being asked), for a pedal its side from where it rested (or the
// whole axis, _INVERTED when it rested at the top), for a button half of it (_POSITIVE / _NEGATIVE)
int wl_ctl_capture_step(WlCaptureBase *base, SDL_Joystick *const joys[WL_CTL_MAX_PLAYERS], int device, int kind, int keyboard, char *out,
                        size_t size)
{
    if (!base->started)
    {
        memset(base, 0, sizeof *base);
        base->started = 1;
        for (int vk = 8; vk < 256; vk++)
            base->keys[vk] = (GetAsyncKeyState(vk) & 0x8000) != 0;
        for (int p = 0; p < WL_CTL_MAX_PLAYERS; p++)
        {
            SDL_Joystick *j = joys[p];
            for (int a = 0; j && a < SDL_GetNumJoystickAxes(j) && a < 16; a++)
                base->axes[p][a] = SDL_GetJoystickAxis(j, a) / 32767.0;
            for (int b = 0; j && b < SDL_GetNumJoystickButtons(j) && b < 64; b++)
                base->buttons[p][b] = SDL_GetJoystickButton(j, b);
            for (int h = 0; j && h < SDL_GetNumJoystickHats(j) && h < 4; h++)
                base->hats[p][h] = SDL_GetJoystickHat(j, h);
        }
        return 0;
    }

    char found[64] = "", name[32];
    if (device < 0 && keyboard)
        for (int vk = 8; vk < 256 && !found[0]; vk++)
        {
            int down = (GetAsyncKeyState(vk) & 0x8000) != 0;
            if (down && !base->keys[vk] && vk != VK_ESCAPE && wl_ctl_vk_name(vk, name, sizeof name))
                snprintf(found, sizeof found, "KEY_%s", name);
            if (!down)
                base->keys[vk] = 0;
        }

    static const char *dirs[] = {"UP", "RIGHT", "DOWN", "LEFT"};
    for (int p = 0; p < WL_CTL_MAX_PLAYERS && !found[0]; p++)
    {
        SDL_Joystick *j = joys[p];
        if (!j || p != device)
            continue;
        for (int b = 0; b < SDL_GetNumJoystickButtons(j) && b < 64 && !found[0]; b++)
            if (SDL_GetJoystickButton(j, b) && !base->buttons[p][b])
                snprintf(found, sizeof found, "JOY%d_BUTTON_%d", p, b);
        for (int h = 0; h < SDL_GetNumJoystickHats(j) && h < 4 && !found[0]; h++)
        {
            int now = SDL_GetJoystickHat(j, h) & ~base->hats[p][h];
            for (int d = 0; d < 4 && !found[0]; d++)
                if (now & (1 << d))
                    snprintf(found, sizeof found, "JOY%d_HAT%d_%s", p, h, dirs[d]);
        }
        for (int a = 0; a < SDL_GetNumJoystickAxes(j) && a < 16 && !found[0]; a++)
        {
            double a0 = base->axes[p][a], a1 = SDL_GetJoystickAxis(j, a) / 32767.0;
            if (fabs(a1 - a0) < 0.5)
                continue;
            const char *suffix;
            if (kind == WL_CAPTURE_STEERING)
                suffix = a1 < a0 ? "" : "_INVERTED"; // turned left: SDL's left is negative
            else if (kind == WL_CAPTURE_PEDAL)
                suffix = fabs(a0) > 0.8 ? (a0 > 0 ? "_INVERTED" : "") : (a1 > a0 ? "_POSITIVE_SIDE" : "_NEGATIVE_SIDE");
            else
                suffix = a1 > a0 ? "_POSITIVE" : "_NEGATIVE";
            snprintf(found, sizeof found, "JOY%d_AXIS_%d%s", p, a, suffix);
        }
    }
    if (!found[0])
        return 0;
    snprintf(out, size, "%s", found);
    base->started = 0;
    return 1;
}

// ------------------------------------------------------------------------------
// A section's rows
// ------------------------------------------------------------------------------

int wl_ctl_read_rows(const wchar_t *ini, const char *section, WlControlRow *rows, int max)
{
    if (!ini[0])
        return 0;
    static wchar_t all[32768];
    wchar_t ws[64];
    MultiByteToWideChar(CP_UTF8, 0, section, -1, ws, 64);
    if (!GetPrivateProfileSectionW(ws, all, sizeof all / sizeof all[0], ini))
        return 0;
    int n = 0;
    for (const wchar_t *line = all; *line && n < max; line += wcslen(line) + 1)
    {
        char text[4096]; // a value is cut at 511 bytes (WlControlRow)
        if (!WideCharToMultiByte(CP_UTF8, 0, line, -1, text, sizeof text, NULL, NULL))
            continue; // a line of more than 4095 bytes
        char *eq = strchr(text, '=');
        if (!eq || text[0] == ';' || text[0] == '#')
            continue;
        *eq = 0;
        snprintf(rows[n].key, sizeof rows[n].key, "%s", text);
        snprintf(rows[n].value, sizeof rows[n].value, "%s", eq + 1);
        wl_ctl_trim(rows[n].key);
        wl_ctl_trim(rows[n].value);
        if (rows[n].key[0])
            n++;
    }
    return n;
}

void wl_ctl_sort_rows(const char *section, WlControlRow *rows, int n)
{
    // In a new file's order (the clutch after the brake...), whatever the order of the user's file,
    // to which a new key is added at its section's end; the others after, in their own order
    static int order[256];
    for (int i = 0; i < n && i < 256; i++)
        order[i] = wl_ctl_default_order(section, rows[i].key);
    static WlControlRow moving;
    for (int i = 1; i < n && i < 256; i++)
    {
        int o = order[i], k = i;
        moving = rows[i];
        while (k > 0 && order[k - 1] > o)
        {
            rows[k] = rows[k - 1];
            order[k] = order[k - 1];
            k--;
        }
        rows[k] = moving;
        order[k] = o;
    }
}
