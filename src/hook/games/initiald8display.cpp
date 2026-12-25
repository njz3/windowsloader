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

// Initial D Arcade Stage 8 Infinity's picture (32 bits, OpenGL): the size of [Display] and 21:9.
//
// The game reads its window's size in its initialD.ini and draws its 3D in a framebuffer of its own
// (renderer.ini's [FRAME_BUFFER_MAIN], 962x768), stretched to the window whatever the window's size:
// [Display] WIDTH x HEIGHT is the size of both. The game itself goes on counting 768 lines, as on its
// cabinet, and what it draws in its window is scaled to the picture: the speech bubbles of the story's
// scenes, their "START : BATTLE" and the thin black frame around them are at places written for 1360x768,
// and would be in the middle of a larger picture.
//
// In a picture wider than 16:9 the game shows more of its 3D on the sides, but its 2D is made for
// 16:9 (1360x768 around the middle): the menus' parts waiting out of the picture show, the videos are
// stretched. So:
// - out of a race (menus, story's scenes, videos), the game is told a 16:9 size and its picture is
//   shown in the middle, black on both sides (wl_gl_frame, glhook.cpp);
// - in a race it is told the whole size, and the race's instruments (the RAChud and RACmeter
//   animations, the names written on them, the course map, the network's icons) are moved from the
//   16:9 edges to the picture's. What is in the middle (the mirror, the VS screen, the messages)
//   stays there.

#include <windows.h>
#include <stdlib.h>
#include <string.h>

#include "display.h"
#include "game.h"
#include "hooks.h"
#include "log.h"
#include "settings.h"
#include "initiald8display.h"

#ifndef _WIN64

// The places in the game, from the program's start
enum
{
    AT_INI_SIZE = 0x702B67,     // the ini's size stored in the two variables below, then the mode looked up
    AT_FIND_MODE = 0x963150,    // that look-up: called there only
    AT_FRAMEBUFFERS = 0x3D9980, // renderer.ini read into the framebuffers' sizes
    AT_EFFECT_A = 0x2D300,      // an animation (cAcroEffect) adding what it draws, two ways
    AT_EFFECT_B = 0x2C810,
    AT_ADD = 0x724F00,       // a 2D primitive added to the frame's list
    AT_VIEWPORT = 0x74B090,  // glViewport
    AT_SCISSOR = 0x74B1D0,   // glScissor
    AT_TWO_TEXTURES = 0x958C0, // two functions of materials: the vertices in their data from +4
    AT_ONE_TEXTURE = 0x95AC0,
    VAR_WIDTH = 0x1038C20,   // the size every screen reads when it draws
    VAR_HEIGHT = 0x1038C1C,
    VAR_RECORD = 0x1039DE8,  // the next record of the list, given by AT_ADD
    VAR_SCENES = 0x1062AD8,  // what the game draws one after the other, SCENES pointers (0: none)
    SCENES = 48,
    AT_SET_AREA = 0x3D37D0,  // the 3D renderer told where in the window its picture goes
    VAR_RENDERER = 0xFAA760,
    VAR_WINDOW = 0x1061ED0,  // the window's size once more, behind a pointer
    VAR_CAMERAS = 0xFA71EC,  // the 3D's cameras: pointers from +8, the number of the one in use at +0x60
    EFFECT_FILE = 0x8C       // an animation's file name in it
};

// A 2D primitive in the list
struct Record
{
    DWORD type, unused4;
    DWORD key, layer; // the drawing order: layer 0x200LL000, LL from 0 (behind) up
    DWORD unused10;
    float *vertices; // the first three floats of each: its place
    BYTE *material;
    WORD shape, count;
};

static BYTE *g_base;
static int g_w, g_h;   // the picture's size
static int g_middle;   // 16:9's width at that height, g_w when the picture is not wider
static int g_resized;  // [Display] gives another size than the game's files
static int g_scene;    // the 3D's framebuffer's width, the picture's or renderer.ini's
static int g_told;     // the width the game is told now, for LINES lines
static int g_race;
static const char *g_effect; // the animation adding its primitives now

enum
{
    LINES = 768,
    COLUMNS = 1360 // the cabinet's, for 16:9
};

// The width told for a picture's
static int told_for(int width)
{
    return width == g_middle && abs(width * 9 - g_h * 16) * 50 < g_h * 16 ? COLUMNS : (width * LINES + g_h / 2) / g_h;
}

static int race_wide(void)
{
    return g_race && g_middle < g_w;
}

// ------------------------------------------------------------------------------
// The size
// ------------------------------------------------------------------------------

static int multiple_of_8(double v)
{
    return (int)(v / 8 + 0.5) * 8;
}

static int(__stdcall *oFindMode)(int, int, void *);
static int __stdcall find_mode(int w, int h, void *mode)
{
    int setW, setH;
    wl_display_internal(&setW, &setH);
    g_w = w;
    g_h = h;
    if (setW >= 320 && setH >= 240)
    {
        g_w = multiple_of_8(setW); // as the game wants its ini's
        g_h = multiple_of_8(setH);
    }
    // ASPECT_RATIO 16:9 and 21:9: the width at that shape (21:9: the size's own when wider than 2.2:1)
    const int aspect = wl_display_aspect();
    if (aspect == WL_ASPECT_21_9 && g_w * 10 < g_h * 22)
        g_w = multiple_of_8(g_h * 64.0 / 27.0);
    else if (aspect == WL_ASPECT_16_9 && abs(g_w * 9 - g_h * 16) * 100 > g_h * 16)
        g_w = multiple_of_8(g_h * 16.0 / 9.0);
    g_resized = g_w != w || g_h != h || setW >= 320;
    g_middle = g_w * 10 < g_h * 22 ? g_w : multiple_of_8(g_h * 16.0 / 9.0);
    g_told = told_for(g_middle);
    *(int *)(g_base + VAR_WIDTH) = g_told;
    *(int *)(g_base + VAR_HEIGHT) = LINES;
    wl_gl_frame(g_w, g_h, id8_display_width);
    wl_log("initiald8: its picture %dx%d (its initialD.ini's %dx%d)%s", g_w, g_h, w, h,
           g_middle < g_w ? ", the menus, the story's scenes and the videos at 16:9 in the middle" : "");
    return oFindMode(w, h, mode);
}

// The framebuffers' sizes: the 3D's first
static char(__fastcall *oFramebuffers)(int *, void *, const char *);
static char __fastcall framebuffers(int *sizes, void *edx, const char *file)
{
    char ok = oFramebuffers(sizes, edx, file);
    if (g_resized)
    {
        wl_log("initiald8: its 3D drawn at %dx%d in place of %dx%d (renderer.ini)", g_w, g_h, sizes[0], sizes[1]);
        sizes[0] = g_w;
        sizes[1] = g_h;
    }
    g_scene = sizes[0];
    return ok;
}

// An area the width of the picture, and the size of what it is drawn in
static void scene_area(int *area, int was)
{
    if (area[0] == 0 && area[2] == was && area[3] == LINES)
        area[2] = g_told;
    if (area[4] == was && area[5] == LINES)
        area[4] = g_told;
}

static int shape(float *aspect, int was)
{
    if (*aspect < was / (float)LINES - 0.02f || *aspect > was / (float)LINES + 0.02f)
        return 0;
    *aspect = g_told / (float)LINES;
    return 1;
}

// The game told another width: the variable each screen reads when it is made, and what the scenes
// and the cameras already made took from it
static void tell(int width)
{
    const int was = g_told;
    if (width == was)
        return;
    g_told = width;
    *(int *)(g_base + VAR_WIDTH) = width;
    for (int i = 0; i < SCENES; i++)
    {
        BYTE *scene = ((BYTE **)(g_base + VAR_SCENES))[i];
        if (!scene)
            continue;
        if (*(int *)(scene + 0x160) == was)
            *(int *)(scene + 0x160) = width;
        // The scenes drawn in the window: 1 and 5 the 2D, 2 the course map, 3. The others are in the 3D's
        // framebuffer, whose size stays
        if (i == 1 || i == 2 || i == 3 || i == 5)
            scene_area((int *)(scene + 0x168), was);
        BYTE *camera = *(BYTE **)(scene + 0x2C);
        // and its projection, worked out once only for the 2D
        if (camera && shape((float *)(camera + 0x11C), was))
            *(float *)(camera + 0x34) *= (float)was / width;
    }
    int *window = *(int **)(g_base + VAR_WINDOW);
    if (window && window[0] == was)
        window[0] = width;
    BYTE *renderer = *(BYTE **)(g_base + VAR_RENDERER);
    if (renderer)
    {
        int area[6];
        memcpy(area, renderer + 0xA98, sizeof area);
        scene_area(area, was);
        ((void(__thiscall *)(void *, const int *))(g_base + AT_SET_AREA))(renderer, area);
    }
    BYTE *cameras = *(BYTE **)(g_base + VAR_CAMERAS);
    if (cameras)
    {
        const int used = *(int *)(cameras + 0x60);
        BYTE *camera = used < 22 ? ((BYTE **)(cameras + 8))[used > 0 ? used : 0] : NULL;
        if (camera && camera[0xAC]) // a shape of its own given to it
            shape((float *)(camera + 0xB0), was);
    }
}

// After each frame: the width the next one is drawn at
int id8_display_width(void)
{
    return race_wide() ? g_w : g_middle;
}

void id8_display_race(int race)
{
    g_race = race;
    if (g_w)
        tell(told_for(race ? g_w : g_middle));
}

// ------------------------------------------------------------------------------
// The race's instruments at the edges
// ------------------------------------------------------------------------------

// A speedometer (RACmeter_01 to _10, _prius: one each, chosen by the player) is one instrument: its
// pieces, gathered while it draws, are moved together by where the whole of it is. In the middle
// (RACmeter_10's, -370 to 370) it stays there with its small dials; at the edge (RACmeter_01's, 280 to
// 660) all of it goes to the picture's edge. One by one, a dial beside the middle went to the edge
static Record *g_meter[512];
static int g_meterCount, g_meterDepth;
static void meter_moved(void);

static void(__fastcall *oEffectA)(BYTE *, void *);
static void __fastcall effect_a(BYTE *effect, void *edx)
{
    const char *was = g_effect;
    g_effect = (const char *)effect + EFFECT_FILE;
    const int meter = strstr(g_effect, "RACmeter_") != NULL;
    g_meterDepth += meter;
    oEffectA(effect, edx);
    g_meterDepth -= meter;
    if (meter && !g_meterDepth)
        meter_moved();
    g_effect = was;
}

static void(__fastcall *oEffectB)(BYTE *, void *);
static void __fastcall effect_b(BYTE *effect, void *edx)
{
    const char *was = g_effect;
    g_effect = (const char *)effect + EFFECT_FILE;
    const int meter = strstr(g_effect, "RACmeter_") != NULL;
    g_meterDepth += meter;
    oEffectB(effect, edx);
    g_meterDepth -= meter;
    if (meter && !g_meterDepth)
        meter_moved();
    g_effect = was;
}

// A vertex's size by the material's format, 0 for another
static int vertex_size(const Record *r)
{
    switch (*(DWORD *)(r->material + 0x18))
    {
    case 0x01: return 0x0C;
    case 0x09: return 0x10;
    case 0x21: return 0x14;
    case 0x03:
    case 0x29: return 0x18;
    case 0x0B:
    case 0x61: return 0x1C;
    case 0x69: return 0x20;
    }
    return 0;
}

// A primitive's columns, low and high widened by them
static void span(const Record *r, int size, float *low, float *high)
{
    for (int i = 0; i < r->count; i++)
    {
        float x = *(const float *)((const BYTE *)r->vertices + i * size);
        *low = x < *low ? x : *low;
        *high = x > *high ? x : *high;
    }
}

// What something from low to high moves by to be as far from the picture's edge as it was from 16:9's:
// 0 in the middle. In the 2D's units: 768 for the height, 0 in the middle, 16:9's edges at -680 and 680.
// One reaching to an edge goes with it (a bar growing from it towards the middle); otherwise by its
// middle, past 120 (a piece of an instrument lies that close: the ring of the water cup's gauge; the
// middle's own pieces are about 0)
static float edge_shift(float low, float high)
{
    float middle = (low + high) / 2, shift = (g_told - COLUMNS) / 2.0f;
    if ((low < -600) != (high > 600))
        return low < -600 ? -shift : shift;
    return low < -600 ? 0 : middle > 120 ? shift : middle < -120 ? -shift : 0;
}

// A copy good for several frames: the game may draw its own again
static BYTE *copied(const void *data, DWORD bytes)
{
    static BYTE copies[1 << 20];
    static DWORD used;
    if (used + bytes > sizeof copies)
        used = 0;
    BYTE *copy = copies + used;
    used += bytes;
    memcpy(copy, data, bytes);
    return copy;
}

// A primitive that can be moved: a material of a known format, its vertices there
static int movable(const Record *r)
{
    const DWORD bytes = vertex_size(r) * r->count;
    return bytes && bytes <= 0x10000 && r->vertices;
}

// The primitive moved by shift
static void move(Record *r, float shift)
{
    const int size = vertex_size(r);
    const DWORD bytes = size * r->count;
    if (!movable(r) || !shift)
        return;
    BYTE *vertices = copied(r->vertices, bytes);
    for (int i = 0; i < r->count; i++)
        *(float *)(vertices + i * size) += shift;
    r->vertices = (float *)vertices;
    // A material with a function (the gear, the network's icons) draws the four vertices of its data instead
    const BYTE *function = *(BYTE **)(r->material + 0x2C);
    const int twoTextures = function == g_base + AT_TWO_TEXTURES;
    if (twoTextures || function == g_base + AT_ONE_TEXTURE)
    {
        BYTE *data = copied(*(void **)(r->material + 0x30), twoTextures ? 0x94 : 0x70);
        for (int i = 0; i < 4; i++)
            *(float *)(data + 4 + i * (twoTextures ? 0x20 : 0x18)) += shift;
        r->material = copied(r->material, 0x34);
        *(BYTE **)(r->material + 0x30) = data;
    }
}

// The speedometer's pieces moved, all by where the whole of it is
static void meter_moved(void)
{
    float low = 1e9f, high = -1e9f;
    for (int i = 0; i < g_meterCount; i++)
        span(g_meter[i], vertex_size(g_meter[i]), &low, &high);
    const float shift = g_meterCount ? edge_shift(low, high) : 0;
    for (int i = 0; i < g_meterCount; i++)
        move(g_meter[i], shift);
    g_meterCount = 0;
}

static int instrument(const Record *r)
{
    // The steering's gauge ("Don't oversteer the wheel") is all in the middle: its bands beside its arc,
    // its needle along them
    if (g_effect && strstr(g_effect, "RAChud_sub_handle_"))
        return 0;
    if (g_effect)
        return strstr(g_effect, "RAChud_") || strstr(g_effect, "RACmeter_") || strstr(g_effect, "CMN_allnet_");
    // The names and cars written on them, by the game's text: their layers, those of the VS screen's
    // are from 0x2A (0x20 to 0x29: the title over the name online, "Racer Debut"; none offline)
    const DWORD layer = (r->layer >> 12) - 0x20000;
    return layer >= 1 && layer < 0x2A;
}

static void(__fastcall *oAdd)(void *, void *, void *);
static void __fastcall add(void *list, void *edx, void *primitive)
{
    Record *r = *(Record **)(g_base + VAR_RECORD);
    oAdd(list, edx, primitive);
    if (!race_wide() || *(Record **)(g_base + VAR_RECORD) == r || r->type != 3 || !instrument(r) || !movable(r))
        return;
    if (g_meterDepth && g_meterCount < (int)(sizeof g_meter / sizeof g_meter[0]))
        g_meter[g_meterCount++] = r;
    else if (!g_meterDepth)
    {
        float low = 1e9f, high = -1e9f;
        span(r, vertex_size(r), &low, &high);
        move(r, edge_shift(low, high));
    }
}

// What is drawn in the window, scaled from the size told to the picture's
static void in_picture(int *x, int *y, int *w, int *h)
{
    const int width = id8_display_width();
    const int right = MulDiv(*x + *w, width, g_told), top = MulDiv(*y + *h, g_h, LINES);
    *x = MulDiv(*x, width, g_told);
    *y = MulDiv(*y, g_h, LINES);
    *w = right - *x;
    *h = top - *y;
}

// Two pictures in the race's one, over their frames: the course map, a square at the left of the
// window, its place worked out at either width, and the mirror, in the middle of the 3D's framebuffer,
// 512 of 1360 columns of it whatever the shape
static void(__cdecl *oViewport)(int, int, int, int);
static void __cdecl viewport(int x, int y, int w, int h)
{
    if (g_w && wl_gl_in_window())
    {
        const int side = (g_told - COLUMNS) / 2;
        if (race_wide() && w == h && x > side && x + w < g_told / 2)
            x -= side;
        in_picture(&x, &y, &w, &h);
    }
    else if (race_wide() && x > 0 && abs(2 * x + w - g_scene) <= 4 && abs(w * COLUMNS - 512 * g_scene) <= 4 * COLUMNS)
    {
        w = w * COLUMNS / g_told;
        x = (g_scene - w) / 2;
    }
    oViewport(x, y, w, h);
}

static void(__cdecl *oScissor)(int, int, int, int);
static void __cdecl scissor(int x, int y, int w, int h)
{
    if (g_w && wl_gl_in_window())
        in_picture(&x, &y, &w, &h);
    oScissor(x, y, w, h);
}

// ------------------------------------------------------------------------------

void id8_display_install(void)
{
    static const struct
    {
        DWORD at;
        BYTE bytes[12];
        void *hook, **original;
        const char *what;
    } hooks[] = {
        {AT_FIND_MODE, {0x57, 0x8B, 0x7C, 0x24, 0x10, 0x85, 0xFF, 0x75, 0x29, 0x83, 0x3D, 0x44}, (void *)find_mode, (void **)&oFindMode, "Initial D 8's picture size"},
        {AT_FRAMEBUFFERS, {0x6A, 0xFF, 0x68, 0x78, 0xC5, 0xEA, 0x00, 0x64, 0xA1, 0x00, 0x00, 0x00}, (void *)framebuffers, (void **)&oFramebuffers, "Initial D 8's 3D size"},
        {AT_EFFECT_A, {0x56, 0x8B, 0xF1, 0x8B, 0x4E, 0x04, 0xC6, 0x86, 0x89, 0x00, 0x00, 0x00}, (void *)effect_a, (void **)&oEffectA, "Initial D 8's 2D animations"},
        {AT_EFFECT_B, {0x56, 0x6A, 0x06, 0x8B, 0xF1, 0xE8, 0x86, 0x9B, 0x6F, 0x00, 0x83, 0xC4}, (void *)effect_b, (void **)&oEffectB, "Initial D 8's 2D animations (2)"},
        {AT_ADD, {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x7C, 0x89, 0x4D, 0x88, 0x8B, 0x4D, 0x08}, (void *)add, (void **)&oAdd, "Initial D 8's 2D list"},
        {AT_VIEWPORT, {0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x14, 0x50, 0x8B, 0x4D, 0x10, 0x51, 0x8B}, (void *)viewport, (void **)&oViewport, "Initial D 8's viewports"},
        {AT_SCISSOR, {0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x14, 0x50, 0x8B, 0x4D, 0x10, 0x51, 0x8B}, (void *)scissor, (void **)&oScissor, "Initial D 8's scissors"},
    };
    // lea edx, [esp+0x34]; push edx; push ebx; push eax; mov [VAR_WIDTH], eax; mov [VAR_HEIGHT], ebx
    static const BYTE iniSize[] = {0x8D, 0x54, 0x24, 0x34, 0x52, 0x53, 0x50, 0xA3, 0x20, 0x8C, 0x43, 0x01, 0x89, 0x1D, 0x1C, 0x8C, 0x43, 0x01};
    // mov eax, [esp+4]; movq xmm0, [eax]; movq [ecx+0xA98], xmm0
    static const BYTE setArea[] = {0x8B, 0x44, 0x24, 0x04, 0xF3, 0x0F, 0x7E, 0x00, 0x66, 0x0F, 0xD6, 0x81, 0x98, 0x0A, 0x00, 0x00};
    // sub esp, 0x24; push ebx, ebp, esi, edi; mov ebp, [esp+0x38]; mov esi, [ebp+0x8C]
    static const BYTE twoTextures[] = {0x83, 0xEC, 0x24, 0x53, 0x55, 0x56, 0x57, 0x8B, 0x6C, 0x24, 0x38, 0x8B, 0xB5, 0x8C, 0x00, 0x00, 0x00};
    // sub esp, 0x10; push ebx, ebp, esi, edi; mov edi, [esp+0x24]; mov esi, [edi+0x64]
    static const BYTE oneTexture[] = {0x83, 0xEC, 0x10, 0x53, 0x55, 0x56, 0x57, 0x8B, 0x7C, 0x24, 0x24, 0x8B, 0x77, 0x64};
    const int count = sizeof hooks / sizeof hooks[0];
    g_base = (BYTE *)GetModuleHandleW(NULL);
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(g_base + ((IMAGE_DOS_HEADER *)g_base)->e_lfanew);
    int same = nt->OptionalHeader.SizeOfImage > VAR_SCENES + SCENES * 4 && !memcmp(g_base + AT_INI_SIZE, iniSize, sizeof iniSize) &&
               !memcmp(g_base + AT_SET_AREA, setArea, sizeof setArea) &&
               !memcmp(g_base + AT_TWO_TEXTURES, twoTextures, sizeof twoTextures) &&
               !memcmp(g_base + AT_ONE_TEXTURE, oneTexture, sizeof oneTexture);
    for (int i = 0; i < count && same; i++)
        same = !memcmp(g_base + hooks[i].at, hooks[i].bytes, sizeof hooks[i].bytes);
    if (!same)
    {
        wl_log("initiald8: another build: its picture's size stays its initialD.ini's");
        return;
    }
    for (int i = 0; i < count; i++)
        if (!wl_hook_code(g_base + hooks[i].at, hooks[i].hook, hooks[i].original, hooks[i].what))
            return;
    wl_display_set_internal_supported(1);
    wl_display_set_wide_supported(1);
}

#endif
