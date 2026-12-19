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

// The Fast and the Furious, its Drift and SuperCars (rawthrills.cpp): the physics force feedback
// ([Game.<short name>] FFB_PHYSICS and its FFB_PHYSICS_* strengths), effects worked out from the
// player's car on top of the game's own force, as linuxloader's Cruis'n Blast's (cruisnBlastFfb.c)

enum
{
    RTFFB_FNF,
    RTFFB_DRIFT,
    RTFFB_SUPERCARS
};

// The game's code reading its player's car checked, its options' hooks set, its thread started
// (exe: where the program is loaded, base: the address it was built for); 0 when the code is not
// the one known: no physics force feedback
int wl_rtffb_install(int game, unsigned char *exe, unsigned base);
// Its options read (the game's settings taken)
void wl_rtffb_settings(void);

// The game's own force (-1..1, > 0 pushing left): 1 when the physics force feedback is on and
// plays it with its effects, 0 to play it as before
int wl_rtffb_game_force(double force);
