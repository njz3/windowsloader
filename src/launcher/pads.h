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

#include <windows.h>

// The picker's controllers, for its settings window's bindings (src/common/bindui.h): SDL started
// while the window is open, the controllers numbered as the game numbers them (controlsini.h), and
// controlsini.h's wl_controls_* on controls.ini. The game's own (the DLL's controls.cpp) are not
// there: a real IO4 board is not listed, as it is only found by the game.
void wl_pads_open(const wchar_t *ini, HWND window, int readOnly); // readOnly: nothing written, no capture
void wl_pads_update(void); // each frame: controllers plugged in or out, the capture
void wl_pads_close(void);
int wl_pads_written(void); // controls.ini written since the last call
// A key pressed in the picker's window (WM_KEYDOWN): the keyboard's capture, a press too short for
// the polling (a program's) caught too
void wl_pads_key_down(WPARAM vk, LPARAM lp);
