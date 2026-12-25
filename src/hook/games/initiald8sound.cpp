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
// Initial D 8's sounds at three volumes (initiald8sound.h). The game plays everything through XACT 3.3
// (xactengine3_3.dll, made by CoCreateInstance at +0x935d70): data\SOUND\IniD8.xsb (the music, 11085
// voices, the start signals, a few story sounds), wnd\se.xsb (the effects), wnd\<car>.xsb and
// wnd\rivcar_<car>.xsb (the engines, the player's and the rivals'), turbo, supercharger, squeal_* and
// roadnoise. Its global settings (wnd\IniD8.xgs) have the categories Global, Default and Music, Music
// and Default under Global, but every sound is in Default and the game never sets a category's volume
// (it sets the cues' own "Volume" variable). So each sound bank is given to XACT with its sounds moved
// to a category of their own, the bank's CRC (CRC-16/X25 from byte 18) made again:
// - Music: IniD8's cues but its voices (a character's name in capitals), the start signals, the story's
//   short sounds (g_storySounds) and the revs;
// - Global: the engines (every bank but IniD8, se, roadnoise and squeal_*, and IniD8's rev_*);
// - Default: the rest (voices, effects, the tyres, the road).
// Global's volume then is the engines', Default's and Music's are theirs over it. The banks stay where
// the game read them (its own buffer, written in place), XACT reading them as long as they live.
// Measured: Music at 0.1, the race's music 20 dB down at the output (WASAPI loopback), the engine's
// idle under it unchanged.

#include <windows.h>
#include <objbase.h>
#include <stdlib.h>
#include <string.h>

#include "game.h"
#include "hooks.h"
#include "initiald8sound.h"
#include "log.h"

enum // IXACT3Engine's methods, in its table (xact3.h, XACT 3.x)
{
    XACT_CREATE_SOUND_BANK = 9,
    XACT_GET_CATEGORY = 17,
    XACT_SET_VOLUME = 19,
};
enum
{
    GROUP_MUSIC,
    GROUP_ENGINE,
    GROUP_EFFECTS,
    GROUPS
};
static const char *const g_keys[GROUPS] = {"SOUND_MUSIC", "SOUND_ENGINE", "SOUND_EFFECTS"};
static volatile LONG g_percent[GROUPS] = {100, 100, 100};

typedef WORD(STDMETHODCALLTYPE *GetCategoryFn)(void *, const char *);
typedef HRESULT(STDMETHODCALLTYPE *SetVolumeFn)(void *, WORD, float);
static HRESULT(STDMETHODCALLTYPE *oCreateSoundBank)(void *, const void *, DWORD, DWORD, DWORD, void **);
static void *volatile g_engine; // the game's, once it made a bank
static WORD g_global = 0xffff, g_default = 0xffff, g_music = 0xffff;

// The categories' volumes for the three: the engines' is Global's, the others' over it. An engine
// at 0 is kept just above it (-80 dB), so that the others still have a volume to be over
static void apply_volumes(void)
{
    void *engine = g_engine;
    if (!engine || g_global == 0xffff || g_default == 0xffff || g_music == 0xffff)
        return;
    float engines = g_percent[GROUP_ENGINE] / 100.0f;
    engines = engines < 0.0001f ? 0.0001f : engines;
    SetVolumeFn set = (SetVolumeFn)(*(void ***)engine)[XACT_SET_VOLUME];
    set(engine, g_global, engines);
    set(engine, g_default, g_percent[GROUP_EFFECTS] / 100.0f / engines);
    set(engine, g_music, g_percent[GROUP_MUSIC] / 100.0f / engines);
}

template <int I> static void volume_apply(const char *v)
{
    int p = v && *v ? atoi(v) : 100;
    p = p < 0 ? 0 : p > 200 ? 200 : p;
    if (InterlockedExchange(&g_percent[I], p) != p && g_engine)
        wl_log("initiald8: %s %d %%", g_keys[I], p);
    apply_volumes();
}
static void (*const g_apply[GROUPS])(const char *) = {volume_apply<GROUP_MUSIC>, volume_apply<GROUP_ENGINE>, volume_apply<GROUP_EFFECTS>};

// IniD8's short sounds of the story (a slap, a punch: under 2.5 s), effects and not music
static const char *const g_storySounds[] = {"kao_tataki", "kata_tataki", "senaka_tataki", "keisuke_punch", "kyouichi_binta",
                                            "ude_nobashi", "kazekiri", "yabure"};

static WORD cue_category(const char *cue)
{
    if (!strncmp(cue, "rev_", 4))
        return g_global;
    if ((cue[0] >= 'A' && cue[0] <= 'Z') || !strncmp(cue, "start_signal_", 13))
        return g_default;
    for (size_t i = 0; i < sizeof g_storySounds / sizeof g_storySounds[0]; i++)
        if (!strcmp(cue, g_storySounds[i]))
            return g_default;
    return g_music;
}

// A sound bank (XACT 3's SDBK, format 43) with its sounds in their categories; 0 if it is not one known
static int sort_bank(BYTE *d, DWORD size)
{
    if (size < 0x8a || memcmp(d, "SDBK", 4) || *(WORD *)(d + 6) != 43)
        return 0;
    WORD simple = *(WORD *)(d + 19), complex = *(WORD *)(d + 21), sounds = *(WORD *)(d + 28);
    DWORD simpleAt = *(DWORD *)(d + 34), namesAt = *(DWORD *)(d + 42), soundsAt = *(DWORD *)(d + 70);
    char bank[65];
    memcpy(bank, d + 0x4a, 64);
    bank[64] = 0;
    int moved = 0;
    if (!strcmp(bank, "IniD8"))
    {
        // Each cue by its name (only simple cues there: a cue, its sound)
        const char *name = (const char *)d + namesAt;
        if (complex || namesAt >= size || simpleAt + simple * 5u > size)
            return 0;
        for (int i = 0; i < simple; i++)
        {
            size_t left = size - (DWORD)(name - (const char *)d), len = strnlen(name, left);
            DWORD at = *(DWORD *)(d + simpleAt + i * 5 + 1);
            if (len == left)
                break;
            if (at + 3 <= size)
            {
                *(WORD *)(d + at + 1) = cue_category(name);
                moved++;
            }
            name += len + 1;
        }
    }
    else if (strcmp(bank, "se") && strcmp(bank, "roadnoise") && strncmp(bank, "squeal_", 7))
    {
        // An engine's: all its sounds, one after the other (each its length at +7)
        DWORD at = soundsAt;
        for (int i = 0; i < sounds && at + 9 <= size; i++)
        {
            WORD length = *(WORD *)(d + at + 7);
            *(WORD *)(d + at + 1) = g_global;
            moved++;
            if (!length)
                break;
            at += length;
        }
    }
    if (!moved)
        return 1;
    WORD crc = 0xffff;
    for (DWORD i = 18; i < size; i++)
    {
        crc ^= d[i];
        for (int b = 0; b < 8; b++)
            crc = crc & 1 ? (WORD)((crc >> 1) ^ 0x8408) : (WORD)(crc >> 1);
    }
    *(WORD *)(d + 8) = (WORD)~crc;
    static volatile LONG logged;
    if (InterlockedIncrement(&logged) <= 40)
        wl_log("initiald8: sound bank %s, %d sounds to %s", bank, moved, !strcmp(bank, "IniD8") ? "music, engines and others" : "the engines'");
    return 1;
}

static HRESULT STDMETHODCALLTYPE hCreateSoundBank(void *engine, const void *buffer, DWORD size, DWORD flags, DWORD alloc, void **out)
{
    if (!g_engine)
    {
        char v[16];
        for (int i = 0; i < GROUPS; i++)
        {
            wl_game_option(g_keys[i], v, sizeof v);
            g_apply[i](v);
        }
        GetCategoryFn get = (GetCategoryFn)(*(void ***)engine)[XACT_GET_CATEGORY];
        g_global = get(engine, "Global");
        g_default = get(engine, "Default");
        g_music = get(engine, "Music");
        g_engine = engine;
        wl_log("initiald8: XACT categories Global %d, Default %d, Music %d; music %ld %%, engines %ld %%, others %ld %%", g_global, g_default,
               g_music, g_percent[GROUP_MUSIC], g_percent[GROUP_ENGINE], g_percent[GROUP_EFFECTS]);
        apply_volumes();
    }
    MEMORY_BASIC_INFORMATION m;
    if (g_global != 0xffff && g_default != 0xffff && g_music != 0xffff && buffer && VirtualQuery(buffer, &m, sizeof m) &&
        (m.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) && !sort_bank((BYTE *)buffer, size))
        wl_log("initiald8: a sound bank not known (%lu bytes), its sounds left where they are", size);
    return oCreateSoundBank(engine, buffer, size, flags, alloc, out);
}

static const GUID g_xact33 = {0x94C1AFFA, 0x66E7, 0x4961, {0x95, 0x21, 0xCF, 0xDE, 0xF3, 0x12, 0x8D, 0x4F}};

static HRESULT(WINAPI *oCoCreateInstance)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID *);
static HRESULT WINAPI id8_CoCreateInstance(REFCLSID cls, LPUNKNOWN outer, DWORD ctx, REFIID iid, LPVOID *out)
{
    HRESULT hr = oCoCreateInstance(cls, outer, ctx, iid, out);
    static volatile LONG hooked;
    if (SUCCEEDED(hr) && out && *out && !outer && IsEqualCLSID(cls, g_xact33) && !InterlockedExchange(&hooked, 1))
        wl_hook_code((*(void ***)*out)[XACT_CREATE_SOUND_BANK], (void *)hCreateSoundBank, (void **)&oCreateSoundBank,
                     "IXACT3Engine::CreateSoundBank");
    return hr;
}

void id8_sound_install(void)
{
    for (int i = 0; i < GROUPS; i++)
        wl_game_option_hooks(g_keys[i], g_apply[i], NULL);
    if (!wl_patch_iat(GetModuleHandleW(NULL), "ole32.dll", "CoCreateInstance", (void *)id8_CoCreateInstance, (void **)&oCoCreateInstance))
        wl_log("initiald8: CoCreateInstance not imported: the sounds' volumes left to the game");
}
