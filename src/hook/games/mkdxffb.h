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

// Mario Kart Arcade GP DX 1.18's physics force feedback ([Game.mkdx] FFB_PHYSICS and its
// FFB_PHYSICS_* strengths), 32 bits only: a little read from the player's kart, on top of the game's
// own force
#ifndef _WIN64
void mkdx_ffb_install(void);
int mkdx_ffb_on(void); // FFB_PHYSICS
// At each of the game's motor commands: the force to add to its own, 0 when off. The wheel's place
// -1..1, the command's stiffness and vibration
double mkdx_ffb_add(double wheel, int stiffness, int vibration);
#else
static inline int mkdx_ffb_on(void)
{
    return 0;
}
static inline double mkdx_ffb_add(double, int, int)
{
    return 0;
}
#endif
