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

// Mario Kart Arcade GP DX's physics force feedback. The game's own force tells the walls, the items, the
// hops and the ground that slows the kart, and is left as it is. What it does not tell is added here from
// the player's kart: the speed in the steering, the drift, what the wheels roll on, the engine and the
// landings. Nothing is added when the game asks nothing of its motor.

#ifndef _WIN64

#include <windows.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "ffb.h"
#include "game.h"
#include "hooks.h"
#include "log.h"
#include "mkdxffb.h"

// ------------------------------------------------------------------------------
// The options
// ------------------------------------------------------------------------------

enum
{
    GAIN_STEERING,
    GAIN_DRIFT,
    GAIN_ROAD,
    GAIN_ENGINE,
    GAIN_KERBS,
    GAINS
};
static const char *const g_gainKeys[GAINS] = {"FFB_PHYSICS_STEERING", "FFB_PHYSICS_DRIFT", "FFB_PHYSICS_ROAD", "FFB_PHYSICS_ENGINE",
                                               "FFB_PHYSICS_KERBS"};
static volatile LONG g_on;
static volatile LONG g_gain[GAINS];

static void on_apply(const char *v)
{
    InterlockedExchange(&g_on, wl_parse_bool(v, 0));
}

template <int I> static void gain_apply(const char *v)
{
    int g = v ? atoi(v) : 100;
    InterlockedExchange(&g_gain[I], g < 0 ? 0 : g > 200 ? 200 : g);
}
static void (*const g_gainApply[GAINS])(const char *) = {gain_apply<0>, gain_apply<1>, gain_apply<2>, gain_apply<3>, gain_apply<4>};

static float gain(int i)
{
    return (float)g_gain[i] / 100.0f;
}

static void read_options(void)
{
    char v[16];
    wl_game_option("FFB_PHYSICS", v, sizeof v);
    on_apply(v);
    for (int i = 0; i < GAINS; i++)
    {
        wl_game_option(g_gainKeys[i], v, sizeof v);
        g_gainApply[i](v);
    }
}

// ------------------------------------------------------------------------------
// The kart: its fields, read after each of its updates
// ------------------------------------------------------------------------------

#define CAR_UPDATE 0x261200 // clPlayerCar's update, this in ecx, the time passed
static const BYTE g_updateBytes[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8, 0x6A, 0xFF, 0x68};

// clPlayerCar
enum
{
    CAR_WHEELS = 0xA0,  // those on the ground
    CAR_PHYSICS = 0xCC, // a pointer to a pointer to clXnContBase, below
    CAR_PLAYER = 0x348, // a byte: this cabinet's
    CAR_BOOST = 0x860,  // its speed times this, 1 without a boost
    CAR_BOOST_LENGTH = 0x868, // in pictures
    CAR_BOOST_PASSED = 0x86C,
    CAR_GROUND = 0xBF4, // the kinds of ground under the wheels, a bit each
    CAR_FINISHED = 0xC30, // a byte: past the goal, the game drives
    PHYSICS_REVS = 0x728, // a minute, 1000 to 15000
    PHYSICS_KMH = 0x72C,
    PHYSICS_SLIDE = 0x734, // sideways: 1 in a bend, 4 in a drift
};
// How a ground feels, by its kind (the bit's number)
struct Ground
{
    int kind;
    float shake;  // the vibration
    int periodMs; // its period; for a pattern, at 100 km/h
    int pattern;  // stones or planks: the faster, the shorter the period
    float uneven; // knocks to both sides, at random
};
static const Ground g_grounds[] = {
    {8, 0.22f, 40, 1, 0.04f},   // planks
    {4, 0.16f, 75, 0, 0.12f},   // grass: soft and uneven
    {12, 0.15f, 45, 1, 0.02f},  // cobbles
    {14, 0.09f, 90, 0, 0.08f},  // sand: softer
    {3, 0.10f, 42, 0, 0.05f},   // earth: finer
    {7, 0.09f, 110, 0, 0.03f},  // water: slow waves
    {9, 0.07f, 90, 1, 0},       // slabs: their joints
    {10, 0.10f, 26, 0, 0},      // a ramp's grid
};
static const Ground g_smooth = {-1, 0.015f, 28, 0, 0}; // asphalt and the like

struct Kart
{
    DWORD at; // GetTickCount's, 0 none
    float kmh, slide;
    float revs;  // 0..1
    float boost; // 0..1
    DWORD ground;
    int wheels;
    DWORD leftGround; // since when it flies, 0 on the ground
    DWORD landed;
    float landing; // 0..1
};
static SRWLOCK g_lock = SRWLOCK_INIT;
static Kart g_kart; // under g_lock

static void(__fastcall *oUpdate)(BYTE *, void *, float);
static void __fastcall update(BYTE *car, void *edx, float passed)
{
    oUpdate(car, edx, passed);
    if (!car[CAR_PLAYER])
        return;
    static int started;
    if (!started) // the game's options are read by now
    {
        started = 1;
        read_options();
    }
    if (!g_on)
        return;
    const DWORD now = GetTickCount() | 1;
    BYTE **holder = *(BYTE ***)(car + CAR_PHYSICS), *physics = holder ? *holder : NULL;
    const int driven = physics && !car[CAR_FINISHED];
    AcquireSRWLockExclusive(&g_lock);
    Kart &k = g_kart;
    if (!driven || k.at && now - k.at > 500) // another race
        memset(&k, 0, sizeof k);
    if (driven)
    {
        const float kmh = *(float *)(physics + PHYSICS_KMH), slide = *(float *)(physics + PHYSICS_SLIDE);
        k.at = now;
        k.kmh = isfinite(kmh) ? fminf(fabsf(kmh), 300.0f) : 0;
        k.slide = isfinite(slide) ? fabsf(slide) : 0;
        const float revs = *(float *)(physics + PHYSICS_REVS), boost = *(float *)(car + CAR_BOOST);
        const float length = *(float *)(car + CAR_BOOST_LENGTH), gone = *(float *)(car + CAR_BOOST_PASSED);
        k.revs = isfinite(revs) ? fminf(fmaxf((revs - 1500.0f) / 13500.0f, 0.0f), 1.0f) : 0;
        // Strongest as it kicks in, half of it at its end
        k.boost = boost > 1.01f && length > 0 && gone >= 0 ? fminf(0.4f + boost - 1, 1.0f) * (1 - 0.5f * fminf(gone / length, 1.0f)) : 0;
        k.ground = *(DWORD *)(car + CAR_GROUND);
        k.wheels = *(int *)(car + CAR_WHEELS);
        if (k.wheels <= 0 && !k.leftGround)
            k.leftGround = now;
        else if (k.wheels > 0 && k.leftGround)
        {
            const DWORD flown = now - k.leftGround;
            k.leftGround = 0;
            if (flown > 250) // shorter: a hop, the game has its own shake
            {
                k.landed = now;
                k.landing = fminf((float)flown / 1000.0f, 1.0f);
            }
        }
    }
    ReleaseSRWLockExclusive(&g_lock);
}

// ------------------------------------------------------------------------------
// The effects
// ------------------------------------------------------------------------------

// The vibration played by the wheel itself, sent when changed enough to be felt
static void vibrate(float v, int periodMs)
{
    static float last;
    static int lastPeriod;
    if (fabsf(v - last) < 0.003f && (v == 0) == (last == 0) && (v == 0 || abs(periodMs - lastPeriod) * 10 <= lastPeriod))
        return;
    wl_ffb_set_vibration(v, periodMs);
    last = v;
    lastPeriod = periodMs;
}

// The engine's shake, from side to side, > 0 to the left
static float engine_shake(const Kart &k)
{
    static LONGLONG last;
    static float phase;
    LARGE_INTEGER now, second;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&second);
    const float passed = fminf((float)(now.QuadPart - last) / second.QuadPart, 0.1f);
    last = now.QuadPart;
    // The revs only standing or nearly: driving, they would never stop
    const float revs = 0.25f * k.revs * fmaxf(1 - k.kmh / 40.0f, 0.0f), boost = 0.45f * k.boost;
    phase = fmodf(phase + passed * (boost > revs ? 13.0f : 8.0f + 5.0f * k.revs), 1.0f);
    return fmaxf(revs, boost) * sinf(phase * 6.2831853f) * gain(GAIN_ENGINE);
}

int mkdx_ffb_on(void)
{
    return oUpdate && g_on;
}

double mkdx_ffb_add(double wheel, int stiffness, int vibration)
{
    if (!oUpdate)
        return 0;
    AcquireSRWLockShared(&g_lock);
    const Kart k = g_kart;
    ReleaseSRWLockShared(&g_lock);
    const DWORD now = GetTickCount() | 1;
    // Nothing with the game's motor at rest, nor once the kart is no longer moved (a pause, the race left)
    if (!g_on || !k.at || (LONG)(now - k.at) > 200 || !stiffness)
    {
        vibrate(0, 0);
        return 0;
    }
    const float speed = fminf(k.kmh / 180.0f, 1.0f);
    float v = 0, knock = 0;
    int period = 30;
    if (k.wheels > 0)
    {
        const Ground *g = &g_smooth;
        for (int i = (int)(sizeof g_grounds / sizeof g_grounds[0]); i-- > 0;)
            if (k.ground >> g_grounds[i].kind & 1)
                g = &g_grounds[i]; // the first of the list under any wheel
        // In full from 40 km/h: the grass slows the kart, and must not fade with it
        const float roll = fminf(k.kmh / 40.0f, 1.0f) * gain(GAIN_ROAD);
        const float road = g->shake * roll;
        knock = g->uneven * roll * ((float)rand() / RAND_MAX * 2 - 1);
        const float scrub = 0.08f * fminf(fmaxf(k.slide - 1.5f, 0.0f) / 2.5f, 1.0f) * fminf(k.kmh / 60.0f, 1.0f) * gain(GAIN_DRIFT);
        v = road;
        period = g->pattern ? (int)fminf(fmaxf(g->periodMs * 100.0f / fmaxf(k.kmh, 1.0f), 25.0f), 150.0f) : g->periodMs;
        if (scrub > road)
        {
            v = scrub;
            period = 28;
        }
        const float since = (float)(now - k.landed) / 250.0f;
        const float thump = k.landed && since < 1 ? 0.3f * k.landing * (1 - since) * gain(GAIN_KERBS) : 0;
        if (thump > v)
        {
            v = thump;
            period = 60;
        }
    }
    vibrate(vibration ? 0 : fminf(v, 1.0f), period); // the game's own shake alone
    return stiffness / 127.0 * 0.5 * speed * gain(GAIN_STEERING) * wheel + knock + engine_shake(k);
}

// ------------------------------------------------------------------------------

void mkdx_ffb_install(void)
{
    BYTE *base = (BYTE *)GetModuleHandleW(NULL);
    if (memcmp(base + CAR_UPDATE, g_updateBytes, sizeof g_updateBytes))
    {
        wl_log("mkdx: unexpected code of the player's kart: no physics force feedback");
        return;
    }
    wl_game_option_hooks("FFB_PHYSICS", on_apply, NULL);
    for (int i = 0; i < GAINS; i++)
        wl_game_option_hooks(g_gainKeys[i], g_gainApply[i], NULL);
    if (wl_hook_code(base + CAR_UPDATE, (void *)update, (void **)&oUpdate, "Mario Kart DX's player kart update"))
        wl_log("mkdx: physics force feedback available (FFB_PHYSICS)");
}

#endif
