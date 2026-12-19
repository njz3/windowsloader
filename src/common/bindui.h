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

// The settings' bindings of controls.ini by pressing an input, linuxloader's controls page (its
// guiControls.cpp): a device's page whose rows bind the actions to that device's inputs. Drawn by the
// game's Tab menu (src/hook/menu.cpp, the controls read by the DLL's controls.cpp) and by the
// picker's settings window (src/launcher/picker.cpp, read by its pads.cpp), both through
// controlsini.h's wl_controls_*.

#pragma once

#include <stddef.h>

#include "controlsini.h"

namespace wlbind
{
// What only the program drawing the page knows
struct Host
{
    // The game's input bound to a controls.ini key, its name in *name (1), none (0, the row not
    // listed), -1 without the game's table (every player 1 row listed); NULL as -1
    int (*input_for_key)(const char *key, const char **name);
    int (*buttons_from_one)(void); // [Input] BUTTONS_FROM_ONE; NULL as true
};
extern Host g_host;

// The device whose page is open (requestOpen: mapping_page opens it, requestClose closes it)
struct Mapping
{
    int requestOpen, requestClose;
    WlControlDevice device;
};
extern Mapping g_mapping;

extern int g_captureKeys;     // an input being captured: the keys are the capture's, not ImGui's (Escape cancels)
extern int g_buttonsFromOne;  // a joystick's buttons shown from 1, as Windows and vJoy number them
extern int g_rowsRead;        // 0: read_rows again at the next frame
extern WlControlRow g_configRows[32];
extern int g_configCount;

void read_rows(void); // [Common], [Driving] and [Config] of controls.ini
void cancel_capture(void);
void mapping_page(void); // each frame while the page may be open
int devices_table(WlControlDevice *devices, int max); // the devices and their "Lier"; their count

const char *generic_name(const char *key, int *player); // P1_Steer: Steer, player 1
const char *action_label(const char *name);              // an action's translated label, else its name
const char *game_label(const char *name);                // a game's own word for an input, NULL for none
void action_stem(const char *key, char *base, size_t size, int *kind); // Steer_Left: Steer, 1
const char *row_label(const char *key);
void header(const char *label); // a title bar across the page
} // namespace wlbind
