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

// Sega's servoboard (the wheel's motor board of Lindbergh, RingEdge, RingWide, ALLS and Nu driving
// cabinets) on an emulated serial port. The same emulation for every Sega game with this board:
// Initial D 6, 7 and 8, K.O. Drive, Sonic (ringedge.cpp), SWDC and Initial D Zero (alls.cpp). Every
// effect is played, those the player's wheel can hold by itself (ffb.cpp) left to it. Two games are
// particular about the answers: K.O. Drive reads them four bytes at a time, Sonic & Sega All-Stars
// Racing stops on a status it does not expect.

#include <windows.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "ffb.h"
#include "game.h"
#include "log.h"
#include "outputs.h"
#include "servoboard.h"
#include "vdev.h"

#define BOARD_READY 0x00
#define BOARD_BUSY 0x44
#define BOARD_SET 0x11

static unsigned char g_frame[4];
static int g_used;
static volatile LONG g_status = BOARD_READY;
// One answer per frame received, the bytes waiting for ClearCommError: Sonic & Sega All-Stars
// Racing (+0x41a7b0) reads while there are some. A read with none still gets the status.
static unsigned char g_answers[256];
static int g_answerFirst, g_answerCount;
static CRITICAL_SECTION g_lock;
static int g_boundsTested;
static unsigned g_logged;

// The form of the answers, which the game chooses: Initial D's and Initial D Zero's test menus wait
// for the long one. The forms are those of real boards' captures (linuxloader's): there, a reset is
// answered in the form in use before it
#define REPLY_SHORT 0x1F
#define REPLY_SELECTED 0x1D
#define REPLY_PARAMETER 0x1E
static int g_reply = REPLY_SHORT;
static unsigned char g_params[16][2]; // read back by some games

// The board's parameters, at a real board's values when cold: a game may play them without setting them
static const unsigned short g_coldPages[16][4] = {
    {0x20, 0xC0, 0x80, 0x80}, {0x20, 0xB0, 0x80, 0x80}, {0x20, 0xA0, 0x80, 0x80}, {0x20, 0x90, 0x80, 0x80},
    {0x30, 0xAB, 0x80, 0x80}, {0x40, 0xA0, 0x80, 0x80}, {0x40, 0x90, 0x80, 0x80}, {0x60, 0x95, 0x80, 0x80},
    {0x10, 0xC0, 0x40, 0x80}, {0x10, 0xA0, 0x60, 0x80}, {0x10, 0xC0, 0xC0, 0x40}, {0x10, 0xA0, 0xA0, 0x60},
    {0x10, 0xC0, 0x40, 0x40}, {0x10, 0xA0, 0x60, 0x60}, {0x10, 0xC0, 0x40, 0xC0}, {0x10, 0xA0, 0x60, 0xA0},
};
static unsigned short g_pages[16][16]; // [page][index]
static int g_selIndex, g_selPage;
static int g_selected = 1;

static void cold_pages(void)
{
    for (int p = 0; p < 16; p++)
        for (int i = 0; i < 16; i++)
            g_pages[p][i] = i < 4 ? g_coldPages[p][i] : 0x80;
    g_selIndex = g_selPage = 0;
    g_selected = 1;
}
static int g_setUp;                   // the index found since the last reset
static ULONGLONG g_indexSince;        // the search for it under way: its start
#define INDEX_SEARCH_MS 4050          // 4.03 to 4.06 s on real boards (OutRun 2 SP, Harley, Hummer, R-Tuned, Race TV)

static int four_bytes(void)
{
    return g_reply != REPLY_SHORT;
}

static void long_answer(unsigned char *a)
{
    if (g_indexSince && GetTickCount64() - g_indexSince >= INDEX_SEARCH_MS)
    {
        g_indexSince = 0;
        g_setUp = 1;
    }
    if (g_reply < 0x10)
    {
        a[0] = (unsigned char)(0x80 | g_reply);
        a[1] = g_params[g_reply][0];
        a[2] = g_params[g_reply][1];
    }
    else if (g_reply == REPLY_SELECTED || g_reply == REPLY_PARAMETER)
    {
        unsigned short v = g_pages[g_selPage][g_selIndex];
        a[0] = (unsigned char)((g_setUp ? 0x80 : 0xA0) | g_reply);
        a[1] = (unsigned char)(g_reply == REPLY_SELECTED ? g_selIndex : (v >> 7) & 0x7F);
        a[2] = (unsigned char)(g_reply == REPLY_SELECTED ? g_selPage : v & 0x7F);
    }
    else
    {
        a[0] = (unsigned char)((g_setUp ? 0x80 : 0xA0) | g_reply);
        a[1] = g_reply == 0x14 ? 0x40 : 0x00;
        a[2] = g_reply == 0x14 ? 0x00 : g_indexSince ? 0x04 : g_setUp ? 0x00 : 0x01;
    }
    a[3] = (unsigned char)((a[0] ^ a[1] ^ a[2]) & 0x7F);
}

// The answer to a command, in the form in use: its bytes in a, their count
static int answer(unsigned char *a, unsigned char opcode)
{
    if (four_bytes())
    {
        long_answer(a);
        return 4;
    }
    a[0] = (unsigned char)(opcode == 0x81 || opcode == 0x82 ? BOARD_SET : g_status);
    return 1;
}

// The power-on test's free wheel: K.O. Drive (+0x4a50d0) wants to see the wheel go to each side
// in turn, Sonic (+0x41b280) to rest against each stop.
static int g_freeTest;
static volatile LONG g_freeRunning, g_freeSteering = 128;

void wl_servoboard_free_wheel_test(void)
{
    g_freeTest = 1;
}

int wl_servoboard_free_wheel(int *steering)
{
    if (!g_freeRunning)
        return 0;
    *steering = g_freeSteering;
    return 1;
}

// The effects. Their reading follows measures on a real board, and njz3's linuxloader
// (forceFeedback.c) for what was not measured: its servoboard is the work of windowsloader's author,
// taken over here under GPL v3. The spring, the damper and the vibration are held by the player's wheel
// itself, at its own rate, where a force made from the game's frames would come late. A thread plays
// what goes on between the game's frames.
#define SHORT_MODE_MS 240
#define COLD_LEVEL 0x40
#define SPRING_CENTRE_PER_COUNT (90.0 / 128 / 135) // of a 270-degree wheel's half travel

static CRITICAL_SECTION g_fxLock;
static int g_torque, g_sineFrequency, g_sineAmplitude;
static int g_gain = COLD_LEVEL, g_cap = COLD_LEVEL, g_enabled = 1, g_shortMode;
static int g_damperSpeed = 1, g_damperParam;
static int g_springOn = 1, g_springStiffness, g_springCentre;
static int g_page = -1, g_pageInvert; // -1: none playing
static ULONGLONG g_pageStart;
static ULONGLONG g_lastFrame;

// The game's options for its board (gameoptions.cpp, WL_SERVOBOARD_OPTIONS), read at the first frame,
// once the settings are known:
// - FFB_FULL: the board at its full strength whatever the game sets. The part of it that a game asks
//   moves a cabinet's strong motor; a shop's wheel or an older cabinet's board is too weak for it;
// - FFB_GAIN: this game's share of the force, in percent (the spring and the damper left to
//   [ForceFeedback]'s gains). 0 or AUTO, as linuxloader's: 100 %, the reduction the game asks made up
//   for on all the board plays, spring and damper included; with FFB_FULL there is nothing left to make
//   up for. Initial D Zero's menus centre the wheel themselves: above 100 % that loop swings the wheel
//   left and right, so 100 % for it as for the others.
// - FFB_VIBRATION: the vibration's own share, in percent, on top of FFB_GAIN;
// - FFB_VIBRATION_ORDER: how the vibration's two bytes are read, AUTO being the game's board.
// A game without them (their table has none): the strength as the game sets it, 100 %.
static int g_optionsRead, g_full, g_autoGain;
static double g_gameGain = 1, g_vibrationGain = 1;
static int g_rumble15069; // the vibration read as the 838-15069's: strength then period
static int g_15069;       // THE ARCADE's board (wl_servoboard_838_15069), whose rumble and damper are its own
static int g_strongest; // the strongest torque the game asked, logged as it grows (to set FFB_GAIN)

static void read_options(void) // under g_fxLock
{
    if (g_optionsRead)
        return;
    g_optionsRead = 1;
    g_full = wl_game_option_bool("FFB_FULL");
    char v[16];
    wl_game_option("FFB_GAIN", v, sizeof v);
    int gain = v[0] ? atoi(v) : 100;
    g_autoGain = gain <= 0; // AUTO reads as 0
    g_gameGain = g_autoGain ? 1 : (gain > 400 ? 400 : gain) / 100.0;
    wl_log("servoboard: %s, the game's gain %.0f%%%s (its options FFB_FULL, FFB_GAIN)",
           g_full ? "full strength" : "the strength as the game sets it", g_gameGain * 100,
           g_autoGain ? " (automatic: the game's reduction made up for)" : "");
    if (g_15069) // THE ARCADE: FFB_RUMBLE, its board known
        return;
    wl_game_option("FFB_VIBRATION", v, sizeof v);
    int vibration = v[0] ? atoi(v) : 100;
    g_vibrationGain = (vibration < 0 ? 0 : vibration > 400 ? 400 : vibration) / 100.0;
    wl_game_option("FFB_VIBRATION_ORDER", v, sizeof v);
    int forced = !_stricmp(v, "PERIOD") || !_stricmp(v, "FREQUENCY");
    if (forced)
        g_rumble15069 = !_stricmp(v, "PERIOD");
    wl_log("servoboard: vibration %.0f%%, read as %s%s (its options FFB_VIBRATION, FFB_VIBRATION_ORDER)", g_vibrationGain * 100,
           g_rumble15069 ? "strength then period" : "frequency then strength", forced ? "" : ", the game's board");
}

// A fraction of the board's strength
static double board_out(double level)
{
    int gain = g_full ? 127 : g_gain, cap = g_full ? 127 : g_cap;
    double x = level * gain / 127.0;
    x = x > cap ? cap : x < -cap ? -cap : x;
    if (g_autoGain && gain > 0)
        x = x * 127.0 / gain;
    return x / 127.0;
}

static double vibration_out(double level)
{
    double x = board_out(level) * g_gameGain * g_vibrationGain;
    return x > 1 ? 1 : x;
}

// A torque asked, for the log: what FFB_GAIN is set from
static void note_torque(int t)
{
    int a = t < 0 ? -t : t;
    if (a >= g_strongest + 4)
    {
        g_strongest = a;
        wl_log("servoboard: strongest torque so far %d of 127 (%.0f%% of the wheel with FFB_GAIN %.0f%%, before [ForceFeedback] and FFB_Strength)", a,
               board_out(a) * g_gameGain * 100, g_gameGain * 100);
    }
}

static int page_torque(void)
{
    if (g_page < 0)
        return 0;
    int step = g_pages[g_page][0];
    step = step == 0 ? 16 : step > 1000 ? 1000 : step;
    int index = 1 + (int)((GetTickCount64() - g_pageStart) / (ULONGLONG)step);
    if (index > 15)
    {
        g_page = -1;
        return 0;
    }
    int t = (int)g_pages[g_page][index] - 0x80;
    return g_pageInvert ? -t : t;
}

static int (*g_outputTaken)(const WlServoboardOutput *); // a game's module playing it itself

static double g_gain15069[4] = {1, 1, 1, 1}; // constant, rumble, damper, spring
static int g_rumbleStrength, g_rumblePeriod, g_damperLevel;

void wl_servoboard_rumble_15069(void)
{
    g_rumble15069 = 1;
}

static int rumble_period(void)
{
    return 10 + g_rumblePeriod * 4;
}

void wl_servoboard_838_15069(double constant, double rumble, double damper, double spring)
{
    g_15069 = 1;
    g_gain15069[0] = constant;
    g_gain15069[1] = rumble;
    g_gain15069[2] = damper;
    g_gain15069[3] = spring;
    wl_log("servoboard: 838-15069 (THE ARCADE): gains constant %.0f%%, rumble %.0f%%, damper %.0f%%, centring %.0f%%",
           constant * 100, rumble * 100, damper * 100, spring * 100);
}

// A pull to the centre too, as a cabinet's wheel has: smoothed (effects_thread), or it would beat on a
// turned wheel
static double g_centring;
static void play_15069(void) // under g_fxLock
{
    int on = g_enabled != 0;
    static ULONGLONG centringAt;
    ULONGLONG now = GetTickCount64();
    double passed = (double)(now - centringAt) / 500.0;
    centringAt = now;
    g_centring += (g_damperLevel - g_centring) * (passed < 0.05 ? passed : 0.05); // not all at once after a rest
    if (fabs(g_damperLevel - g_centring) < 0.05)
        g_centring = g_damperLevel;
    double rumble = on ? g_rumbleStrength / 127.0 * g_gain15069[1] : 0;
    double damper = on ? g_damperLevel / 40.0 * g_gain15069[2] : 0;
    double spring = on ? g_centring / 40.0 * g_gain15069[3] : 0;
    spring = spring > 1 ? 1 : spring;
    rumble = rumble > 1 ? 1 : rumble;
    if (on)
        note_torque(g_torque);
    WlServoboardOutput o = {on ? g_torque / 127.0 * g_gain15069[0] : 0, spring, 0, spring, damper > 1 ? 1 : damper, rumble, rumble_period()};
    if (g_outputTaken && g_outputTaken(&o))
        return;
    wl_ffb_set_parts(o.torque, 0, 0, 0);
    wl_ffb_set_conditions(o.spring, o.springCentre, o.springSaturation, o.damper);
    wl_ffb_set_vibration(o.sine, o.periodMs);
}

static void play(void) // under g_fxLock
{
    if (g_15069)
    {
        play_15069();
        return;
    }
    double torque = 0, sine = 0, spring = 0, saturation = 0, damper = 0;
    int periodMs = 0;
    if (g_enabled)
    {
        int t = g_torque + page_torque();
        t = t > 127 ? 127 : t < -127 ? -127 : t;
        note_torque(t);
        if (!(g_shortMode && GetTickCount64() - g_lastFrame > SHORT_MODE_MS))
            torque = board_out(t) * g_gameGain;
        if (g_rumble15069)
        {
            sine = vibration_out(g_rumbleStrength);
            periodMs = sine ? rumble_period() : 0;
        }
        else if (g_sineFrequency && g_sineAmplitude)
        {
            sine = vibration_out(g_sineAmplitude);
            periodMs = sine ? 2000 / g_sineFrequency : 0;
        }
        if (g_springOn && g_springStiffness)
        {
            spring = board_out(g_springStiffness);
            saturation = board_out(127);
        }
        damper = board_out(g_damperParam * (g_damperSpeed > 0x10 ? 16.0 / g_damperSpeed : 1.0));
    }
    WlServoboardOutput o = {torque, spring, g_springCentre * SPRING_CENTRE_PER_COUNT, saturation, damper, sine, periodMs};
    if (g_outputTaken && g_outputTaken(&o))
        return;
    wl_ffb_set_parts(o.torque, 0, 0, 0);
    wl_ffb_set_conditions(o.spring, o.springCentre, o.springSaturation, o.damper);
    wl_ffb_set_vibration(o.sine, o.periodMs);
}

void wl_servoboard_play_again(void)
{
    EnterCriticalSection(&g_fxLock);
    play();
    LeaveCriticalSection(&g_fxLock);
}

void wl_servoboard_output(int (*taken)(const WlServoboardOutput *output))
{
    EnterCriticalSection(&g_fxLock);
    g_outputTaken = taken;
    play();
    LeaveCriticalSection(&g_fxLock);
}

static DWORD WINAPI effects_thread(LPVOID unused)
{
    for (;;)
    {
        Sleep(4);
        EnterCriticalSection(&g_fxLock);
        if (g_15069 ? g_centring != g_damperLevel : g_shortMode || g_page >= 0)
            play();
        LeaveCriticalSection(&g_fxLock);
    }
}

static void effects(const unsigned char *f, int value)
{
    EnterCriticalSection(&g_fxLock);
    read_options();
    g_lastFrame = GetTickCount64();
    int v1 = f[1] & 0x7F, v2 = f[2] & 0x7F;
    switch (f[0])
    {
    case 0x80:
        g_shortMode = v1 == 0x01;
        g_enabled = v2 != 0;
        break;
    case 0x81:
        g_cap = v1;
        break;
    case 0x83:
        g_gain = v1;
        break;
    case 0x84:
        g_torque = value;
        break;
    case 0x85:
        g_sineFrequency = v1;
        g_sineAmplitude = v2;
        g_rumbleStrength = v1; // 838-15069
        g_rumblePeriod = v2;
        break;
    case 0x86:
        g_damperSpeed = v1 ? v1 : 1;
        g_damperParam = v2;
        g_damperLevel = v2; // 838-15069
        break;
    case 0x87:
        g_springCentre = value;
        break;
    case 0x88:
        g_springOn = v1 == 0;
        break;
    case 0x8B:
        g_springStiffness = v1;
        break;
    case 0x9D:
        g_selected = v1 < 16 && v2 < 16;
        if (g_selected)
        {
            g_selIndex = v1;
            g_selPage = v2;
        }
        break;
    case 0x9E:
        if (g_selected)
            g_pages[g_selPage][g_selIndex] = (unsigned short)(v1 << 7 | v2);
        break;
    case 0xFB:
        g_page = v2 & 0x0F;
        g_pageInvert = (v2 & 0x10) != 0;
        g_pageStart = GetTickCount64();
        break;
    case 0xFF:
        g_torque = g_sineFrequency = g_sineAmplitude = g_shortMode = 0;
        g_rumbleStrength = g_rumblePeriod = g_damperLevel = 0;
        g_gain = g_cap = COLD_LEVEL;
        g_enabled = 1;
        g_damperSpeed = 1;
        g_damperParam = 0;
        g_springOn = 1;
        g_springStiffness = g_springCentre = 0;
        g_page = -1;
        cold_pages();
        break;
    default:
        break;
    }
    play();
    LeaveCriticalSection(&g_fxLock);
}

static void frame(const unsigned char *f)
{
    int value = ((f[1] & 0x7F) << 7 | (f[2] & 0x7F)) - 0x80;
    if (g_freeTest && (f[0] == 0xFF || f[0] == 0x83) && g_freeRunning != (f[0] == 0xFF))
    {
        g_freeRunning = f[0] == 0xFF;
        g_freeSteering = 128;
        wl_log("servoboard: power-on test %s, the wheel %s", g_freeRunning ? "started" : "done", g_freeRunning ? "left free" : "back to the player");
    }
    // Each command logged when its values change: the status is asked all the time
    static unsigned short last[256];
    unsigned short values = (unsigned short)(f[1] << 8 | f[2] | 0x8000);
    if (f[0] != 0xFD && last[f[0]] != values && g_logged++ < 1000)
        wl_log("servoboard: %02x %02x %02x %02x", f[0], f[1], f[2], f[3]);
    last[f[0]] = values;
    if (f[0] >= 0x80 && f[0] <= 0x8F)
    {
        g_params[f[0] & 0x0F][0] = f[1] & 0x7F;
        g_params[f[0] & 0x0F][1] = f[2] & 0x7F;
    }
    effects(f, value);
    switch (f[0])
    {
    case 0x84:
        if (g_freeRunning && value)
            g_freeSteering = value > 0 ? 0x20 : 0xE0;
        break;
    case 0xFF:
        g_reply = REPLY_SHORT;
        g_setUp = 0;
        g_indexSince = 0;
        memset(g_params, 0, sizeof g_params);
        break;
    case 0xFA:
        if (f[2] <= 0x10 || f[2] == 0x14 || f[2] == REPLY_SELECTED || f[2] == REPLY_PARAMETER || f[2] == REPLY_SHORT)
            g_reply = f[2];
        break;
    case 0xFC:
        g_indexSince = GetTickCount64();
        g_setUp = 0;
        g_status = g_boundsTested++ ? BOARD_READY : BOARD_BUSY;
        return;
    default:
        break;
    }
    g_status = BOARD_READY;
}

static BOOL board_write(const void *buffer, DWORD size, DWORD *written, LONGLONG offset)
{
    const unsigned char *b = (const unsigned char *)buffer;
    wl_outputs_drive(b, size); // as they come, for BackForceFeeder ([Outputs] OUTPUTS_NETWORK)
    // The board's state changed under g_lock, as board_read reads it (g_fxLock taken inside it)
    EnterCriticalSection(&g_lock);
    for (DWORD i = 0; i < size; i++)
    {
        g_frame[g_used++] = b[i];
        if (g_used == 4)
        {
            unsigned char a[4];
            int reset = g_frame[0] == 0xFF, n = 0;
            if (reset)
                n = answer(a, g_frame[0]); // in the form in use before the reset
            frame(g_frame);
            if (!reset)
                n = answer(a, g_frame[0]);
            // The reset's answer alone, those of before gone (a test reopening the port); a long
            // answer too, which a short one before it would put off
            if (reset || (g_frame[0] == 0xFA && four_bytes()))
                g_answerCount = 0;
            for (int k = 0; k < n && g_answerCount < (int)sizeof g_answers; k++)
                g_answers[(g_answerFirst + g_answerCount++) % sizeof g_answers] = a[k];
            g_used = 0;
        }
    }
    LeaveCriticalSection(&g_lock);
    *written = size;
    return TRUE;
}

static BOOL board_read(void *buffer, DWORD size, DWORD *read, LONGLONG offset)
{
    if (!size)
    {
        *read = 0;
        return TRUE;
    }
    // A read with no answer waiting still gets the status
    unsigned char *b = (unsigned char *)buffer;
    EnterCriticalSection(&g_lock);
    DWORD n = 0;
    while (n < size && g_answerCount)
    {
        b[n++] = g_answers[g_answerFirst];
        g_answerFirst = (g_answerFirst + 1) % sizeof g_answers;
        g_answerCount--;
    }
    if (!n)
    {
        unsigned char a[4];
        int k = 1;
        if (four_bytes())
        {
            long_answer(a);
            k = 4;
        }
        else
            a[0] = (unsigned char)g_status;
        for (int i = 0; i < k && n < size; i++)
            b[n++] = a[i];
    }
    LeaveCriticalSection(&g_lock);
    *read = n;
    return TRUE;
}

static DWORD board_waiting(void)
{
    return (DWORD)g_answerCount;
}

static DWORD board_modem(void)
{
    return MS_CTS_ON | MS_DSR_ON;
}

static WlVirtualDevice g_port = {NULL, NULL, board_read, board_write, board_modem, board_waiting};

void wl_servoboard_register(const char *port)
{
    InitializeCriticalSection(&g_lock);
    InitializeCriticalSection(&g_fxLock);
    cold_pages();
    CloseHandle(CreateThread(NULL, 0, effects_thread, NULL, 0, NULL));
    g_port.name = port;
    wl_vdev_register(&g_port);
    wl_outputs_declare_drive(); // for the menu's "Sorties réseau" page
    wl_log("emulated servoboard on %s", port);
}
