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

#pragma once

// Sega's servoboard (the wheel's motor, on a serial port) on the emulated serial port named port
// ("COM1"). The other motor boards (drive boards: Sega Rally 3's I/O port, the parallel port of
// Daytona, Ford Racing, GRID and DiRT) are played by their games' modules.
void wl_servoboard_register(const char *port);

// What the board plays (ffb.h's values), given to a game's module at each change: it answers 1 to play
// it itself with effects of its own (initiald8ffb.cpp), 0 to have it played as before.
// wl_servoboard_play_again: played (or given) once more as the game last asked
struct WlServoboardOutput
{
    double torque;
    double spring, springCentre, springSaturation;
    double damper;
    double sine;
    int periodMs;
};
void wl_servoboard_output(int (*taken)(const WlServoboardOutput *output));
void wl_servoboard_play_again(void);

// The ALLS motor board 838-15069 as THE ARCADE drives it (from segatools' board/ffb.c, public domain),
// each effect under its gain (0 to 2: 1 as the game asks); spring: the damper's share given as a pull to
// the centre too, as a cabinet's wheel has. Called before the game opens the port
void wl_servoboard_838_15069(double constant, double rumble, double damper, double spring);

// Initial D Zero, whose board is that one too (segatools' idzhook): its vibration (85) read as strength
// then period, where the older boards have frequency then strength. Its torque and its damper stay the
// servoboard's: its damper goes up to 127, THE ARCADE's to 40. Called before the game opens the port
void wl_servoboard_rumble_15069(void);

// K.O. Drive's and Sonic's power-on tests turn the wheel each way with the motor and stop on an
// error (K.O. Drive 1001; Sonic looks for the board on the next port) unless the wheel went. Once
// asked for, from the board's reset to the gain set at the test's end, the wheel is the one the
// test expects: free, turned by the torque. wl_servoboard_free_wheel then returns 1 with its
// steering (0-255, 0 the left).
void wl_servoboard_free_wheel_test(void);
int wl_servoboard_free_wheel(int *steering);
