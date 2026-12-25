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
// Initial D THE ARCADE's picture (idacdisplay.h). The game (Unreal Engine 4.24) draws at its window's
// size, the screen's: on a screen wider than 16:9 its menus, made for 16:9, go apart (their pieces
// hang at the left edge, in the middle or at the corners, the films at the left), while a race is
// whole: its instruments hang at the edges. So the game is told a window of [Display] WIDTH x HEIGHT
// (on AUTO nothing, unless the screen is wider: then 16:9 of it, as on the cabinet), and when that is
// wider than 16:9, only during a race: 16:9 of its height everywhere else, shown in the middle between black bars
// (wl_display_picture_size). What the game shows is read in its log, which it also writes as debug
// messages: a race is from "LogIndRaceSys: StartRace" (the camera behind the car; the story's film
// and the camera's flight before it are 16:9 pictures) to "AppLibrary: RaceFinish" (the goal's logo is
// through; the story's next film follows on the course's map, 16:9 again) or the next map.
//
// Wider, Unreal keeps the camera's angle from left to right and cuts the picture above and below
// (the car a third larger at 21:9). The setting that keeps the height instead ([/Script/Engine.LocalPlayer]
// AspectRatioAxisConstraint) is no help: the game sets it back in a race, and Unreal 4.24 then takes
// the angle as the vertical one, far too wide. The angle is the car's cameras' own (BP_CarInRace's
// ThirdPersonCamera, FirstPersonCamera, InterpolateCamera, their FieldOfView, left alone by the game
// during the race): each is widened once, when the race starts, so that the height shows what it
// shows at 16:9. The cameras are found through Unreal's own tables, by their names, not by addresses
// of one build: the names' blocks and the objects' array (their pointers are searched in the game's
// .data), each object's class and outer, the class' property "FieldOfView" and its offset.

#include <windows.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "display.h"
#include "hooks.h"
#include "idacdisplay.h"
#include "log.h"
#include "vscreen.h"

static int g_w, g_h;         // the picture at its widest
static int g_middle;         // its width outside a race
static volatile LONG g_race; // a race is shown

static void tell(void)
{
    wl_display_picture_size(g_race ? g_w : g_middle, g_h, g_w, g_h);
}

// ------------------------------------------------------------------------------
// Unreal Engine 4.24's objects
// ------------------------------------------------------------------------------

enum
{
    OBJECT_CLASS = 0x10, // UObject
    OBJECT_NAME = 0x18,
    OBJECT_OUTER = 0x20,
    FIELD_NEXT = 0x28,      // UField
    STRUCT_CHILDREN = 0x48, // UStruct
    PROPERTY_OFFSET = 0x44, // UProperty
    ITEM_SIZE = 24,         // FUObjectItem
    CHUNK_ITEMS = 65536,
};
static const unsigned char *g_names; // the names' blocks' pointers (FNamePool's Blocks)
static const unsigned char *g_array; // the objects' chunks' pointers, then their counts (FChunkedFixedUObjectArray)

// Memory that may be gone or never have been there
static int peek(const void *at, void *out, size_t size)
{
    __try
    {
        memcpy(out, at, size);
        return 1;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return 0;
    }
}

static int poke_float(const unsigned char *at, float value)
{
    __try
    {
        *(float *)at = value;
        return 1;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return 0;
    }
}

static const unsigned char *pointer_at(const unsigned char *at)
{
    const unsigned char *p = NULL;
    return at && peek(at, &p, sizeof p) && (ULONG_PTR)p >= 0x10000 && (ULONG_PTR)p < 0x7fffffffffffull ? p : NULL;
}

// A name's text (its plain characters; a wide one gives ""), 0 when it cannot be read
static int name_text(unsigned id, char *out, size_t size)
{
    const unsigned char *block = pointer_at(g_names + 8 * (id >> 16));
    unsigned short header;
    out[0] = 0;
    if (!block || !peek(block + 2 * (id & 0xffff), &header, 2))
        return 0;
    size_t length = header >> 6;
    if ((header & 1) || length >= size)
        return 1;
    if (!peek(block + 2 * (id & 0xffff) + 2, out, length))
        return 0;
    out[length] = 0;
    return 1;
}

static int object_name(const unsigned char *object, char *out, size_t size)
{
    unsigned id;
    out[0] = 0;
    return object && peek(object + OBJECT_NAME, &id, 4) && name_text(id, out, size);
}

static int class_name(const unsigned char *object, char *out, size_t size)
{
    out[0] = 0;
    return object && object_name(pointer_at(object + OBJECT_CLASS), out, size);
}

// The two tables, by their pointers in the game's .data: the names' first block begins with "None"
// then "ByteProperty"; the objects' array is a pointer to chunks and four counts that agree
static int find_tables(void)
{
    static int searched;
    if (searched++)
        return g_names && g_array;
    const unsigned char *base = (const unsigned char *)GetModuleHandleW(NULL);
    const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *)(base + ((const IMAGE_DOS_HEADER *)base)->e_lfanew);
    const IMAGE_SECTION_HEADER *section = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++, section++)
    {
        if (memcmp(section->Name, ".data\0\0\0", 8))
            continue;
        const unsigned char *data = base + section->VirtualAddress, *end = data + section->Misc.VirtualSize - 32;
        for (const unsigned char *at = data; at < end && !(g_names && g_array); at += 8)
        {
            const unsigned char *p = pointer_at(at);
            if (!p)
                continue;
            unsigned char first[20];
            if (!g_names && !((ULONG_PTR)p & 0xfff) && peek(p, first, sizeof first) && !memcmp(first + 2, "None", 4) &&
                !memcmp(first + 8, "ByteProperty", 12))
                g_names = at;
            int counts[4]; // MaxElements, NumElements, MaxChunks, NumChunks
            if (!g_array && peek(at + 16, counts, sizeof counts) && counts[1] > 0 && counts[1] <= counts[0] && counts[3] > 0 && counts[3] <= counts[2] &&
                counts[0] == counts[2] * CHUNK_ITEMS && counts[3] == (counts[1] + CHUNK_ITEMS - 1) / CHUNK_ITEMS && pointer_at(pointer_at(p)))
                g_array = at;
        }
    }
    char name[64] = "";
    if (g_names && g_array && class_name(pointer_at(pointer_at(pointer_at(g_array))), name, sizeof name) && name[0])
    {
        wl_log("idac: Unreal's names at +0x%llx, its objects at +0x%llx", (unsigned long long)(g_names - base), (unsigned long long)(g_array - base));
        return 1;
    }
    wl_log("idac: Unreal's names and objects not found in this build (names %s, objects %s)", g_names ? "found" : "not found",
           g_array ? "found" : "not found");
    g_names = g_array = NULL;
    return 0;
}

// Each object, to fn, until it returns 0
static void each_object(int (*fn)(const unsigned char *object, void *arg), void *arg)
{
    int count = 0;
    const unsigned char *chunks = pointer_at(g_array);
    if (!chunks || !peek(g_array + 20, &count, 4))
        return;
    for (int i = 0; i < count; i++)
    {
        const unsigned char *chunk = pointer_at(chunks + 8 * (i / CHUNK_ITEMS));
        if (!chunk)
            return;
        const unsigned char *object = pointer_at(chunk + (size_t)ITEM_SIZE * (i % CHUNK_ITEMS));
        if (object && !fn(object, arg))
            return;
    }
}

// The offset of a class' own property, 0 when it is not found
struct PropertyAsked
{
    const char *cls, *property;
    unsigned offset;
};

static int property_of(const unsigned char *object, void *arg)
{
    PropertyAsked *asked = (PropertyAsked *)arg;
    char name[64];
    if (!class_name(object, name, sizeof name) || strcmp(name, "Class") || !object_name(object, name, sizeof name) || strcmp(name, asked->cls))
        return 1;
    const unsigned char *field = pointer_at(object + STRUCT_CHILDREN);
    for (int i = 0; field && i < 4000; i++, field = pointer_at(field + FIELD_NEXT))
        if (object_name(field, name, sizeof name) && !strcmp(name, asked->property))
        {
            peek(field + PROPERTY_OFFSET, &asked->offset, 4);
            break;
        }
    return 0;
}

// ------------------------------------------------------------------------------
// The cars' cameras
// ------------------------------------------------------------------------------

static unsigned g_fovOffset; // UCameraComponent's FieldOfView
static struct
{
    const unsigned char *camera;
    float angle;  // as it was widened
    float before; // the game's
} g_widened[64];
static int g_widenedCount;
static int g_camerasSeen;

static int widen_camera(const unsigned char *object, void *)
{
    char name[64];
    if (!class_name(object, name, sizeof name) || strcmp(name, "CameraComponent") ||
        !class_name(pointer_at(object + OBJECT_OUTER), name, sizeof name) || strncmp(name, "BP_CarInRace", 12))
        return 1;
    float angle;
    if (!peek(object + g_fovOffset, &angle, 4) || !(angle > 5 && angle < 170))
        return 1;
    g_camerasSeen++;
    for (int i = 0; i < g_widenedCount; i++)
        if (g_widened[i].camera == object && g_widened[i].angle == angle)
            return 1; // already
    if (g_widenedCount == sizeof g_widened / sizeof g_widened[0])
        return 0;
    // The same height as at 16:9: the tangent of the half angle grows with the width
    const double half = angle * 3.14159265358979 / 360;
    const float wide = (float)(atan(tan(half) * g_w / g_middle) * 360 / 3.14159265358979);
    if (!poke_float(object + g_fovOffset, wide))
        return 1;
    g_widened[g_widenedCount].camera = object;
    g_widened[g_widenedCount].before = angle;
    g_widened[g_widenedCount++].angle = wide;
    return 1;
}

// The cameras as the game made them: the race is over, its cars still shown in the 16:9 picture
static void narrow_cameras(void)
{
    int narrowed = 0;
    for (int i = 0; i < g_widenedCount; i++)
    {
        float angle;
        if (peek(g_widened[i].camera + g_fovOffset, &angle, 4) && angle == g_widened[i].angle)
            narrowed += poke_float(g_widened[i].camera + g_fovOffset, g_widened[i].before);
    }
    if (narrowed)
        wl_log("idac: %d cameras given their own field of view again", narrowed);
    g_widenedCount = 0;
}

// 1 when the race's cameras show the 16:9 picture's height at the whole width
static int widen_cameras(void)
{
    if (!find_tables())
        return 0;
    if (!g_fovOffset)
    {
        PropertyAsked asked = {"CameraComponent", "FieldOfView", 0};
        each_object(property_of, &asked);
        if (asked.offset < 0x100 || asked.offset > 0x2000)
        {
            wl_log("idac: the cameras' field of view not found (offset 0x%x)", asked.offset);
            return 0;
        }
        g_fovOffset = asked.offset;
    }
    const int before = g_widenedCount;
    g_camerasSeen = 0;
    each_object(widen_camera, NULL);
    if (g_widenedCount > before)
        wl_log("idac: %d of the cars' %d cameras given a wider field of view (the height as at 16:9, the width x %.3f)", g_widenedCount - before,
               g_camerasSeen, (double)g_w / g_middle);
    return g_camerasSeen > 0;
}

// The size, at the game's first message (the settings are read by then, its window not yet made)
static void size(void)
{
    int setW, setH, asked = 1;
    wl_display_internal(&setW, &setH);
    if (setW >= 320 && setH >= 240)
    {
        g_w = setW;
        g_h = setH;
    }
    else
    {
        // AUTO: the size of the screen the game is told, at the cabinet's shape when it is wider
        if (!wl_vscreen_size(&g_w, &g_h))
            wl_display_screen_mode(&g_w, &g_h);
        if (g_w * 9 > g_h * 16)
            g_w = (g_h * 16 / 9 + 1) & ~1;
        else
            asked = 0;
    }
    // ASPECT_RATIO 16:9 and 21:9: the width at that shape (21:9: the size's own when wider than 2.2:1);
    // 16:9 on a screen less wide (a 4:3 one): the height, the picture whole
    const int aspect = wl_display_aspect(), w = g_w, h = g_h;
    if (aspect == WL_ASPECT_21_9 && g_w * 10 < g_h * 22)
        g_w = (g_h * 64 / 27 + 1) & ~1;
    else if (aspect == WL_ASPECT_16_9 && g_w * 9 > g_h * 16)
        g_w = (g_h * 16 / 9 + 1) & ~1;
    else if (aspect == WL_ASPECT_16_9 && g_w * 9 < g_h * 15)
        g_h = (g_w * 9 / 16 + 1) & ~1;
    g_middle = g_w * 9 > g_h * 16 ? (g_h * 16 / 9 + 1) & ~1 : g_w;
    if (!asked && g_w == w && g_h == h)
    {
        wl_log("idac: its picture the screen's, %dx%d", g_w, g_h);
        return;
    }
    wl_log("idac: its picture %dx%d%s", g_w, g_h, g_middle < g_w ? ", 16:9 in the middle outside a race" : "");
    tell();
}

void idac_display_message(const char *text)
{
    static volatile LONG sized;
    if (!InterlockedExchange(&sized, 1))
        size();
    if (g_middle == g_w)
        return;
    int race = g_race;
    if (strstr(text, "LogIndRaceSys: StartRace:") || strstr(text, "/ RaceReStart"))
    {
        // Wide only with its cameras widened: else the picture's top and bottom would be cut. Again
        // at each start: a race started anew may have made its cars again
        race = widen_cameras();
        if (!race && !g_race)
            wl_log("idac: the cars' cameras not found: the race stays at 16:9");
    }
    else if (strstr(text, "AppLibrary: RaceFinish"))
    {
        race = 0;
        narrow_cameras();
    }
    else if (strstr(text, "LogLoad: LoadMap: "))
    {
        race = 0;
        g_widenedCount = 0; // the map's objects go
    }
    if (race == g_race)
        return;
    InterlockedExchange(&g_race, race);
    wl_log("idac: %s: its picture %dx%d", race ? "a race" : "out of the race", race ? g_w : g_middle, g_h);
    tell();
}

void idac_display_install(void)
{
    wl_display_set_internal_supported(1);
    wl_display_set_wide_supported(1);
}
