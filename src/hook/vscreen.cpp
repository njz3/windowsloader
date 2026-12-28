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

// The virtual screen (vscreen.h): the primary screen's size told to the game as W x H wherever it
// asks, its modes' lists holding that mode. A game is one screen: the primary one is the one
// changed, at 0,0. Asked by windowsloader itself or by Windows (wl_is_system_caller), or while
// windowsloader works (wl_busy), the real answers.

#include <windows.h>
#include <d3d9.h>
#include <dxgi1_2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hooks.h"
#include "log.h"
#include "vscreen.h"

static int g_minW, g_minH;             // the game's minimum (wl_vscreen_minimum), 0: none known (AUTO then the real screen)
static volatile LONG g_w, g_h;          // the screen told, 0 when the real one
static volatile LONG g_modeW, g_modeH;  // the mode added to the modes' lists: the game's picture, else the
                                        // screen told, or AUTO's minimum on a larger screen (0: none)
static int g_pictureW, g_pictureH;      // the size the game looks for in the modes' lists (wl_vscreen_picture), 0: none
static int g_realW, g_realH;
static wchar_t g_primary[CCHDEVICENAME]; // the primary screen's device name (\\.\DISPLAY1)
#define WL_D3D9_SIZES 8
static int g_d3d9W[WL_D3D9_SIZES], g_d3d9H[WL_D3D9_SIZES]; // the sizes a game looks for in Direct3D 9's
static int g_d3d9Count;                                     // modes (wl_vscreen_d3d9_size)

static int game_caller(const void *caller)
{
    return !wl_busy() && !wl_is_system_caller(caller);
}

// The game told the screen's size
static int game_asks(const void *caller)
{
    return g_w && game_caller(caller);
}

// The game given the modes' lists with the added one
static int game_lists(const void *caller)
{
    return g_modeW && game_caller(caller);
}

void wl_vscreen_d3d9_size(int width, int height)
{
    if (width > 0 && height > 0 && g_d3d9Count < WL_D3D9_SIZES)
    {
        g_d3d9W[g_d3d9Count] = width;
        g_d3d9H[g_d3d9Count++] = height;
    }
}

void wl_vscreen_minimum(int width, int height)
{
    if (width > 0 && height > 0)
    {
        g_minW = width;
        g_minH = height;
    }
}

void wl_vscreen_picture(int width, int height)
{
    if (width > 0 && height > 0)
    {
        g_pictureW = width;
        g_pictureH = height;
    }
}

int wl_vscreen_size(int *width, int *height)
{
    if (width)
        *width = g_w;
    if (height)
        *height = g_h;
    return g_w != 0;
}

static int primary_device(const char *a, const wchar_t *w)
{
    if ((!a || !*a) && (!w || !*w))
        return 1;
    if (w)
        return !_wcsicmp(w, g_primary);
    wchar_t c[CCHDEVICENAME];
    MultiByteToWideChar(CP_ACP, 0, a, -1, c, CCHDEVICENAME);
    return !_wcsicmp(c, g_primary);
}

// ------------------------------------------------------------------------------
// Windows' answers
// ------------------------------------------------------------------------------

// GetSystemMetrics is system.cpp's hook (one hook per function: a second one on it is never made),
// which asks here
int wl_vscreen_metric(int index, const void *caller, int *value)
{
    if (!game_asks(caller))
        return 0;
    switch (index)
    {
    case SM_CXSCREEN:
    case SM_CXVIRTUALSCREEN:
    case SM_CXFULLSCREEN:
        *value = g_w;
        return 1;
    case SM_CYSCREEN:
    case SM_CYVIRTUALSCREEN:
    case SM_CYFULLSCREEN:
        *value = g_h;
        return 1;
    }
    return 0;
}

// The modes of the primary screen: the real ones, then the added one when they lack it
static int g_modeCount = -1, g_modeThere;

static void count_modes(void)
{
    if (g_modeCount >= 0)
        return;
    DEVMODEW dm = {0};
    dm.dmSize = sizeof dm;
    int n = 0;
    while (EnumDisplaySettingsExW(NULL, n, &dm, 0)) // windowsloader's own call: the real list
    {
        if ((int)dm.dmPelsWidth == g_modeW && (int)dm.dmPelsHeight == g_modeH)
            g_modeThere = 1;
        n++;
    }
    g_modeCount = n;
}

// iMode: ENUM_CURRENT_SETTINGS / ENUM_REGISTRY_SETTINGS (the size changed), past the real list (the added mode)
template <typename DM> static int mode_answer(DWORD mode, DM *dm, BOOL (*real)(DWORD, DM *), BOOL *ok)
{
    if (mode == ENUM_CURRENT_SETTINGS || mode == ENUM_REGISTRY_SETTINGS)
    {
        if (!g_w)
            return 0; // the real screen's
        *ok = real(mode, dm);
        if (*ok)
        {
            dm->dmPelsWidth = (DWORD)g_w;
            dm->dmPelsHeight = (DWORD)g_h;
        }
        return 1;
    }
    count_modes();
    if ((int)mode < g_modeCount || g_modeThere || (int)mode > g_modeCount)
        return 0; // the real answer (FALSE past the added mode)
    *ok = real(ENUM_CURRENT_SETTINGS, dm);
    if (*ok)
    {
        dm->dmPelsWidth = (DWORD)g_modeW;
        dm->dmPelsHeight = (DWORD)g_modeH;
    }
    return 1;
}

static BOOL(WINAPI *oEnumDisplaySettingsExA)(LPCSTR, DWORD, DEVMODEA *, DWORD);
static BOOL(WINAPI *oEnumDisplaySettingsExW)(LPCWSTR, DWORD, DEVMODEW *, DWORD);
static BOOL(WINAPI *oEnumDisplaySettingsA)(LPCSTR, DWORD, DEVMODEA *);
static BOOL(WINAPI *oEnumDisplaySettingsW)(LPCWSTR, DWORD, DEVMODEW *);
// The real answer, by the Ex function's original while the other's is not known yet (a module
// claiming EnumDisplaySettingsA gives its original at its first call, maybe after an Ex call)
static BOOL realA(DWORD mode, DEVMODEA *dm)
{
    return oEnumDisplaySettingsA ? oEnumDisplaySettingsA(NULL, mode, dm) : oEnumDisplaySettingsExA(NULL, mode, dm, 0);
}
static BOOL realW(DWORD mode, DEVMODEW *dm)
{
    return oEnumDisplaySettingsW ? oEnumDisplaySettingsW(NULL, mode, dm) : oEnumDisplaySettingsExW(NULL, mode, dm, 0);
}

// From system.cpp's SystemParametersInfo hook: SPI_GETWORKAREA, the whole virtual screen (Unreal
// Engine 4's display metrics read it with the screen's size)
void wl_vscreen_work_area(const void *caller, RECT *r)
{
    if (game_asks(caller))
        SetRect(r, 0, 0, g_w, g_h);
}

// A module that hooks EnumDisplaySettingsA itself (one hook per function: Codemasters' games) asks
// here first, with its original; vscreen's own hook on it then not made
static int g_claimedA;

void wl_vscreen_hooked_elsewhere_a(void)
{
    g_claimedA = 1;
}

int wl_vscreen_display_settings_a(LPCSTR device, DWORD mode, DEVMODEA *dm, const void *caller, BOOL(WINAPI *real)(LPCSTR, DWORD, DEVMODEA *),
                                  BOOL *ok)
{
    if (!oEnumDisplaySettingsA)
        oEnumDisplaySettingsA = real;
    return dm && game_lists(caller) && primary_device(device, NULL) && mode_answer(mode, dm, realA, ok);
}

static BOOL WINAPI hEnumDisplaySettingsExA(LPCSTR device, DWORD mode, DEVMODEA *dm, DWORD flags)
{
    BOOL ok;
    if (dm && game_lists(WL_CALLER) && primary_device(device, NULL) && mode_answer(mode, dm, realA, &ok))
        return ok;
    return oEnumDisplaySettingsExA(device, mode, dm, flags);
}

static BOOL WINAPI hEnumDisplaySettingsExW(LPCWSTR device, DWORD mode, DEVMODEW *dm, DWORD flags)
{
    BOOL ok;
    if (dm && game_lists(WL_CALLER) && primary_device(NULL, device) && mode_answer(mode, dm, realW, &ok))
        return ok;
    return oEnumDisplaySettingsExW(device, mode, dm, flags);
}

static BOOL WINAPI hEnumDisplaySettingsA(LPCSTR device, DWORD mode, DEVMODEA *dm)
{
    BOOL ok;
    if (dm && game_lists(WL_CALLER) && primary_device(device, NULL) && mode_answer(mode, dm, realA, &ok))
        return ok;
    return oEnumDisplaySettingsA(device, mode, dm);
}

static BOOL WINAPI hEnumDisplaySettingsW(LPCWSTR device, DWORD mode, DEVMODEW *dm)
{
    BOOL ok;
    if (dm && game_lists(WL_CALLER) && primary_device(NULL, device) && mode_answer(mode, dm, realW, &ok))
        return ok;
    return oEnumDisplaySettingsW(device, mode, dm);
}

static void monitor_answer(MONITORINFO *mi)
{
    if (!(mi->dwFlags & MONITORINFOF_PRIMARY))
        return;
    SetRect(&mi->rcMonitor, 0, 0, g_w, g_h);
    mi->rcWork = mi->rcMonitor;
}

static BOOL(WINAPI *oGetMonitorInfoA)(HMONITOR, LPMONITORINFO);
static BOOL WINAPI hGetMonitorInfoA(HMONITOR m, LPMONITORINFO mi)
{
    BOOL ok = oGetMonitorInfoA(m, mi);
    if (ok && mi && game_asks(WL_CALLER))
        monitor_answer(mi);
    return ok;
}

static BOOL(WINAPI *oGetMonitorInfoW)(HMONITOR, LPMONITORINFO);
static BOOL WINAPI hGetMonitorInfoW(HMONITOR m, LPMONITORINFO mi)
{
    BOOL ok = oGetMonitorInfoW(m, mi);
    if (ok && mi && game_asks(WL_CALLER))
        monitor_answer(mi);
    return ok;
}

static int(WINAPI *oGetDeviceCaps)(HDC, int);
static int WINAPI hGetDeviceCaps(HDC dc, int index)
{
    if ((index == HORZRES || index == VERTRES || index == DESKTOPHORZRES || index == DESKTOPVERTRES) && game_asks(WL_CALLER) &&
        oGetDeviceCaps(dc, TECHNOLOGY) == DT_RASDISPLAY)
        return index == HORZRES || index == DESKTOPHORZRES ? g_w : g_h;
    return oGetDeviceCaps(dc, index);
}

static WlHook g_hooks[] = {
    WL_HOOK(L"user32.dll", EnumDisplaySettingsA),
    WL_HOOK(L"user32.dll", EnumDisplaySettingsW),
    WL_HOOK(L"user32.dll", EnumDisplaySettingsExA),
    WL_HOOK(L"user32.dll", EnumDisplaySettingsExW),
    WL_HOOK(L"user32.dll", GetMonitorInfoA),
    WL_HOOK(L"user32.dll", GetMonitorInfoW),
    WL_HOOK(L"gdi32.dll", GetDeviceCaps),
};

// Its hooks, but those another module made already (wl_vscreen_hooked_elsewhere_a)
static WlHook g_active[sizeof g_hooks / sizeof g_hooks[0]];

static void add_hooks(void)
{
    int n = 0;
    for (int i = 0; i < (int)(sizeof g_hooks / sizeof g_hooks[0]); i++)
        if (!(g_claimedA && !strcmp(g_hooks[i].name, "EnumDisplaySettingsA")))
            g_active[n++] = g_hooks[i];
    wl_hooks_add(g_active, n);
}

void wl_vscreen_settings(const char *value)
{
    static int done; // once: the settings may be read again (the menu's saving)
    if (done++ || !value || (!*value && !g_pictureW))
        return;
    if (!*value)
        value = "AUTO"; // emptied by hand
    MONITORINFOEXW mi = {0};
    mi.cbSize = sizeof mi;
    if (!GetMonitorInfoW(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi))
        return;
    g_realW = mi.rcMonitor.right - mi.rcMonitor.left;
    g_realH = mi.rcMonitor.bottom - mi.rcMonitor.top;
    wcscpy_s(g_primary, CCHDEVICENAME, mi.szDevice);
    int w = 0, h = 0, size = sscanf_s(value, "%d %*1[xX*] %d", &w, &h) == 2 && w > 0 && h > 0;
    if (!size)
    {
        w = h = 0; // "1280" alone would leave a screen 0 pixel high
        if (_stricmp(value, "OFF") && _stricmp(value, "AUTO"))
            wl_log("vscreen: VIRTUAL_DISPLAY \"%s\" is not a size (1280x720), AUTO nor OFF: taken as AUTO", value);
    }
    if (!_stricmp(value, "OFF") || size)
        ;
    else if (g_minW && (g_realW < g_minW || g_realH < g_minH)) // AUTO
        w = g_minW, h = g_minH;
    if (!w || (w == g_realW && h == g_realH))
    {
        // The size the game cannot do without in the modes' lists: whatever the setting, the real
        // screen's own size and OFF included
        if (g_pictureW && !(g_pictureW == g_realW && g_pictureH == g_realH))
        {
            InterlockedExchange(&g_modeW, g_pictureW);
            InterlockedExchange(&g_modeH, g_pictureH);
            add_hooks();
            wl_log("vscreen: VIRTUAL_DISPLAY %s: the real screen, %dx%d; the game's picture, %dx%d, added to the modes' lists when they lack it", value,
                   g_realW, g_realH, g_pictureW, g_pictureH);
            return;
        }
        // AUTO on a screen large enough: the game's size added to the modes' lists, for a game that
        // looks for it there (Sonic & Sega All-Stars Racing's 1280x720 at 60 Hz, missing from a
        // cabinet's virtual screen at 1920x1080), the screen's own size told
        if (!w && _stricmp(value, "OFF") && g_minW && !(g_minW == g_realW && g_minH == g_realH))
        {
            InterlockedExchange(&g_modeW, g_minW);
            InterlockedExchange(&g_modeH, g_minH);
            add_hooks();
            wl_log("vscreen: VIRTUAL_DISPLAY %s: the real screen, %dx%d; the game's %dx%d added to the modes' lists when they lack it", value,
                   g_realW, g_realH, g_minW, g_minH);
            return;
        }
        wl_log("vscreen: VIRTUAL_DISPLAY %s: the real screen, %dx%d (the game's minimum %dx%d)", value, g_realW, g_realH, g_minW, g_minH);
        return;
    }
    InterlockedExchange(&g_w, w);
    InterlockedExchange(&g_h, h);
    InterlockedExchange(&g_modeW, g_pictureW ? g_pictureW : w);
    InterlockedExchange(&g_modeH, g_pictureH ? g_pictureH : h);
    add_hooks();
    wl_log("vscreen: VIRTUAL_DISPLAY %s: the game is told a %dx%d screen (it is %dx%d; the game's minimum %dx%d); its picture put on the "
           "real one by [Display]",
           value, w, h, g_realW, g_realH, g_minW, g_minH);
}

// ------------------------------------------------------------------------------
// Direct3D 9: the adapter's modes and its mode
// ------------------------------------------------------------------------------

static UINT(STDMETHODCALLTYPE *oGetAdapterModeCount)(IDirect3D9 *, UINT, D3DFORMAT);
static HRESULT(STDMETHODCALLTYPE *oEnumAdapterModes)(IDirect3D9 *, UINT, D3DFORMAT, UINT, D3DDISPLAYMODE *);
static HRESULT(STDMETHODCALLTYPE *oGetAdapterDisplayMode)(IDirect3D9 *, UINT, D3DDISPLAYMODE *);

// A mode added to Direct3D 9's list
typedef struct
{
    UINT width, height, rate;
} WlMode9;
#define WL_MODES9 (2 * (1 + WL_D3D9_SIZES))

// The game given Direct3D 9's modes with the added ones: the virtual screen's, or the sizes its module named
static int game_lists9(const void *caller)
{
    return (g_modeW || g_d3d9Count) && game_caller(caller);
}

// The added modes for a format, each one the list lacks; the real count in n. Each size, the virtual screen's
// then those its module named, at the screen's rate and at 60 Hz: Sonic & Sega All-Stars Racing
// looks for Settings.ini's SCREEN_WIDTH x SCREEN_HEIGHT at SCREEN_REFRESH, 60, among the X8R8G8B8
// modes (+0x2ec4: "Invalid Game Resolution"); Need for Speed Underground for its sizes (640x480 to
// 1280x1024), and runs past its table when the list has none of them (a screen that lists only its own
// size)
static int d3d9_ours_real(IDirect3D9 *d3d, UINT adapter, D3DFORMAT format, UINT *n, WlMode9 ours[WL_MODES9])
{
    *n = oGetAdapterModeCount(d3d, adapter, format);
    if (!*n)
        return 0;
    D3DDISPLAYMODE cur;
    UINT want[2] = {60, 0};
    int count = 0;
    if (SUCCEEDED(oGetAdapterDisplayMode(d3d, adapter, &cur)) && cur.RefreshRate && cur.RefreshRate != 60)
        want[1] = cur.RefreshRate;
    int sizes = 0, w[1 + WL_D3D9_SIZES], h[1 + WL_D3D9_SIZES];
    if (g_modeW)
        w[sizes] = g_modeW, h[sizes++] = g_modeH;
    for (int s = 0; s < g_d3d9Count; s++)
        w[sizes] = g_d3d9W[s], h[sizes++] = g_d3d9H[s];
    for (int s = 0; s < sizes; s++)
        for (int k = 0; k < 2; k++)
        {
            if (!want[k])
                continue;
            int there = 0;
            for (int o = 0; o < count && !there; o++)
                there = (int)ours[o].width == w[s] && (int)ours[o].height == h[s] && ours[o].rate == want[k];
            for (UINT i = 0; i < *n && !there; i++)
            {
                D3DDISPLAYMODE m;
                there = SUCCEEDED(oEnumAdapterModes(d3d, adapter, format, i, &m)) && (int)m.Width == w[s] && (int)m.Height == h[s] &&
                        m.RefreshRate == want[k];
            }
            if (!there)
                ours[count].width = (UINT)w[s], ours[count].height = (UINT)h[s], ours[count++].rate = want[k];
        }
    return count;
}

// Windows' compatibility shim (apphelp.dll, there on some runs only), between the game and Direct3D 9,
// asks for the modes again inside our own questions, and counts as the game: each answer asked them anew
// until the stack was full (Dirty Drivin' closed at its start, one run in a few). Busy: ours answered plainly
static int d3d9_ours(IDirect3D9 *d3d, UINT adapter, D3DFORMAT format, UINT *n, WlMode9 ours[WL_MODES9])
{
    wl_busy_enter();
    int count = d3d9_ours_real(d3d, adapter, format, n, ours);
    wl_busy_leave();
    return count;
}

static UINT STDMETHODCALLTYPE hGetAdapterModeCount(IDirect3D9 *d3d, UINT adapter, D3DFORMAT format)
{
    if (adapter != D3DADAPTER_DEFAULT || !game_lists9(WL_CALLER))
        return oGetAdapterModeCount(d3d, adapter, format);
    UINT n;
    WlMode9 ours[WL_MODES9];
    int count = d3d9_ours(d3d, adapter, format, &n, ours);
    return n + (UINT)count;
}

static HRESULT STDMETHODCALLTYPE hEnumAdapterModes(IDirect3D9 *d3d, UINT adapter, D3DFORMAT format, UINT index, D3DDISPLAYMODE *mode)
{
    if (adapter != D3DADAPTER_DEFAULT || !mode || !game_lists9(WL_CALLER))
        return oEnumAdapterModes(d3d, adapter, format, index, mode);
    UINT n;
    WlMode9 ours[WL_MODES9];
    int count = d3d9_ours(d3d, adapter, format, &n, ours);
    if (index < n || index >= n + (UINT)count)
        return oEnumAdapterModes(d3d, adapter, format, index, mode);
    HRESULT hr = oEnumAdapterModes(d3d, adapter, format, 0, mode); // its format, the added mode's size and rate
    if (SUCCEEDED(hr))
    {
        const WlMode9 *m = &ours[index - n];
        mode->Width = m->width;
        mode->Height = m->height;
        mode->RefreshRate = m->rate;
        static volatile LONG logged;
        if (InterlockedIncrement(&logged) <= WL_MODES9)
            wl_log("vscreen: Direct3D 9's modes: %ux%u at %u Hz added (format %d)", m->width, m->height, m->rate, (int)format);
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE hGetAdapterDisplayMode(IDirect3D9 *d3d, UINT adapter, D3DDISPLAYMODE *mode)
{
    HRESULT hr = oGetAdapterDisplayMode(d3d, adapter, mode);
    if (SUCCEEDED(hr) && mode && adapter == D3DADAPTER_DEFAULT && game_asks(WL_CALLER))
    {
        mode->Width = (UINT)g_w;
        mode->Height = (UINT)g_h;
    }
    return hr;
}

void wl_vscreen_d3d9(void *direct3d9)
{
    static int done;
    if ((!g_modeW && !g_d3d9Count) || !direct3d9 || done++)
        return;
    const char *why = g_modeW ? " (VIRTUAL_DISPLAY)" : " (the game's sizes)";
    char what[96];
    void **vt = vtable_of(direct3d9);
    snprintf(what, sizeof what, "IDirect3D9::GetAdapterModeCount%s", why);
    wl_hook_code(vt[6], (void *)hGetAdapterModeCount, (void **)&oGetAdapterModeCount, what);
    snprintf(what, sizeof what, "IDirect3D9::EnumAdapterModes%s", why);
    wl_hook_code(vt[7], (void *)hEnumAdapterModes, (void **)&oEnumAdapterModes, what);
    snprintf(what, sizeof what, "IDirect3D9::GetAdapterDisplayMode%s", why);
    wl_hook_code(vt[8], (void *)hGetAdapterDisplayMode, (void **)&oGetAdapterDisplayMode, what);
}

// ------------------------------------------------------------------------------
// DXGI: the output's place and its modes
// ------------------------------------------------------------------------------

static HRESULT(STDMETHODCALLTYPE *oOutputGetDesc)(IDXGIOutput *, DXGI_OUTPUT_DESC *);
static HRESULT(STDMETHODCALLTYPE *oGetDisplayModeList)(IDXGIOutput *, DXGI_FORMAT, UINT, UINT *, DXGI_MODE_DESC *);
static HRESULT(STDMETHODCALLTYPE *oFindClosestMatchingMode)(IDXGIOutput *, const DXGI_MODE_DESC *, DXGI_MODE_DESC *, IUnknown *);
static HRESULT(STDMETHODCALLTYPE *oGetDisplayModeList1)(IDXGIOutput1 *, DXGI_FORMAT, UINT, UINT *, DXGI_MODE_DESC1 *);

// The primary screen's output: the one at 0,0
static int primary_output(IDXGIOutput *out)
{
    DXGI_OUTPUT_DESC d;
    return SUCCEEDED(oOutputGetDesc(out, &d)) && d.DesktopCoordinates.left == 0 && d.DesktopCoordinates.top == 0;
}

static HRESULT STDMETHODCALLTYPE hOutputGetDesc(IDXGIOutput *out, DXGI_OUTPUT_DESC *d)
{
    HRESULT hr = oOutputGetDesc(out, d);
    if (SUCCEEDED(hr) && d && d->DesktopCoordinates.left == 0 && d->DesktopCoordinates.top == 0 && game_asks(WL_CALLER))
        SetRect(&d->DesktopCoordinates, 0, 0, g_w, g_h);
    return hr;
}

// A modes' list (DXGI_MODE_DESC or DXGI_MODE_DESC1) with the game's mode added when it lacks it, at
// its rank by size as in the system's lists: Batman (+0x86cb0) takes the first mode wider than its
// 1360x768 when it meets it before, makes its buffers that large (1600x900) and draws in their corner.
// Progressive, at 60 Hz and without a scaling named, what games look for: the list's first mode may be
// interlaced or slower
template <typename D, typename Out, typename Fn> static HRESULT modes_with_ours(Out *out, DXGI_FORMAT format, UINT flags, UINT *num, D *desc, Fn real)
{
    UINT n = 0;
    HRESULT hr = real(out, format, flags, &n, NULL);
    if (FAILED(hr) || !n)
        return real(out, format, flags, num, desc);
    D *all = (D *)calloc(n + 1, sizeof(D));
    if (!all)
        return real(out, format, flags, num, desc);
    UINT got = n;
    hr = real(out, format, flags, &got, all);
    int there = 0;
    for (UINT i = 0; SUCCEEDED(hr) && i < got && !there; i++)
        there = (int)all[i].Width == g_modeW && (int)all[i].Height == g_modeH &&
                all[i].ScanlineOrdering <= DXGI_MODE_SCANLINE_ORDER_PROGRESSIVE;
    if (FAILED(hr) || there)
    {
        free(all);
        return real(out, format, flags, num, desc);
    }
    UINT at = 0;
    while (at < got && ((int)all[at].Width < g_modeW || ((int)all[at].Width == g_modeW && (int)all[at].Height <= g_modeH)))
        at++;
    D ours = all[0];
    ours.Width = (UINT)g_modeW;
    ours.Height = (UINT)g_modeH;
    ours.RefreshRate = DXGI_RATIONAL{60, 1};
    ours.ScanlineOrdering = DXGI_MODE_SCANLINE_ORDER_PROGRESSIVE;
    ours.Scaling = DXGI_MODE_SCALING_UNSPECIFIED;
    memmove(all + at + 1, all + at, (got - at) * sizeof(D));
    all[at] = ours;
    got++;
    static volatile LONG logged;
    if (!InterlockedExchange(&logged, 1))
        wl_log("vscreen: DXGI's modes: %ux%u at 60 Hz added at rank %u of %u", ours.Width, ours.Height, at + 1, got);
    if (!desc)
        *num = got;
    else if (*num < got)
    {
        memcpy(desc, all, *num * sizeof(D));
        hr = DXGI_ERROR_MORE_DATA;
    }
    else
    {
        memcpy(desc, all, got * sizeof(D));
        *num = got;
        hr = S_OK;
    }
    free(all);
    return hr;
}

static HRESULT STDMETHODCALLTYPE hGetDisplayModeList(IDXGIOutput *out, DXGI_FORMAT format, UINT flags, UINT *num, DXGI_MODE_DESC *desc)
{
    if (!num || !game_lists(WL_CALLER) || !primary_output(out))
        return oGetDisplayModeList(out, format, flags, num, desc);
    return modes_with_ours(out, format, flags, num, desc, oGetDisplayModeList);
}

static HRESULT STDMETHODCALLTYPE hGetDisplayModeList1(IDXGIOutput1 *out, DXGI_FORMAT format, UINT flags, UINT *num, DXGI_MODE_DESC1 *desc)
{
    if (!num || !game_lists(WL_CALLER) || !primary_output(out))
        return oGetDisplayModeList1(out, format, flags, num, desc);
    return modes_with_ours(out, format, flags, num, desc, oGetDisplayModeList1);
}

static HRESULT STDMETHODCALLTYPE hFindClosestMatchingMode(IDXGIOutput *out, const DXGI_MODE_DESC *want, DXGI_MODE_DESC *closest, IUnknown *device)
{
    if (want && closest && (int)want->Width == g_modeW && (int)want->Height == g_modeH && game_lists(WL_CALLER) && primary_output(out))
    {
        *closest = *want;
        if (!closest->RefreshRate.Numerator || !closest->RefreshRate.Denominator)
            closest->RefreshRate = DXGI_RATIONAL{60, 1};
        if (closest->Format == DXGI_FORMAT_UNKNOWN)
            closest->Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        return S_OK;
    }
    return oFindClosestMatchingMode(out, want, closest, device);
}

void wl_vscreen_dxgi(void *dxgiFactory)
{
    static int done;
    if (!g_modeW || !dxgiFactory || done)
        return;
    IDXGIFactory *f = (IDXGIFactory *)dxgiFactory;
    IDXGIAdapter *ad = NULL;
    IDXGIOutput *out = NULL;
    wl_busy_enter();
    if (SUCCEEDED(f->EnumAdapters(0, &ad)) && ad && SUCCEEDED(ad->EnumOutputs(0, &out)) && out)
    {
        done = 1;
        void **vt = vtable_of(out);
        wl_hook_code(vt[7], (void *)hOutputGetDesc, (void **)&oOutputGetDesc, "IDXGIOutput::GetDesc (VIRTUAL_DISPLAY)");
        wl_hook_code(vt[8], (void *)hGetDisplayModeList, (void **)&oGetDisplayModeList, "IDXGIOutput::GetDisplayModeList (VIRTUAL_DISPLAY)");
        wl_hook_code(vt[9], (void *)hFindClosestMatchingMode, (void **)&oFindClosestMatchingMode,
                     "IDXGIOutput::FindClosestMatchingMode (VIRTUAL_DISPLAY)");
        IDXGIOutput1 *out1 = NULL;
        if (SUCCEEDED(out->QueryInterface(__uuidof(IDXGIOutput1), (void **)&out1)) && out1)
        {
            wl_hook_code(vtable_of(out1)[19], (void *)hGetDisplayModeList1, (void **)&oGetDisplayModeList1,
                         "IDXGIOutput1::GetDisplayModeList1 (VIRTUAL_DISPLAY)");
            out1->Release();
        }
        out->Release();
    }
    if (ad)
        ad->Release();
    wl_busy_leave();
}
