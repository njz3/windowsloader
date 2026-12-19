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

// The picker's controllers (pads.h): what the DLL's controls.cpp does for the Tab menu's controls
// page, on the picker's own thread, polled each frame while its settings window is open.

#include <windows.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "controlsini.h"
#include "pads.h"

struct Pad
{
    SDL_JoystickID id;
    SDL_Joystick *joy;
    SDL_Gamepad *pad;
    char name[128];
};

static Pad g_pads[WL_CTL_MAX_PLAYERS];
static wchar_t g_ini[MAX_PATH];
static HWND g_window;
static int g_open, g_readOnly, g_written;

static int g_capturing, g_captureDevice, g_captureKind, g_captureDone;
static char g_captured[64];
static WlCaptureBase g_base;

static void close_pads(void)
{
    for (int p = 0; p < WL_CTL_MAX_PLAYERS; p++)
    {
        if (g_pads[p].pad)
            SDL_CloseGamepad(g_pads[p].pad);
        else if (g_pads[p].joy)
            SDL_CloseJoystick(g_pads[p].joy);
        memset(&g_pads[p], 0, sizeof g_pads[p]);
    }
}

// As the DLL's open_devices: the GUIDs of [ControllerGUIDs], then SDL's order
static void open_pads(void)
{
    close_pads();
    int count = 0;
    SDL_JoystickID *ids = SDL_GetJoysticks(&count);
    if (!ids)
        return;
    SDL_JoystickID players[WL_CTL_MAX_PLAYERS];
    wl_ctl_assign_players(ids, count, g_ini, players);
    SDL_free(ids);
    for (int p = 0; p < WL_CTL_MAX_PLAYERS; p++)
    {
        Pad *d = &g_pads[p];
        d->id = players[p];
        if (!d->id)
            continue;
        if (SDL_IsGamepad(d->id))
        {
            d->pad = SDL_OpenGamepad(d->id);
            d->joy = d->pad ? SDL_GetGamepadJoystick(d->pad) : NULL;
        }
        if (!d->joy)
            d->joy = SDL_OpenJoystick(d->id);
        const char *name = SDL_GetJoystickNameForID(d->id);
        snprintf(d->name, sizeof d->name, "%s", name ? name : "?");
    }
    g_base.started = 0; // a capture going on notes the controllers again
}

void wl_pads_open(const wchar_t *ini, HWND window, int readOnly)
{
    wl_pads_close();
    wcsncpy_s(g_ini, MAX_PATH, ini, _TRUNCATE);
    g_window = window;
    g_readOnly = readOnly;
    // The picker in front reads them, as the game: its window has the focus anyway
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (!SDL_Init(SDL_INIT_JOYSTICK | SDL_INIT_GAMEPAD))
        return;
    g_open = 1;
    open_pads();
}

void wl_pads_close(void)
{
    if (!g_open)
        return;
    g_capturing = 0;
    close_pads();
    SDL_QuitSubSystem(SDL_INIT_JOYSTICK | SDL_INIT_GAMEPAD);
    g_open = 0;
}

void wl_pads_update(void)
{
    if (!g_open)
        return;
    // SDL_Init announces the controllers already opened again: only a change of the list opens them
    // again (closing and opening a device at once: vJoy's driver has been seen never to answer)
    int changed = 0;
    SDL_Event e;
    while (SDL_PollEvent(&e))
        if (e.type == SDL_EVENT_JOYSTICK_ADDED || e.type == SDL_EVENT_JOYSTICK_REMOVED)
        {
            int known = 0;
            for (int p = 0; p < WL_CTL_MAX_PLAYERS && !known; p++)
                known = g_pads[p].id == e.jdevice.which;
            changed |= (e.type == SDL_EVENT_JOYSTICK_ADDED) != known;
        }
    if (changed)
        open_pads();
    SDL_UpdateJoysticks();

    if (!g_capturing)
    {
        g_base.started = 0;
        return;
    }
    SDL_Joystick *joys[WL_CTL_MAX_PLAYERS];
    for (int p = 0; p < WL_CTL_MAX_PLAYERS; p++)
        joys[p] = g_pads[p].joy;
    char found[64];
    if (wl_ctl_capture_step(&g_base, joys, g_captureDevice, g_captureKind, GetForegroundWindow() == g_window, found, sizeof found))
    {
        snprintf(g_captured, sizeof g_captured, "%s", found);
        g_captureDone = 1;
        g_capturing = 0;
    }
}

int wl_pads_written(void)
{
    int w = g_written;
    g_written = 0;
    return w;
}

void wl_pads_key_down(WPARAM vk, LPARAM lp)
{
    if (!g_capturing || g_captureDevice >= 0 || vk == VK_ESCAPE)
        return;
    // The left or right one, as the capture's polling names them
    int extended = (lp & 0x01000000) != 0;
    if (vk == VK_SHIFT)
        vk = MapVirtualKeyW((lp >> 16) & 0xFF, MAPVK_VSC_TO_VK_EX);
    else if (vk == VK_CONTROL)
        vk = extended ? VK_RCONTROL : VK_LCONTROL;
    else if (vk == VK_MENU)
        vk = extended ? VK_RMENU : VK_LMENU;
    char name[32];
    if (!wl_ctl_vk_name((int)vk, name, sizeof name))
        return;
    snprintf(g_captured, sizeof g_captured, "KEY_%s", name);
    g_captureDone = 1;
    g_capturing = 0;
}

// ------------------------------------------------------------------------------
// controlsini.h's settings view
// ------------------------------------------------------------------------------

int wl_controls_running(void)
{
    return g_open && !g_readOnly;
}

int wl_controls_devices(WlControlDevice *out, int max)
{
    int n = 0;
    if (n < max)
    {
        memset(&out[n], 0, sizeof out[n]);
        out[n].player = -1;
        n++;
    }
    for (int p = 0; p < WL_CTL_MAX_PLAYERS && n < max && g_open; p++)
    {
        if (!g_pads[p].joy)
            continue;
        WlControlDevice *d = &out[n++];
        memset(d, 0, sizeof *d);
        d->player = p;
        d->gamepad = g_pads[p].pad != NULL;
        snprintf(d->name, sizeof d->name, "%s", g_pads[p].name);
    }
    return n;
}

int wl_controls_rows(const char *section, WlControlRow *rows, int max)
{
    int n = wl_ctl_read_rows(g_ini, section, rows, max);
    wl_ctl_sort_rows(section, rows, n);
    return n;
}

void wl_controls_set_row(const char *section, const char *key, const char *value)
{
    if (g_readOnly || !g_ini[0])
        return;
    wchar_t ws[64], wk[96], wv[1024];
    MultiByteToWideChar(CP_UTF8, 0, section, -1, ws, 64);
    MultiByteToWideChar(CP_UTF8, 0, key, -1, wk, 96);
    MultiByteToWideChar(CP_UTF8, 0, value, -1, wv, 1024);
    if (WritePrivateProfileStringW(ws, wk, wv, g_ini))
        g_written = 1;
}

int wl_controls_default_row(const char *section, const char *key, char *out, size_t size)
{
    return wl_ctl_default_row(section, key, out, size);
}

int wl_controls_input_state(const char *token, int *on, int *raw)
{
    *on = 0;
    *raw = 0;
    char t[192];
    snprintf(t, sizeof t, "%s", token);
    WlSource parts[3];
    int count = 0;
    char *ctx = NULL;
    for (char *part = strtok_s(t, "+", &ctx); part && count < 3; part = strtok_s(NULL, "+", &ctx))
        if (wl_ctl_parse_source(part, &parts[count]))
            count++;
    if (!count || !g_open)
        return 0;
    int keyboard = GetForegroundWindow() == g_window;
    const WlSource *s = &parts[0];
    if (count == 1 && (s->kind == SRC_JOY_AXIS || s->kind == SRC_GC_AXIS) && s->part != PART_POSITIVE && s->part != PART_NEGATIVE)
    {
        Pad *d = &g_pads[s->player < WL_CTL_MAX_PLAYERS ? s->player : 0];
        if (s->kind == SRC_JOY_AXIS && d->joy)
            *raw = SDL_GetJoystickAxis(d->joy, s->index);
        else if (d->pad)
            *raw = SDL_GetGamepadAxis(d->pad, (SDL_GamepadAxis)s->index);
        return d->joy ? 2 : 0;
    }
    *on = 1;
    for (int i = 0; i < count; i++)
    {
        Pad *d = &g_pads[parts[i].player < WL_CTL_MAX_PLAYERS ? parts[i].player : 0];
        *on = *on && wl_ctl_source_pressed(&parts[i], d->joy, d->pad, keyboard);
    }
    return 1;
}

void wl_controls_capture(int player, int kind)
{
    g_captureDone = 0;
    g_captureDevice = player;
    g_captureKind = kind;
    g_base.started = 0;
    g_capturing = g_open && !g_readOnly;
}

int wl_controls_capture_result(char *out, size_t size)
{
    if (!g_captureDone)
        return 0;
    snprintf(out, size, "%s", g_captured);
    g_captureDone = 0;
    return 1;
}

void wl_controls_capture_cancel(void)
{
    g_capturing = 0;
}
