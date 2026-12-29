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

// Mario Kart Arcade GP DX's picture: WIDTH, HEIGHT and ASPECT_RATIO.
//
// The game draws its 3D at the size of its settings, 1360x768, with a camera that follows their shape:
// a wider picture shows more of the course. Four things are written for 1360x768 besides:
// - a few of the 3D's pictures (g_fixed);
// - the 2D, whose places are kept, in the middle (ortho); in a race its instruments go to the
//   picture's edges, group by group (g_groups), outside a race both sides are black (sides);
// - the places of the 3D shown in the 2D: the aim, the rival behind (on_screen);
// - its compiled shaders, changed as they are loaded (effect), the files are not touched.

#include <windows.h>
#include <d3d10.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "display.h"
#include "game.h"
#include "hooks.h"
#include "log.h"
#include "mkdxdisplay.h"

#ifndef _WIN64

// The places in the game, from the program's start
enum
{
    AT_SETTINGS = 0x5740,   // the settings made, with their defaults
    SETTINGS_WIDTH = 0x28,  // in them
    SETTINGS_HEIGHT = 0x2C,
    AT_FRAME = 0x371420,     // one picture drawn, 3D and 2D
    AT_HUD = 0x2A9FC0,       // the race's instruments drawn
    HUD_SHOWN = 0x46,        // in them, a byte: 0 on the page before the race, then 1 to the goal
    AT_SPRITE = 0x4883A0,    // one sprite added to the 2D
    SPRITE_SCALE = 0x0C,     // in its description
    SPRITE_X = 0x1C,
    SPRITE_Y = 0x20,
    SPRITE_WIDTH = 0x34,
    SPRITE_HEIGHT = 0x38,
    AT_ON_SCREEN = 0x36D2D0, // a place of the 3D in the 2D's columns and lines
    VAR_DEVICE = 0xAABAA8,   // the Direct3D 10 device
};

enum
{
    COLUMNS = 1360, // the cabinet's, which the 2D counts in
    LINES = 768,
};

static BYTE *g_base;
static int g_w, g_h;  // the picture's size, 0 for the game's own
static float g_side;  // the 2D's columns on each side of the 16:9 middle, 0 when the picture is not wider

// ------------------------------------------------------------------------------
// The size
// ------------------------------------------------------------------------------

static int even(double v)
{
    return (int)(v / 2 + 0.5) * 2;
}

static int size(void)
{
    int w, h;
    wl_display_internal(&w, &h);
    const int asked = w >= 320 && h >= 240, aspect = wl_display_aspect();
    if (!asked)
    {
        w = COLUMNS;
        h = LINES;
    }
    // ASPECT_RATIO 21:9: the width at that shape (the size's own when wider than 2.2:1)
    if (aspect == WL_ASPECT_21_9 && w * 10 < h * 22)
        w = even(h * 64.0 / 27.0);
    else if (!asked)
        return 0;
    else if (aspect == WL_ASPECT_16_9 && abs(w * 9 - h * 16) * 100 > h * 16)
        w = even(h * 16.0 / 9.0);
    // Less wide than the cabinet's picture: its instruments would be squeezed
    if (w * 100 < h * 175)
        h = even(w * 9.0 / 16.0);
    g_w = w;
    g_h = h;
    g_side = w * 100 > h * 180 ? ((float)w * LINES / h - COLUMNS) / 2 : 0;
    return 1;
}

// Five of the 3D's pictures and the viewport to draw in them, 1360x768 in the code: the size's place
// in the instructions, the height's and the width's
static const struct
{
    DWORD height, width;
} g_fixed[] = {{0x7C2B, 0x7C30}, {0x7C48, 0x7C4D}, {0x7C65, 0x7C6A}, {0x7C82, 0x7C87}, {0x7C9F, 0x7CA4}, {0x20F82, 0x20F7B}};

static void wide_install(void);

static BYTE *(__stdcall *oSettings)(BYTE *);
static BYTE *__stdcall settings(BYTE *s)
{
    s = oSettings(s);
    if (!size())
        return s;
    static const int columns = COLUMNS, lines = LINES;
    for (int i = 0; i < (int)(sizeof g_fixed / sizeof g_fixed[0]); i++)
    {
        wl_patch_code(g_base + g_fixed[i].width, &columns, &g_w, 4, "a picture's width");
        wl_patch_code(g_base + g_fixed[i].height, &lines, &g_h, 4, "a picture's height");
    }
    *(int *)(s + SETTINGS_WIDTH) = g_w;
    *(int *)(s + SETTINGS_HEIGHT) = g_h;
    if (g_side)
        wide_install();
    wl_log("mkdx: its picture %dx%d%s", g_w, g_h, g_side ? ", 16:9 in the middle outside a race" : "");
    return s;
}

// The 2D's projection, from the picture's size: the cabinet's 1360x768 kept, in the middle
static void *(WINAPI *oOrtho)(float *, float, float, float, float, float, float);
static void *WINAPI ortho(float *out, float left, float right, float bottom, float top, float zn, float zf)
{
    if (g_w && !left && !top && right == g_w && bottom == g_h)
    {
        left = -g_side;
        right = COLUMNS + g_side;
        bottom = LINES;
    }
    return oOrtho(out, left, right, bottom, top, zn, zf);
}

// ------------------------------------------------------------------------------
// A picture wider than 16:9
// ------------------------------------------------------------------------------

// The race's instruments, drawn one group after the other: where each group goes, noted as its call
// is made. A group is moved whole: sprite by sprite, a word would be torn apart.
enum
{
    NO_GROUP, // not the race's, or at its place in the 3D
    MIDDLE,
    TO_LEFT,
    TO_RIGHT,
    TO_EDGES, // its parts beside the middle, each to its own side
};
static int g_place;
static void *g_groupBack; // where a group's call returns

static const struct
{
    DWORD call, function; // the call's place, what it calls
    int place;
} g_groups[] = {
    {0x2AA005, 0x485EA0, TO_LEFT},  // the lap
    {0x2AA01B, 0x485EA0, TO_EDGES}, // the player's name, the item in the middle
    {0x2AA02D, 0x485E40, MIDDLE},
    {0x2AA073, 0x2B3760, TO_RIGHT}, // the ranking
    {0x2AA083, 0x2AD500, NO_GROUP}, // the rival behind, at its place in the 3D
    {0x2AA09C, 0x485AD0, TO_LEFT}, // who hit or was hit, waiting on the left
    {0x2AA0AE, 0x485E40, MIDDLE},
    {0x2AA0D4, 0x485EA0, TO_EDGES}, // the coins, the messages in the middle
    {0x2AA0E6, 0x485E40, TO_EDGES}, // the course's name, at the start
};

static int g_raced; // the last picture was the race's
static void *oSprite;
static float g_spriteX, g_spriteScale; // the sprite's own, given back once it is added
static void __cdecl sprite_place(BYTE *sprite)
{
    float *x = (float *)(sprite + SPRITE_X);
    float *scale = (float *)(sprite + SPRITE_SCALE); // the column by the sprite's own column and line
    const float across = *(int *)(sprite + SPRITE_WIDTH) * scale[0], down = *(int *)(sprite + SPRITE_HEIGHT) * scale[1];
    const float left = *x + fminf(across, 0.0f) + fminf(down, 0.0f), right = *x + fmaxf(across, 0.0f) + fmaxf(down, 0.0f);
    // What waits just outside the cabinet's picture must not show either
    const int beside = g_place == TO_EDGES ? COLUMNS / 3 : 0;
    g_spriteX = *x;
    g_spriteScale = scale[0];
    const float top = *(float *)(sprite + SPRITE_Y);
    const int whole = left <= 0 && right >= COLUMNS; // a fade
    // The dimmed sides behind the results
    const int tall = !scale[2] && top <= 0 && top + *(int *)(sprite + SPRITE_HEIGHT) * scale[3] >= LINES;
    if (g_raced && !down && (whole || tall && (left <= 0 && right > 0 || left < COLUMNS && right >= COLUMNS)))
    {
        // Up to the picture's own edges
        const float wideLeft = left <= 0 ? left - g_side : left, wideRight = right >= COLUMNS ? right + g_side : right;
        *x = across < 0 ? wideRight : wideLeft;
        scale[0] *= (wideRight - wideLeft) / (right - left);
    }
    else if (g_place == NO_GROUP)
        return;
    else if (g_place == TO_LEFT || g_place != TO_RIGHT && right <= beside)
        *x -= g_side;
    else if (g_place == TO_RIGHT || left >= COLUMNS - beside)
        *x += g_side;
}

// The batch in ecx, the sprite's description in eax
static __declspec(naked) void sprite(void)
{
    __asm {
        push eax
        push ecx
        push eax
        call sprite_place
        add esp, 4
        pop ecx
        mov eax, [esp]
        call oSprite
        pop eax
        mov ecx, g_spriteX
        mov [eax + SPRITE_X], ecx
        mov ecx, g_spriteScale
        mov [eax + SPRITE_SCALE], ecx
        ret
    }
}

static int g_hud;  // the instruments' function was called in this picture
static int g_race; // the race is shown: from its first picture to the end of its results
static void(__fastcall *oHud)(void *, void *);
static void __fastcall hud(void *self, void *edx)
{
    g_hud = 1;
    if (((BYTE *)self)[HUD_SHOWN])
        g_race = 1;
    oHud(self, edx);
    g_place = NO_GROUP;
}

// The column counted for a 16:9 picture: spread over the picture's own width
static void __cdecl spread(float *x)
{
    *x = COLUMNS / 2 + (*x - COLUMNS / 2) * (COLUMNS + 2 * g_side) / COLUMNS;
}

// The place in the 3D on the stack, left to the caller to remove, the result's address in esi
static void *oOnScreen;
static __declspec(naked) void on_screen(void)
{
    __asm {
        push dword ptr [esp + 4]
        call oOnScreen
        add esp, 4
        push eax
        push esi
        call spread
        add esp, 4
        pop eax
        ret
    }
}

// Both sides painted black, over what the 2D repeats there
static void sides(void)
{
    ID3D10Device *dev = *(ID3D10Device **)(g_base + VAR_DEVICE);
    ID3D10RenderTargetView *view = NULL;
    ID3D10Resource *res = NULL;
    ID3D10Texture2D *picture = NULL;
    static ID3D10Texture2D *black;
    if (!dev)
        return;
    dev->OMGetRenderTargets(1, &view, NULL);
    if (!view)
        return;
    view->GetResource(&res);
    res->QueryInterface(__uuidof(ID3D10Texture2D), (void **)&picture);
    D3D10_TEXTURE2D_DESC d = {};
    if (picture)
        picture->GetDesc(&d);
    if ((int)d.Width == g_w && (int)d.Height == g_h && d.SampleDesc.Count == 1)
    {
        const UINT side = (UINT)(g_side * g_h / LINES);
        if (!black)
        {
            void *zero = calloc(side * d.Height, 4);
            D3D10_SUBRESOURCE_DATA data = {zero, side * 4, 0};
            d.Width = side;
            d.MipLevels = d.ArraySize = 1;
            d.Usage = D3D10_USAGE_DEFAULT;
            d.BindFlags = D3D10_BIND_SHADER_RESOURCE;
            d.CPUAccessFlags = d.MiscFlags = 0;
            if (zero)
                dev->CreateTexture2D(&d, &data, &black);
            free(zero);
        }
        if (black)
        {
            dev->CopySubresourceRegion(picture, 0, 0, 0, 0, black, 0, NULL);
            dev->CopySubresourceRegion(picture, 0, g_w - side, 0, 0, black, 0, NULL);
        }
    }
    if (picture)
        picture->Release();
    res->Release();
    view->Release();
}

static void(__fastcall *oFrame)(void *, void *);
static void __fastcall frame(void *self, void *edx)
{
    g_hud = 0;
    oFrame(self, edx);
    if (!g_hud)
        g_race = 0;
    g_raced = g_race;
    if (!g_race)
        sides();
}

static void wide_install(void)
{
    enum { STUB = 37 };
    const int count = sizeof g_groups / sizeof g_groups[0];
    BYTE *stub = (BYTE *)VirtualAlloc(NULL, count * STUB, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!stub || !wl_hook_code(g_base + AT_HUD, (void *)hud, (void **)&oHud, "Mario Kart DX's instruments") ||
        !wl_hook_code(g_base + AT_SPRITE, (void *)sprite, &oSprite, "Mario Kart DX's sprites"))
        return;
    for (int i = 0; i < count; i++, stub += STUB)
    {
        // mov [g_place], the group's; pop [g_groupBack]; call what the call was for;
        // mov [g_place], MIDDLE, for what has no group; jmp [g_groupBack]
        BYTE *call = g_base + g_groups[i].call, *function = g_base + g_groups[i].function;
        BYTE before[5] = {0xE8}, after[5] = {0xE8};
        stub[0] = 0xC7;
        stub[1] = 0x05;
        *(int **)(stub + 2) = &g_place;
        *(int *)(stub + 6) = g_groups[i].place;
        stub[10] = 0x8F;
        stub[11] = 0x05;
        *(void ***)(stub + 12) = &g_groupBack;
        stub[16] = 0xE8;
        *(int *)(stub + 17) = (int)(function - (stub + 21));
        stub[21] = 0xC7;
        stub[22] = 0x05;
        *(int **)(stub + 23) = &g_place;
        *(int *)(stub + 27) = MIDDLE;
        stub[31] = 0xFF;
        stub[32] = 0x25;
        *(void ***)(stub + 33) = &g_groupBack;
        *(int *)(before + 1) = (int)(function - (call + 5));
        *(int *)(after + 1) = (int)(stub - (call + 5));
        wl_patch_code(call, before, after, 5, "a group of instruments");
    }
    wl_hook_code(g_base + AT_ON_SCREEN, (void *)on_screen, &oOnScreen, "Mario Kart DX's places on screen");
    wl_hook_code(g_base + AT_FRAME, (void *)frame, (void **)&oFrame, "Mario Kart DX's picture");
}

// ------------------------------------------------------------------------------
// The compiled shaders
// ------------------------------------------------------------------------------

// The hash of a compiled shader, which Direct3D checks: MD5 but for the end of the data, where the
// length comes first in the last block
static void md5_block(DWORD state[4], const BYTE *block)
{
    static const BYTE turns[4][4] = {{7, 12, 17, 22}, {5, 9, 14, 20}, {4, 11, 16, 23}, {6, 10, 15, 21}};
    DWORD m[16], a = state[0], b = state[1], c = state[2], d = state[3];
    memcpy(m, block, sizeof m);
    for (int i = 0; i < 64; i++)
    {
        const DWORD f = i < 16 ? (b & c) | (~b & d) : i < 32 ? (d & b) | (~d & c) : i < 48 ? b ^ c ^ d : c ^ (b | ~d);
        const int at = i < 16 ? i : i < 32 ? (5 * i + 1) % 16 : i < 48 ? (3 * i + 5) % 16 : 7 * i % 16;
        const DWORD sum = f + a + (DWORD)(long long)(fabs(sin(i + 1.0)) * 4294967296.0) + m[at];
        a = d;
        d = c;
        c = b;
        b += _rotl(sum, turns[i / 16][i % 4]);
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
}

static void shader_hash(BYTE *shader, DWORD size)
{
    enum { HASHED = 20 }; // after "DXBC" and the hash
    DWORD state[4] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476};
    const BYTE *data = shader + HASHED;
    const DWORD n = size - HASHED, bits = n * 8, last = n * 2 | 1, rest = n % 64;
    for (DWORD i = 0; i + 64 <= n; i += 64)
        md5_block(state, data + i);
    BYTE end[128] = {};
    const int two = rest >= 56;
    BYTE *final = two ? end + 64 : end;
    memcpy(final, &bits, 4);
    memcpy(two ? end : end + 4, data + n - rest, rest);
    (two ? end : end + 4)[rest] = 0x80;
    memcpy(final + 60, &last, 4);
    md5_block(state, end);
    if (two)
        md5_block(state, final);
    memcpy(shader + 4, state, sizeof state);
}

// One number wherever the shaders have it, to a rounding
static int shader_number(BYTE *data, DWORD size, float from, float to)
{
    int found = 0;
    for (DWORD i = 0, bits, want = *(DWORD *)&from; i + 4 <= size; i++)
    {
        memcpy(&bits, data + i, 4);
        if (bits + 1 - want > 2)
            continue;
        memcpy(data + i, &to, 4);
        found++;
        i += 3;
    }
    return found;
}

typedef HRESULT(WINAPI *FromMemory)(const void *, SIZE_T, const char *, const D3D10_SHADER_MACRO *, ID3D10Include *, const char *, UINT,
                                    UINT, ID3D10Device *, ID3D10EffectPool *, void *, ID3D10Effect **, ID3D10Blob **, HRESULT *);

// The file's shaders for the picture's size, NULL when they have nothing of it
static BYTE *effect_read(const wchar_t *path, DWORD *size)
{
    FILE *f = g_w && wcsstr(path, L".cfx") ? _wfopen(path, L"rb") : NULL;
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    *size = (DWORD)ftell(f);
    rewind(f);
    BYTE *data = (BYTE *)malloc(*size + 1);
    int found = 0;
    if (data && fread(data, 1, *size, f) == *size)
    {
        // The 2D's masks are read at the pixel's place, the 3D's effects count in the picture's shape
        const int masks = wcsstr(path, L"Sprite2dShader") != NULL;
        found = shader_number(data, *size, 1.0f / COLUMNS, masks ? 1.0f / g_w : (float)g_h / g_w / LINES) +
                shader_number(data, *size, 1.0f / LINES, masks ? 1.0f / g_h : 1.0f / LINES) +
                shader_number(data, *size, (float)COLUMNS / LINES, (float)g_w / g_h);
        // The hashes of the shaders inside, then of the whole
        for (DWORD i = *size; found && i-- > 0;)
        {
            DWORD n;
            if (*size - i < 32 || memcmp(data + i, "DXBC", 4))
                continue;
            memcpy(&n, data + i + 24, 4);
            if (n >= 32 && n <= *size - i)
                shader_hash(data + i, n);
        }
    }
    fclose(f);
    if (found)
        return data;
    free(data);
    return NULL;
}

static HRESULT(WINAPI *oEffectW)(const wchar_t *, const D3D10_SHADER_MACRO *, ID3D10Include *, const char *, UINT, UINT, ID3D10Device *,
                                 ID3D10EffectPool *, void *, ID3D10Effect **, ID3D10Blob **, HRESULT *);
static HRESULT WINAPI effectW(const wchar_t *path, const D3D10_SHADER_MACRO *defines, ID3D10Include *include, const char *profile,
                              UINT flags, UINT effectFlags, ID3D10Device *dev, ID3D10EffectPool *pool, void *pump, ID3D10Effect **out,
                              ID3D10Blob **errors, HRESULT *result)
{
    DWORD size;
    BYTE *data = path ? effect_read(path, &size) : NULL;
    if (data)
    {
        FromMemory create = (FromMemory)(void *)GetProcAddress(GetModuleHandleW(L"d3dx10_43.dll"), "D3DX10CreateEffectFromMemory");
        HRESULT hr = create ? create(data, size, NULL, defines, include, profile, flags, effectFlags, dev, pool, NULL, out, errors, result)
                            : E_FAIL;
        free(data);
        if (SUCCEEDED(hr))
            return hr;
        wl_log("mkdx: %ls at the picture's size: 0x%08lx, left as it is", path, hr);
    }
    return oEffectW(path, defines, include, profile, flags, effectFlags, dev, pool, pump, out, errors, result);
}

static HRESULT(WINAPI *oEffectA)(const char *, const D3D10_SHADER_MACRO *, ID3D10Include *, const char *, UINT, UINT, ID3D10Device *,
                                 ID3D10EffectPool *, void *, ID3D10Effect **, ID3D10Blob **, HRESULT *);
static HRESULT WINAPI effectA(const char *path, const D3D10_SHADER_MACRO *defines, ID3D10Include *include, const char *profile, UINT flags,
                              UINT effectFlags, ID3D10Device *dev, ID3D10EffectPool *pool, void *pump, ID3D10Effect **out,
                              ID3D10Blob **errors, HRESULT *result)
{
    wchar_t wide[MAX_PATH];
    if (g_w && path && MultiByteToWideChar(CP_ACP, 0, path, -1, wide, MAX_PATH))
        return effectW(wide, defines, include, profile, flags, effectFlags, dev, pool, pump, out, errors, result);
    return oEffectA(path, defines, include, profile, flags, effectFlags, dev, pool, pump, out, errors, result);
}

// ------------------------------------------------------------------------------

void mkdx_display_install(void)
{
    g_base = (BYTE *)GetModuleHandleW(NULL);
    static const struct // the starts of the functions hooked, up to their first address
    {
        DWORD at;
        int length;
        BYTE bytes[8];
    } starts[] = {
        {AT_SETTINGS, 6, {0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68}},
        {AT_HUD, 8, {0x51, 0x56, 0x8B, 0xF1, 0x80, 0x7E, 0x49, 0x00}},
        {AT_SPRITE, 8, {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x24, 0x56, 0x57}},
        {AT_ON_SCREEN, 7, {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x1C, 0xA1}},
        {AT_FRAME, 2, {0x51, 0xA1}},
    };
    for (int i = 0; i < (int)(sizeof starts / sizeof starts[0]); i++)
        if (memcmp(g_base + starts[i].at, starts[i].bytes, starts[i].length))
        {
            wl_log("mkdx: unexpected code at +0x%x: its own resolution kept", (unsigned)starts[i].at);
            return;
        }
    if (!wl_patch_iat((HMODULE)g_base, "d3dx9_43.dll", "D3DXMatrixOrthoOffCenterLH", (void *)ortho, (void **)&oOrtho) ||
        !wl_patch_iat((HMODULE)g_base, "d3dx10_43.dll", "D3DX10CreateEffectFromFileW", (void *)effectW, (void **)&oEffectW) ||
        !wl_patch_iat((HMODULE)g_base, "d3dx10_43.dll", "D3DX10CreateEffectFromFileA", (void *)effectA, (void **)&oEffectA) ||
        !wl_hook_code(g_base + AT_SETTINGS, (void *)settings, (void **)&oSettings, "Mario Kart DX's settings"))
        return;
    wl_display_set_internal_supported(1);
    wl_display_set_wide_supported(1);
}

#endif
