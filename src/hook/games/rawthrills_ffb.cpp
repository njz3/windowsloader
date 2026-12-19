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

// The physics force feedback of The Fast and the Furious, its Drift and SuperCars (rawthrills_ffb.h),
// built as linuxloader's Cruis'n Blast's (cruisnBlastFfb.c, njz3's design). The games' own force is
// a centring of the wheel by its position, the same at any speed (The Fast and the Furious: its
// stiffness, its non-linearity and a damping of the wheel's speed, +0x41790), nothing of the road
// or of the knocks: it is kept, and these are added from the player's car, read 100 times a second:
// - the steering's weight: a spring growing with the speed and the cornering, the tyres' resistance
//   (a damper), heavy at a standstill, lighter on loose ground, gone in the air;
// - a slide (the car's path away from where it points): the wheel drawn towards the counter-steer,
//   the tyres' scrub;
// - the engine: its revs shake the wheel (more on the throttle), the rev limiter buzzes, each gear
//   change knocks;
// - the ground: the asphalt's grain at speed, other hard ground coarser, the grass and the dirt
//   rumbling (The Fast and the Furious: under each wheel, pulling to the side that is in them);
// - the kerbs and the bumps: each wheel's jolt against the body, a front wheel's jerking the steering
//   to its side, a rear wheel's shaking it;
// - the knocks: walls and cars from their side, a scrape along a wall, the landings.
// Only in the player's race (not the attract's), nothing added in the air.
// Measured in the agent mode (2026-12): the fields below, the same in the three games' builds but
// moved; the physics steps at 60 Hz, its own counter telling the time between two readings.

#include <windows.h>
#include <mmsystem.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "ffb.h"
#include "game.h"
#include "log.h"
#include "rawthrills_ffb.h"

#if defined(_M_IX86)

// ------------------------------------------------------------------------------
// The games' cars
// ------------------------------------------------------------------------------

struct CarFields
{
    const char *name;
    unsigned carPtr;               // the global holding the player's car
    unsigned check;                // code reading it (the build checked)
    unsigned char checkBytes[8];
    int checkLength;
    unsigned mode;                 // the game's mode (rawthrills.cpp's fnf_race...)
    int race;                      // its value in a race
    int start;                     // its value at the start's countdown (loading, then the physics running
                                   // with the revs before GO, the throttle still 0)
    int select[2];                 // the modes of a player's choices before a race
    unsigned flags;                // int: 0x20 touching a wall or a car, airBit in the air
    unsigned airBit;               // 0: none, the air counter tells it
    unsigned contact;              // float, the contact's strength (0.1..0.3)
    unsigned points;               // 8 x 3 floats: the wheels (front left, front right, rear left,
                                   // rear right) then the body's
    unsigned wheelGround;          // 4 ints, bit 0 touching (0: none)
    unsigned wheelMaterial;        // 4 ints, the ground's material under each wheel (0: none)
    unsigned touched;              // ints, the materials the car touched last (0: none)
    int touchedCount;
    unsigned matrix;               // 3 rows of 4 floats: its columns right, up, forward
    unsigned gear, rpm, revLimit, throttle, velocity, airCount, steps;
    unsigned boost;                // 3 floats: a boost's (double gas, the start's) rise 0..amount, its
                                   // amount (0.47-0.52), the seconds left (0: none)
    unsigned power;                // float, the engine's power factor: 1, 1.14-1.19 in a nitro, 1.2 in
                                   // Drift's and SuperCars' start boost (0: none, no nitro found)
    float slideFull;               // degrees of slide for the full counter-steer
    float joltFloor;               // m/s, a wheel's jolt below which the suspension's own
    float knock, knockFull;        // m/s per step, a knock's least and full jerk (the cornering's
                                   // and the physics' own below)
    unsigned objects;              // int, a global changed when the player's car hits a thing of the
                                   // track (a hydrant, a lamp, a barrier, a cone): The Fast and the
                                   // Furious' damage in dollars (by the thing's weight, 5000 the big
                                   // ones), Drift's and SuperCars' frame of the hit's sound (the
                                   // things' "sound" script command, a few frames held back)
    int objectsDamage;             // 1: objects counts the damage (its rise the hit's weight)
};

// The materials (their low 4 bits; 0xB110 the asphalt, 0xB116 the grass, the dirt, seen against
// the pictures of the races)
enum
{
    MAT_ASPHALT = 0,
    MAT_LOOSE = 6
};

static const CarFields g_fields[] = {
    // The Fast and the Furious: its car object at 0x971980
    {"The Fast and the Furious", 0x4c874c, 0x432335, {0xa1, 0x4c, 0x87, 0x4c, 0x00}, 5, 0x5ab0ac, 13, 12, {4, 4},
     0x10, 0x01, 0x5c, 0x144, 0x1c0, 0x760, 0, 0, 0x890,
     0x84c, 0x854, 0x8e4, 0x8e8, 0x838, 0x868, 0x9d0, 0x954, 0x938, 12.0f, 1.0f, 2.5f, 10.0f, 0x5af080, 1},
    // Drift: a heap object
    {"Drift", 0x536b9c, 0x44ec82, {0xa1, 0x9c, 0x6b, 0x53, 0x00}, 5, 0x59a3d0, 12, 11, {3, 6},
     0x1c, 0, 0x7c0, 0x14c, 0, 0, 0x310, 5, 0x90,
     0x7d8, 0x7e0, 0x7e4, 0x7e8, 0x7f0, 0x844, 0x7b8, 0x87c, 0x82c, 25.0f, 0.4f, 5.0f, 22.0f, 0x59b24c, 0},
    // SuperCars: a heap object, Drift's fields 0x18 further
    {"SuperCars", 0x702804, 0x450b06, {0x8b, 0x0d, 0x04, 0x28, 0x70, 0x00}, 6, 0x76f1b4, 13, 12, {3, 6},
     0x1c, 0, 0x7d8, 0x14c, 0, 0, 0x310, 6, 0x90,
     0x7f0, 0x7f8, 0x7fc, 0x800, 0x808, 0x85c, 0x7d0, 0x894, 0x844, 15.0f, 0.5f, 6.0f, 25.0f, 0x4797ba0, 0},
};

static const CarFields *g_car;
static unsigned char *g_exe;
static unsigned g_base;

static unsigned char *va(unsigned a)
{
    return g_exe + (a - g_base);
}

// ------------------------------------------------------------------------------
// The options
// ------------------------------------------------------------------------------

static volatile LONG g_on;
static volatile LONG g_gain[7] = {100, 100, 100, 100, 100, 100, 100};
enum
{
    GAIN_STEERING,
    GAIN_DRIFT,
    GAIN_ROAD,
    GAIN_ENGINE,
    GAIN_KERBS,
    GAIN_IMPACTS,
    GAIN_GAME
};
static const char *const g_gainKeys[7] = {"FFB_PHYSICS_STEERING", "FFB_PHYSICS_DRIFT", "FFB_PHYSICS_ROAD", "FFB_PHYSICS_ENGINE",
                                          "FFB_PHYSICS_KERBS", "FFB_PHYSICS_IMPACTS", "FFB_PHYSICS_GAME"};

static void on_apply(const char *v)
{
    InterlockedExchange(&g_on, wl_parse_bool(v, 0));
}

#define GAIN_APPLY(i)                                                                                                                 \
    static void gain_apply_##i(const char *v)                                                                                         \
    {                                                                                                                                 \
        int g = v ? atoi(v) : 100;                                                                                                    \
        InterlockedExchange(&g_gain[i], g < 0 ? 0 : g > 200 ? 200 : g);                                                               \
    }
GAIN_APPLY(0)
GAIN_APPLY(1)
GAIN_APPLY(2)
GAIN_APPLY(3)
GAIN_APPLY(4)
GAIN_APPLY(5)
GAIN_APPLY(6)
static void (*const g_gainApply[7])(const char *) = {gain_apply_0, gain_apply_1, gain_apply_2, gain_apply_3,
                                                     gain_apply_4, gain_apply_5, gain_apply_6};

static float gain(int i)
{
    return (float)g_gain[i] / 100.0f;
}

// ------------------------------------------------------------------------------
// The car read: what one reading gives
// ------------------------------------------------------------------------------

struct Reading
{
    unsigned steps;  // the physics' counter
    float velocity[3];
    float right[3], up[3], forward[3];
    float points[8][3];
    float contact;
    int touching; // a wall, a car
    int air;
    int gear;
    float rpm, revLimit, throttle;
    int wheelGround[4];
    int wheelMaterial[4];
    int material[8];
    int materials;
    int objects;  // the things hit's counter (CarFields' objects)
    float boost;  // a double gas or start boost: its rise, 0 none
    int nitro;    // the engine's power raised without such a boost: the nitro
};

static float dot3(const float *a, const float *b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

// The player's car read; 0 out of the race or when its object cannot be read (made, freed)
static int read_car(Reading *r)
{
    const CarFields *f = g_car;
    __try
    {
        const unsigned char *car = *(const unsigned char *const *)va(f->carPtr);
        if (!car)
            return 0;
        r->steps = *(const unsigned *)(car + f->steps);
        r->objects = *(const int *)va(f->objects);
        memcpy(r->velocity, car + f->velocity, sizeof r->velocity);
        const float *m = (const float *)(car + f->matrix); // rows of 4
        for (int i = 0; i < 3; i++)
        {
            r->right[i] = m[i * 4 + 0];
            r->up[i] = m[i * 4 + 1];
            r->forward[i] = m[i * 4 + 2];
        }
        memcpy(r->points, car + f->points, sizeof r->points);
        unsigned flags = *(const unsigned *)(car + f->flags);
        r->touching = (flags & 0x20) != 0;
        r->contact = *(const float *)(car + f->contact);
        if (!(r->contact >= 0.0f && r->contact < 10.0f))
            r->contact = 0.0f;
        r->air = *(const int *)(car + f->airCount) > 0 || (f->airBit && (flags & f->airBit));
        r->gear = *(const int *)(car + f->gear);
        r->rpm = *(const float *)(car + f->rpm);
        r->revLimit = *(const float *)(car + f->revLimit);
        r->throttle = *(const float *)(car + f->throttle);
        for (int w = 0; w < 4; w++)
        {
            r->wheelGround[w] = f->wheelGround ? (*(const int *)(car + f->wheelGround + w * 4) & 1) : !r->air;
            r->wheelMaterial[w] = f->wheelMaterial ? *(const int *)(car + f->wheelMaterial + w * 4) : -1;
        }
        const float *boost = (const float *)(car + f->boost);
        r->boost = boost[2] > 0.0f && boost[2] < 10.0f && boost[1] > 0.0f && boost[1] < 2.0f && boost[0] > 0.0f ? fminf(boost[0], 1.0f) : 0.0f;
        float power = f->power ? *(const float *)(car + f->power) : 1.0f;
        // (Drift's and SuperCars' start boost sets 1.2 with its timer: not a nitro; a nitro in a boost still counts)
        r->nitro = power > 1.01f && power < 3.0f && !(power > 1.195f && boost[2] > 0.0f && boost[2] < 10.0f);
        r->materials = 0;
        for (int i = 0; i < f->touchedCount && i < 8; i++)
        {
            int m8 = *(const int *)(car + f->touched + i * 4);
            if ((m8 & 0xFFF0) == 0xB110)
                r->material[r->materials++] = m8;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return 0;
    }
    // A car being made or torn down: its axes not yet set
    float n = dot3(r->forward, r->forward);
    if (!(n > 0.9f && n < 1.1f) || !(fabsf(r->velocity[0]) < 500 && fabsf(r->velocity[1]) < 500 && fabsf(r->velocity[2]) < 500))
        return 0;
    if (!(r->rpm >= 0 && r->rpm < 30000))
        r->rpm = 0;
    if (!(r->revLimit > 1000 && r->revLimit < 30000))
        r->revLimit = 8000;
    if (!(r->throttle >= 0 && r->throttle <= 1))
        r->throttle = 0;
    return 1;
}

// The player's race: the race mode (and its start's countdown's) after a choice of the player's
// (track, upgrades), not the attract's demo race (entered from the attract, mode 0, with no choice)
static int player_race(void)
{
    static int chosen;
    int mode = *(volatile int *)va(g_car->mode);
    if (mode == g_car->select[0] || mode == g_car->select[1])
        chosen = 1;
    else if (mode == 0)
        chosen = 0;
    return chosen && (mode == g_car->race || mode == g_car->start);
}

// ------------------------------------------------------------------------------
// The effects
// ------------------------------------------------------------------------------

// What the readings tell, kept between them
static struct
{
    int valid; // last reading in the player's race
    Reading last;
    float speed, slide, latG; // m/s, degrees (+ the path to the right of where the car points), g
    float hv[4];              // each wheel's speed along the car's up against the body's
    int hvValid;
    int airFrames;            // readings in the air
    float vUpMin;             // the lowest speed upwards in the air (falling: < 0)
    int scrapeReadings;
    float accel[3];  // the speed's change per step along the ground, smoothed
    float push;      // m/s/s, while touching a car or a wall: the side push beyond the cornering (+ to the right)
    int sinceHit;    // steps since the last knock
    int sinceBump;   // steps since the last light knock (kept apart: a brush does not hold back the knock after it)
    int gear, newGear, newGearSteps;
    int driveGear; // the last forward gear held (a lever's neutral between two)
    // Counted for the effects: the events between two of their ticks
    int shifts, shiftSign;
    int hits;
    float hitStrength, hitSide; // the last hit's, side + to the left
    int landings;
    float landingStrength;
    int bumps;          // light knocks: things run over (cones, signs, bins), a brush with a car
    float bumpSide;
    int objectHits;     // things of the track hit (the game's own count: a hydrant, a lamp, a barrier)
    float objectStrength, objectSide;
    float recentJerk, recentSide; // the strongest jerk of the last steps (fading) and its side: a thing hit's
    int nitros;         // nitros fired
    int wasNitro;
    double kickTotal, joltTotal; // the wheels' knocks (+ to the left) and their shake, summed
    // The ground under each side, shares 0..1: [0] left, [1] right
    float loose[2], hard[2], asphalt[2];
    int ground; // some wheel touching
} g_car_state;

static struct
{
    DWORD lastMs;
    unsigned seed;
    float noise;
    float slideSmooth, latSmooth, weightSmooth, airSmooth, rpmSmooth, stillSmooth;
    int shifts, hits, landings, bumps, nitros, objectHits;
    DWORD shiftMs, hitMs, landMs, bumpMs, nitroMs, objectMs;
    float objectStrength, objectSide;
    float bumpSide, boostSmooth, nitroSmooth;
    int shiftSign;
    float hitStrength, hitSide, landStrength;
    double kickTotal, joltTotal;
    float kick, jolt;
    float pushSmooth, rpmLast, revKick;
    float gameScale; // the game's own centring by the speed (1 out of the race)
} g_fx;

struct Out
{
    float constant; // + to the left
    float spring, springCentre, springSaturation;
    float damper;
    float sine;
    int periodMs;
};

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

// The events played, the first ones logged
static int g_eventsLogged;
#define EVENT_LOG(...)                                                                                                                \
    do                                                                                                                                \
    {                                                                                                                                 \
        if (g_eventsLogged++ < 100)                                                                                                   \
            wl_log(__VA_ARGS__);                                                                                                      \
    } while (0)

static float noise_step(void)
{
    g_fx.seed = g_fx.seed * 1664525u + 1013904223u;
    return (float)(g_fx.seed >> 8) / (float)(1u << 24) * 2.0f - 1.0f;
}

// A vibration offered: the strongest of a tick is the one the wheel's sine plays
static void offer_sine(Out *out, float strength, float periodMs)
{
    if (strength <= out->sine || strength <= 0.0f)
        return;
    out->sine = strength;
    out->periodMs = (int)clampf(periodMs, 4.0f, 1000.0f);
}

static void reset_state(void)
{
    g_car_state.valid = 0;
    g_car_state.hvValid = 0;
    g_car_state.airFrames = 0;
    g_car_state.scrapeReadings = 0;
    g_car_state.gear = 0;
    g_car_state.driveGear = 0;
    g_car_state.newGearSteps = 0;
    g_car_state.sinceHit = 100;
    g_car_state.sinceBump = 100;
    g_car_state.recentJerk = 0.0f;
    memset(g_car_state.accel, 0, sizeof g_car_state.accel);
    g_car_state.ground = 0;
    g_car_state.wasNitro = 0;
}

// A new reading (the physics stepped): what changed since the last
static void take(const Reading *r)
{
    auto &s = g_car_state;
    const Reading *p = s.valid ? &s.last : NULL;
    float dt = p ? (float)(r->steps - p->steps) / 60.0f : 0.0f;
    if (p && !(dt > 0.0f && dt < 0.25f))
        p = NULL; // the counter set again: a new start
    float v[3] = {r->velocity[0], r->velocity[1], r->velocity[2]};
    s.speed = sqrtf(dot3(v, v));
    float lat = dot3(v, r->right), lon = dot3(v, r->forward);
    s.slide = s.speed > 4.0f ? (float)(atan2(lat, fabs(lon)) * 57.29578) : 0.0f;

    // The cornering: the speed times the turn's rate (the forward axis turning about the up axis)
    if (p)
    {
        float c[3] = {p->forward[1] * r->forward[2] - p->forward[2] * r->forward[1], p->forward[2] * r->forward[0] - p->forward[0] * r->forward[2],
                      p->forward[0] * r->forward[1] - p->forward[1] * r->forward[0]};
        float yaw = dot3(c, r->up) / dt;
        s.latG = clampf(fabsf(yaw) * s.speed / 9.81f, 0.0f, 4.0f);
    }

    // The air: the landing after some time in it, its strength by the fall's speed
    if (r->air)
    {
        if (!s.airFrames)
            s.vUpMin = 0.0f;
        s.airFrames++;
        s.vUpMin = fminf(s.vUpMin, v[1]);
    }
    else
    {
        if (s.airFrames >= 6 && p) // a tenth of a second or more
        {
            s.landings++;
            s.landingStrength = clampf((-s.vUpMin - 2.0f) / 12.0f, 0.15f, 1.0f);
        }
        s.airFrames = 0;
    }

    // A gear change while driving, once the new gear held 150 ms (the automatic gearbox hunting
    // between two gears when the wheels spin: not played)
    int steps = p ? (int)(r->steps - p->steps) : 0;
    if (r->gear == s.gear)
        s.newGearSteps = 0;
    else
    {
        s.newGearSteps = r->gear == s.newGear ? s.newGearSteps + steps : 0;
        s.newGear = r->gear;
        if (!s.gear || s.newGearSteps >= 9)
        {
            if (s.driveGear >= 1 && s.driveGear <= 7 && r->gear >= 1 && r->gear <= 7 && r->gear != s.driveGear && s.speed > 5.0f)
            {
                s.shifts++;
                s.shiftSign = r->gear > s.driveGear ? 1 : -1;
            }
            if (r->gear >= 1 && r->gear <= 7)
                s.driveGear = r->gear;
            s.gear = r->gear;
            s.newGearSteps = 0;
        }
    }

    // The knocks: the jerk, the speed's change along the ground in one step against its change
    // before (a corner's, the brakes' steady); from the side the car is pushed away from: the
    // wheel knocked towards the obstacle. A wall touched gently: a light knock. One a crash
    s.sinceHit += steps;
    s.sinceBump += steps;
    if (p && !r->air && !p->air)
    {
        float dv[3] = {v[0] - p->velocity[0], v[1] - p->velocity[1], v[2] - p->velocity[2]};
        float up = dot3(dv, r->up), k = 1.0f / (float)(steps > 0 ? steps : 1);
        float h[3] = {(dv[0] - up * r->up[0]) * k, (dv[1] - up * r->up[1]) * k, (dv[2] - up * r->up[2]) * k};
        float j[3] = {h[0] - s.accel[0], h[1] - s.accel[1], h[2] - s.accel[2]};
        float jerk = sqrtf(dot3(j, j));
        int rising = r->touching && !p->touching && jerk > 0.5f;
        s.recentJerk *= powf(0.6f, (float)steps);
        if (jerk > s.recentJerk)
        {
            s.recentJerk = jerk;
            s.recentSide = clampf(dot3(j, r->right) / (jerk + 1e-6f) * 1.5f, -1.0f, 1.0f);
        }
        // touching a car or a wall (the car's flag): a jerk from a third of a knock's is a body's blow,
        // heavy (another car's weight), not a thing run over's
        // (at the touch's start only: along a wall the push and the scrape play, not a knock 6 times a second)
        int contact = (r->touching || p->touching) && s.scrapeReadings < 3 && jerk > g_car->knock * 0.3f;
        // a light knock (something run over: not touching a car or a wall): a third of a knock's least
        // jerk, its own event
        if (jerk > g_car->knock * 0.3f && jerk <= g_car->knock && !contact && !rising && s.sinceHit > 9 && s.sinceBump > 9 && s.speed > 5.0f)
        {
            s.bumps++;
            s.sinceBump = 0;
            s.bumpSide = clampf(dot3(j, r->right) / (jerk + 1e-6f) * 1.5f, -1.0f, 1.0f);
        }
        if ((jerk > g_car->knock || rising || contact) && (s.sinceHit > 9 || jerk > s.hitStrength * g_car->knockFull * 1.5f))
        {
            s.hits++;
            s.sinceHit = 0;
            s.hitStrength = jerk > g_car->knock ? clampf(jerk / g_car->knockFull, 0.15f, 1.0f) : 0.1f;
            if (contact || rising) // a car's or a wall's blow: at least a firm one
                s.hitStrength = clampf(0.35f + 0.65f * jerk / g_car->knockFull, 0.35f, 1.0f);
            float side = dot3(j, r->right) / (jerk + 1e-6f); // + pushed to the right: the obstacle on the left
            s.hitSide = clampf(side * 1.5f, -1.0f, 1.0f);
        }
        for (int i = 0; i < 3; i++)
            s.accel[i] += (h[i] - s.accel[i]) * 0.5f;
    }
    else
        memset(s.accel, 0, sizeof s.accel);
    s.scrapeReadings = r->touching ? s.scrapeReadings + 1 : 0;

    // A side push (a car coming from the left, a wall leaned on): the acceleration across the car
    // beyond the cornering's (the turn's rate times the speed), while it touches something
    s.push = 0.0f;
    if (p && r->touching && !r->air)
    {
        // the turn: p->forward x r->forward = its rate times dt (a small turn of a unit axis)
        float w[3] = {(p->forward[1] * r->forward[2] - p->forward[2] * r->forward[1]) / dt,
                      (p->forward[2] * r->forward[0] - p->forward[0] * r->forward[2]) / dt,
                      (p->forward[0] * r->forward[1] - p->forward[1] * r->forward[0]) / dt};
        float centripetal[3] = {w[1] * v[2] - w[2] * v[1], w[2] * v[0] - w[0] * v[2], w[0] * v[1] - w[1] * v[0]};
        float a[3] = {s.accel[0] * 60.0f - centripetal[0], s.accel[1] * 60.0f - centripetal[1], s.accel[2] * 60.0f - centripetal[2]};
        s.push = clampf(dot3(a, r->right), -60.0f, 60.0f);
    }

    // The wheels' jolts: each wheel's speed along the car's up against the body's, changed since
    // the last step; what the four share (the whole car rising, falling) taken off. Not in the air
    // nor at the landing (its own knock)
    float body[3] = {0, 0, 0};
    for (int k = 4; k < 8; k++)
        for (int i = 0; i < 3; i++)
            body[i] += r->points[k][i] * 0.25f;
    float hv[4], shared = 0.0f, jolt[4];
    for (int w = 0; w < 4; w++)
    {
        float d[3] = {r->points[w][0] - body[0], r->points[w][1] - body[1], r->points[w][2] - body[2]};
        float hgt = dot3(d, r->up);
        static float lastHgt[4];
        hv[w] = p ? (hgt - lastHgt[w]) / dt : 0.0f;
        lastHgt[w] = hgt;
        jolt[w] = s.hvValid ? hv[w] - s.hv[w] : 0.0f;
        shared += jolt[w] * 0.25f;
    }
    int settled = p && s.hvValid && !r->air && s.airFrames == 0 && !p->air;
    for (int w = 0; w < 4; w++)
        s.hv[w] = hv[w];
    s.hvValid = p != NULL && !r->air;
    if (settled)
        for (int w = 0; w < 4; w++)
        {
            float j = jolt[w] - shared;
            if (!(j > -20.0f && j < 20.0f) || !r->wheelGround[w])
                continue;
            float floor = g_car->joltFloor;
            float impulse = j > floor ? j - floor : j < -floor ? (j + floor) * 0.4f : 0.0f;
            if (impulse == 0.0f)
                continue;
            impulse *= 0.06f;
            if (w < 2) // a front wheel: the steering to its side (a kerb under the left one turns it left)
                s.kickTotal += (w == 0 ? 1.0f : -1.0f) * fabsf(impulse) * (impulse > 0.0f ? 1.0f : 0.4f);
            s.joltTotal += fabsf(impulse) * (w < 2 ? 1.0f : 0.6f);
        }

    // The ground: under each wheel (the front ones the most), else the materials the car touched
    float weight[2] = {0, 0}, loose[2] = {0, 0}, hard[2] = {0, 0}, asphalt[2] = {0, 0};
    s.ground = 0;
    for (int w = 0; w < 4; w++)
    {
        if (!r->wheelGround[w])
            continue;
        s.ground = 1;
        float share = w < 2 ? 1.0f : 0.4f;
        int side = w == 0 || w == 2 ? 0 : 1;
        int m = r->wheelMaterial[w];
        if (m < 0)
            continue;
        weight[side] += share;
        int kind = m & 0xF;
        loose[side] += share * (kind == MAT_LOOSE);
        asphalt[side] += share * (kind == MAT_ASPHALT);
        hard[side] += share * (kind != MAT_LOOSE && kind != MAT_ASPHALT);
    }
    if (!g_car->wheelMaterial && r->materials && s.ground)
        for (int i = 0; i < r->materials; i++)
        {
            int kind = r->material[i] & 0xF;
            for (int side = 0; side < 2; side++)
            {
                weight[side] += 1.0f;
                loose[side] += kind == MAT_LOOSE;
                asphalt[side] += kind == MAT_ASPHALT;
                hard[side] += kind != MAT_LOOSE && kind != MAT_ASPHALT;
            }
        }
    for (int side = 0; side < 2; side++)
    {
        float k = weight[side] > 0.0f ? 1.0f / weight[side] : 0.0f;
        s.loose[side] = loose[side] * k;
        s.hard[side] = hard[side] * k;
        s.asphalt[side] = weight[side] > 0.0f ? asphalt[side] * k : (s.ground ? 1.0f : 0.0f);
    }

    // A thing of the track hit (the game's count changed): its weight by The Fast and the Furious'
    // damage (61 a bin, 280 to 829 a lamp or a sign, 5000 the big ones), a firm one in the others; its side the
    // jerk's of these steps (a weak jerk, a thing hit nearly head on: towards it a little). The light
    // knock it brings not played on top, also when counted in this same step
    if (p && r->objects != p->objects && (!g_car->objectsDamage || r->objects > p->objects) && s.speed > 2.0f)
    {
        s.objectHits++;
        int amount = r->objects - p->objects;
        s.objectStrength = g_car->objectsDamage ? clampf(0.35f + 0.1f * log2f((float)amount / 50.0f), 0.35f, 1.0f) : 0.6f;
        s.objectSide = s.recentSide * clampf(s.recentJerk / (g_car->knock * 0.3f), 0.0f, 1.0f);
        if (s.sinceBump == 0)
            s.bumps--; // its jerk counted as a light knock above: the thing's thud instead
        s.sinceBump = 0;
    }

    // The nitro fired
    if (r->nitro && !s.wasNitro)
        s.nitros++;
    s.wasNitro = r->nitro;

    s.last = *r;
    s.valid = 1;
}

// The effects at now (about 100 times a second)
static void effects(DWORD now, Out *out)
{
    memset(out, 0, sizeof *out);
    auto &s = g_car_state;
    float dt = g_fx.lastMs ? clampf((float)(now - g_fx.lastMs) / 1000.0f, 0.0f, 0.1f) : 0.01f;
    g_fx.lastMs = now;
    if (!g_fx.seed)
        g_fx.seed = 0x9e3779b9u;
    if (!s.valid)
    {
        // Out of a race: nothing added, the events since then not played at the next one
        g_fx.shifts = s.shifts;
        g_fx.hits = s.hits;
        g_fx.landings = s.landings;
        g_fx.bumps = s.bumps;
        g_fx.nitros = s.nitros;
        g_fx.objectHits = s.objectHits;
        g_fx.bumpMs = g_fx.nitroMs = g_fx.objectMs = 0;
        g_fx.boostSmooth = g_fx.nitroSmooth = 0.0f;
        g_fx.kickTotal = s.kickTotal;
        g_fx.joltTotal = s.joltTotal;
        g_fx.shiftMs = g_fx.hitMs = g_fx.landMs = 0;
        g_fx.slideSmooth = g_fx.latSmooth = g_fx.weightSmooth = g_fx.airSmooth = g_fx.rpmSmooth = g_fx.stillSmooth = 0.0f;
        g_fx.kick = g_fx.jolt = 0.0f;
        g_fx.pushSmooth = g_fx.revKick = 0.0f;
        g_fx.rpmLast = 0.0f;
        g_fx.gameScale = 1.0f;
        return;
    }
    const Reading *r = &s.last;
    float steering = gain(GAIN_STEERING), drift = gain(GAIN_DRIFT), road = gain(GAIN_ROAD), engine = gain(GAIN_ENGINE);
    float kerbs = gain(GAIN_KERBS), impacts = gain(GAIN_IMPACTS);
    float pace = clampf(s.speed / 60.0f, 0.0f, 1.0f); // 60 m/s, 216 km/h: full
    float left = 0.0f;                                  // the constant, + to the left
    // In the air nothing of these: faded out within 30 ms
    g_fx.airSmooth += ((r->air ? 1.0f : 0.0f) - g_fx.airSmooth) * fminf(dt / 0.03f, 1.0f);
    float grounded = 1.0f - g_fx.airSmooth;

    // The steering's weight: light when slow, heavier with the speed and in a fast corner (the
    // tyres' load), lighter on loose ground; at a standstill the tyres' friction on the ground
    float looseFront = (s.loose[0] + s.loose[1]) * 0.5f;
    g_fx.latSmooth += (s.latG - g_fx.latSmooth) * fminf(dt / 0.15f, 1.0f);
    float grip = 1.0f - 0.3f * looseFront;
    float weight = (0.04f + 0.36f * powf(pace, 0.7f) + 0.10f * clampf(g_fx.latSmooth / 2.0f, 0.0f, 1.0f)) * grip;
    g_fx.weightSmooth += (weight - g_fx.weightSmooth) * fminf(dt / 0.15f, 1.0f);
    out->spring = steering * g_fx.weightSmooth * grounded;
    float still = clampf(1.0f - s.speed / 4.0f, 0.0f, 1.0f);
    g_fx.stillSmooth += (still * still - g_fx.stillSmooth) * fminf(dt / 0.3f, 1.0f);
    // standing (the start's countdown) the tyres scrub on the ground: a heavy damper
    out->damper = steering * (0.04f + 0.08f * pace + 0.30f * g_fx.stillSmooth) * grounded;
    // The game's own centring, the same at any speed: lighter when slow, heavier fast
    g_fx.gameScale = 1.0f + (steering > 1.0f ? 1.0f : steering) * (0.5f * powf(pace, 0.7f) - 0.4f) * grounded;

    // A slide: the wheel drawn towards the counter-steer, from 2 degrees of the path away from the
    // car's axis, full at slideFull; a spin (past 70 degrees) let go. The spring's centre moved there
    g_fx.slideSmooth += ((r->air ? 0.0f : s.slide) - g_fx.slideSmooth) * fminf(dt / 0.06f, 1.0f);
    float angle = fabsf(g_fx.slideSmooth);
    float slide = clampf((angle - 2.0f) / (g_car->slideFull - 2.0f), 0.0f, 1.0f) * clampf((80.0f - angle) / 10.0f, 0.0f, 1.0f);
    static int sliding;
    if (!sliding && slide > 0.5f && s.speed > 6.0f)
        EVENT_LOG("rawthrills: ffb: slide %.0f degrees at %.0f km/h", g_fx.slideSmooth, s.speed * 3.6f);
    sliding = slide > 0.5f ? 1 : slide < 0.1f ? 0 : sliding;
    if (slide > 0.0f && drift > 0.0f && s.speed > 6.0f)
    {
        float counter = g_fx.slideSmooth > 0.0f ? -1.0f : 1.0f; // the path to the right: steer right (-)
        out->spring += drift * 0.12f * slide * grounded;
        out->springCentre = counter * fminf(drift, 2.0f) * 0.35f * slide;
        left += counter * drift * 0.12f * slide * grounded;
        offer_sine(out, drift * 0.05f * slide * pace * grounded, 30.0f); // the tyres' scrub
        out->spring -= steering * 0.25f * slide * g_fx.weightSmooth; // the front lighter in a slide
    }
    out->springSaturation = clampf(out->spring * 1.6f, 0.0f, 1.0f);

    // The ground, at the speed it is crossed
    float roll = fminf(s.speed / 25.0f, 1.0f);
    if (s.ground && !r->air)
    {
        float loose = fmaxf(s.loose[0], s.loose[1]), hard = fmaxf(s.hard[0], s.hard[1]);
        float asphalt = fmaxf(s.asphalt[0], s.asphalt[1]);
        offer_sine(out, road * roll * loose * 0.12f, 45.0f);
        offer_sine(out, road * roll * hard * 0.035f, 30.0f); // some other hard ground, coarser
        offer_sine(out, road * 0.014f * pace * asphalt, 22.0f); // the asphalt's grain
        // The loose ground's bumps, filtered noise; the pull to the side that is in it
        g_fx.noise += (noise_step() - g_fx.noise) * fminf(dt / 0.05f, 1.0f);
        left += road * roll * loose * 0.10f * g_fx.noise;
        left += road * roll * (s.loose[0] - s.loose[1]) * 0.08f;
        out->damper += road * roll * loose * 0.04f;
    }

    // The kerbs and the bumps: each wheel's knocks, fading within some 60 ms; their shake 100 ms
    float kick = (float)(s.kickTotal - g_fx.kickTotal), jolt = (float)(s.joltTotal - g_fx.joltTotal);
    g_fx.kickTotal = s.kickTotal;
    g_fx.joltTotal = s.joltTotal;
    g_fx.kick = clampf(g_fx.kick * expf(-dt / 0.06f) + kick, -0.6f, 0.6f);
    g_fx.jolt = clampf(g_fx.jolt * expf(-dt / 0.10f) + jolt * 1.2f, 0.0f, 0.6f);
    left += kerbs * g_fx.kick;
    offer_sine(out, kerbs * g_fx.jolt, 25.0f);

    // The engine (as linuxloader's Cruis'n Blast's): its revs shake the wheel at 12 Hz idling to 50 Hz
    // at the top (as fast as the revs, up to 130 Hz, a wheel's motor would barely move), more on the
    // throttle and standing, the road taking over at speed. Revved standing or slow (the start's
    // countdown, its throttle still 0 in the car: the revs tell), the engine's torque rocks the car:
    // the wheel jerked to the left, back as the revs settle. The rev limiter buzzes
    g_fx.rpmSmooth += (r->rpm - g_fx.rpmSmooth) * fminf(dt / 0.1f, 1.0f);
    // (dt is 0 when GetTickCount has not moved: no rise then, rpmLast kept)
    float rise = g_fx.rpmLast > 0.0f && dt > 0.0f ? (r->rpm - g_fx.rpmLast) / dt : 0.0f; // revs per second
    if (dt > 0.0f)
        g_fx.rpmLast = r->rpm;
    float slow = 1.0f - fminf(s.speed / 6.0f, 1.0f);
    if (rise > 3000.0f)
        g_fx.revKick += fminf((rise - 3000.0f) / 30000.0f, 0.05f) * (0.3f + 0.7f * slow);
    g_fx.revKick = clampf(g_fx.revKick * expf(-dt / 0.12f), 0.0f, 0.28f);
    left += engine * g_fx.revKick * grounded;
    if (g_fx.rpmSmooth > 400.0f && grounded > 0.0f)
    {
        float revs = clampf((g_fx.rpmSmooth - 500.0f) / 7000.0f, 0.0f, 1.0f);
        float shake = engine * ((0.04f + 0.06f * revs + 0.06f * r->throttle) * (1.0f - 0.5f * pace) + 0.06f * revs * g_fx.stillSmooth) * grounded;
        offer_sine(out, shake, 1000.0f / (12.0f + 38.0f * revs));
        float limiter = r->revLimit * 0.96f;
        if (r->rpm > limiter && r->throttle > 0.5f)
            offer_sine(out, engine * 0.04f * fminf((r->rpm - limiter) / (r->revLimit * 0.04f), 1.0f) * grounded, 16.0f);
    }
    // A gear change: one smooth swing there and back, 90 ms
    if (s.shifts != g_fx.shifts)
    {
        g_fx.shifts = s.shifts;
        g_fx.shiftMs = now;
        g_fx.shiftSign = s.shiftSign;
        EVENT_LOG("rawthrills: ffb: gear %d", r->gear);
    }
    // the drivetrain's jolt: a swing there and back (90 ms) and a knock (120 ms)
    if (g_fx.shiftMs && now - g_fx.shiftMs < 120)
    {
        float t = (float)(now - g_fx.shiftMs);
        if (t < 90.0f)
            left += engine * 0.28f * (float)g_fx.shiftSign * sinf(t * 2.0f * 3.14159265f / 90.0f);
        offer_sine(out, engine * 0.30f * expf(-t / 50.0f), 25.0f);
    }

    // A boost (double gas, the start's): the car shaking as it surges, by its rise
    static int boosting;
    if (!boosting && r->boost > 0.0f)
        EVENT_LOG("rawthrills: ffb: boost (double gas or the start's)");
    boosting = r->boost > 0.0f;
    g_fx.boostSmooth += ((boosting ? 0.5f + clampf(r->boost, 0.0f, 0.5f) : 0.0f) - g_fx.boostSmooth) * fminf(dt / 0.08f, 1.0f);
    if (g_fx.boostSmooth > 0.01f)
        offer_sine(out, engine * 0.16f * g_fx.boostSmooth * grounded, 28.0f);
    // The nitro: a hard kick as it fires (200 ms), then a strong shake while it burns
    if (s.nitros != g_fx.nitros)
    {
        g_fx.nitros = s.nitros;
        g_fx.nitroMs = now;
        EVENT_LOG("rawthrills: ffb: nitro at %.0f km/h", s.speed * 3.6f);
    }
    g_fx.nitroSmooth += ((r->nitro ? 1.0f : 0.0f) - g_fx.nitroSmooth) * fminf(dt / 0.1f, 1.0f);
    if (g_fx.nitroSmooth > 0.01f)
        offer_sine(out, engine * 0.30f * g_fx.nitroSmooth * grounded, 20.0f);
    if (g_fx.nitroMs && now - g_fx.nitroMs < 200)
        offer_sine(out, engine * 0.55f * expf(-(float)(now - g_fx.nitroMs) / 90.0f), 40.0f);

    // The knocks (a car's, a wall's): the wheel shoved hard from the obstacle's side, in within 20 ms,
    // out over some 200 ms (a car's weight, not a thing's), and a low thud; a scrape along a wall
    if (s.hits != g_fx.hits)
    {
        g_fx.hits = s.hits;
        g_fx.hitMs = now;
        g_fx.hitStrength = s.hitStrength;
        g_fx.hitSide = s.hitSide;
        EVENT_LOG("rawthrills: ffb: knock %.2f from the %s (%.2f) at %.0f km/h", g_fx.hitStrength, g_fx.hitSide > 0 ? "left" : "right", g_fx.hitSide,
                  s.speed * 3.6f);
    }
    if (g_fx.hitMs && now - g_fx.hitMs < 600)
    {
        float t = (float)(now - g_fx.hitMs);
        // pushed to the right (side > 0): the obstacle on the left, the wheel knocked to the left
        left += impacts * (0.5f + 0.5f * g_fx.hitStrength) * g_fx.hitSide * (1.0f - expf(-t / 20.0f)) * expf(-t / 200.0f);
        offer_sine(out, impacts * 0.5f * g_fx.hitStrength * expf(-t / 140.0f), 50.0f);
    }
    // A light knock (something run over): a short thud from its side, 120 ms
    if (s.bumps != g_fx.bumps)
    {
        g_fx.bumps = s.bumps;
        g_fx.bumpMs = now;
        g_fx.bumpSide = s.bumpSide;
        EVENT_LOG("rawthrills: ffb: light knock from the %s at %.0f km/h", s.bumpSide > 0 ? "left" : "right", s.speed * 3.6f);
    }
    if (g_fx.bumpMs && now - g_fx.bumpMs < 150)
    {
        float t = (float)(now - g_fx.bumpMs);
        left += impacts * 0.30f * g_fx.bumpSide * expf(-t / 50.0f);
        offer_sine(out, impacts * 0.30f * expf(-t / 60.0f), 25.0f);
    }
    // A thing of the track hit (a hydrant, a lamp, a barrier): a thud from its side, out in some
    // 120 ms (a thing's weight, lighter than a car's), its clatter for 350 ms
    if (s.objectHits != g_fx.objectHits)
    {
        g_fx.objectHits = s.objectHits;
        g_fx.objectMs = now;
        g_fx.objectStrength = s.objectStrength;
        // nearly head on: the wheel knocked to either side, as a real one is
        g_fx.objectSide = fabsf(s.objectSide) >= 0.3f ? s.objectSide : noise_step() > 0.0f ? 0.3f : -0.3f;
        EVENT_LOG("rawthrills: ffb: a thing hit, %.2f, from the %s (%.2f) at %.0f km/h", g_fx.objectStrength,
                  fabsf(s.objectSide) < 0.3f ? "front" : s.objectSide > 0 ? "left" : "right", s.objectSide, s.speed * 3.6f);
    }
    if (g_fx.objectMs && now - g_fx.objectMs < 350)
    {
        float t = (float)(now - g_fx.objectMs);
        left += impacts * (0.25f + 0.45f * g_fx.objectStrength) * g_fx.objectSide * (1.0f - expf(-t / 15.0f)) * expf(-t / 120.0f);
        offer_sine(out, impacts * 0.45f * g_fx.objectStrength * expf(-t / 100.0f), 30.0f);
    }
    // Pushed from the side while touching (a car leaning on it, a wall): the wheel pushed towards
    // the obstacle (pushed to the right, the obstacle on the left: + to the left), followed in 50 ms
    g_fx.pushSmooth += (s.push - g_fx.pushSmooth) * fminf(dt / 0.05f, 1.0f);
    left += impacts * clampf(g_fx.pushSmooth / 25.0f, -0.7f, 0.7f);
    if (s.scrapeReadings >= 3 && s.speed > 3.0f)
        offer_sine(out, impacts * (0.04f + 0.06f * pace) * clampf(r->contact / 0.2f, 0.5f, 1.5f), 18.0f);
    // A landing: a thud (150 ms), the wheel's weight back
    if (s.landings != g_fx.landings)
    {
        g_fx.landings = s.landings;
        g_fx.landMs = now;
        g_fx.landStrength = s.landingStrength;
        EVENT_LOG("rawthrills: ffb: landing %.2f", g_fx.landStrength);
    }
    if (g_fx.landMs && now - g_fx.landMs < 300)
    {
        float t = (float)(now - g_fx.landMs);
        offer_sine(out, kerbs * 0.4f * g_fx.landStrength * expf(-t / 90.0f), 40.0f);
        out->damper += kerbs * 0.2f * g_fx.landStrength * expf(-t / 150.0f);
    }

    out->constant = clampf(left, -1.0f, 1.0f);
    out->spring = clampf(out->spring, 0.0f, 1.0f);
    out->springCentre = clampf(out->springCentre, -1.0f, 1.0f);
    out->damper = clampf(out->damper, 0.0f, 1.0f);
    out->sine = clampf(out->sine, 0.0f, 1.0f);
}

// ------------------------------------------------------------------------------
// The thread: the car read, the effects played with the game's own force
// ------------------------------------------------------------------------------

static volatile double g_gameForce;

int wl_rtffb_game_force(double force)
{
    g_gameForce = force;
    return g_car && g_on;
}

static float quantize(float v)
{
    return floorf(v * 1000.0f + 0.5f) / 1000.0f;
}

static DWORD WINAPI rtffb_thread(void *)
{
    int was = 0;
    double sent = 2;
    g_fx.gameScale = 1.0f;
    Out last;
    memset(&last, 0, sizeof last);
    for (;;)
    {
        int on = g_on != 0;
        int race = player_race(); // followed while off too: turned on in a race, it plays at once
        if (on != was)
        {
            wl_log("rawthrills: %s: physics force feedback %s", g_car->name, on ? "on" : "off");
            // its 10 ms ticks: Windows' timer at 1 ms while on (15.6 ms by default)
            if (on)
                timeBeginPeriod(1);
            else if (was)
                timeEndPeriod(1);
            if (!on)
            {
                // the game's own force alone again, the effects stopped
                wl_ffb_set(g_gameForce);
                wl_ffb_set_conditions(0, 0, 0, 0);
                wl_ffb_set_vibration(0, 0);
                memset(&last, 0, sizeof last);
                sent = 2;
            }
            was = on;
        }
        if (!on)
        {
            reset_state();
            Sleep(50);
            continue;
        }
        Reading r;
        DWORD now = GetTickCount();
        static DWORD stepMs;
        static unsigned frozen = ~0u; // the steps of a car whose physics stopped: not taken again until they move
        if (race && read_car(&r))
        {
            if (r.steps != frozen && (!g_car_state.valid || r.steps != g_car_state.last.steps))
            {
                take(&r);
                stepMs = now;
                frozen = ~0u;
            }
            else if (g_car_state.valid && now - stepMs > 200)
            {
                frozen = r.steps;
                reset_state(); // the physics stopped (a pause, the loading's last car): nothing played from it
            }
        }
        else
        {
            frozen = ~0u;
            reset_state();
        }
        Out o;
        effects(now, &o);
        double f = g_gameForce * gain(GAIN_GAME) * g_fx.gameScale + o.constant;
        f = f < -1 ? -1 : f > 1 ? 1 : f;
        f = quantize((float)f);
        if (f != sent)
        {
            wl_ffb_set(f);
            sent = f;
        }
        // Sent when changed enough to be felt: the wheel's effects updated at most 100 times a second
        // each, not for the engine's revs' every few
        if (fabsf(o.spring - last.spring) >= 0.005f || fabsf(o.springCentre - last.springCentre) >= 0.005f || fabsf(o.damper - last.damper) >= 0.005f ||
            ((o.spring == 0) != (last.spring == 0)) || ((o.damper == 0) != (last.damper == 0)) || ((o.springCentre == 0) != (last.springCentre == 0)))
        {
            wl_ffb_set_conditions(quantize(o.spring), quantize(o.springCentre), quantize(o.springSaturation), quantize(o.damper));
            last.spring = o.spring;
            last.springCentre = o.springCentre;
            last.damper = o.damper;
        }
        if (fabsf(o.sine - last.sine) >= 0.003f || ((o.sine == 0) != (last.sine == 0)) ||
            (o.sine > 0 && abs(o.periodMs - last.periodMs) * 10 > last.periodMs))
        {
            wl_ffb_set_vibration(quantize(o.sine), o.periodMs);
            last.sine = o.sine;
            last.periodMs = o.periodMs;
        }
        Sleep(10);
    }
}

int wl_rtffb_install(int game, unsigned char *exe, unsigned base)
{
    if (game < 0 || game >= (int)(sizeof g_fields / sizeof g_fields[0]))
        return 0;
    g_exe = exe;
    g_base = base;
    const CarFields *f = &g_fields[game];
    if (memcmp(va(f->check), f->checkBytes, f->checkLength))
    {
        wl_log("rawthrills: %s: unexpected code reading its player's car: no physics force feedback", f->name);
        return 0;
    }
    g_car = f;
    wl_game_option_hooks("FFB_PHYSICS", on_apply, NULL);
    for (int i = 0; i < 7; i++)
        wl_game_option_hooks(g_gainKeys[i], g_gainApply[i], NULL);
    CloseHandle(CreateThread(NULL, 0, rtffb_thread, NULL, 0, NULL));
    wl_log("rawthrills: %s: physics force feedback available (FFB_PHYSICS)", f->name);
    return 1;
}

void wl_rtffb_settings(void)
{
    if (!g_car)
        return;
    char v[16];
    wl_game_option("FFB_PHYSICS", v, sizeof v);
    on_apply(v);
    for (int i = 0; i < 7; i++)
    {
        wl_game_option(g_gainKeys[i], v, sizeof v);
        g_gainApply[i](v);
    }
}

#endif
