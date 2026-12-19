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

#include <stddef.h>

#include "controlsini.h"

// The player's controllers (keyboard, joysticks, gamepads, vJoy through SDL3) feeding the
// game's inputs (inputs.h), bound in controls.ini with linuxloader's syntax:
//   [Common] / [Driving]   ACTION = BINDING, BINDING + BINDING, ...
//   KEY_<name>             a key, read while the game's window has the focus
//   JOY<n>_BUTTON_<b>, JOY<n>_HAT<h>_<UP|DOWN|LEFT|RIGHT>, JOY<n>_AXIS_<a>[suffix]
//   GC<n>_BUTTON_<name>, GC<n>_AXIS_<name>[suffix]   (SDL gamepads: A, B, START, LEFTX, RIGHTTRIGGER...)
//   suffixes: _POSITIVE, _NEGATIVE (half an axis as a button), _POSITIVE_HALF, _NEGATIVE_HALF,
//             _INVERTED
//   [Config] <name>_DeadZone = 0..32767, Axis_Key_Ramp / Axis_Key_Return = ms (keys on an axis or a
//            pedal), FFB_Strength = percent, FFB_Invert = 0/1,
//            FFB_Device = AUTO or a force feedback device's name (--set ForceFeedback.FFB_DEVICE=)
//   [ControllerGUIDs] P<n>_GUID = SDL joystick GUID
// <n> is the player: P1_GUID's device is JOY0 / GC0, the other devices follow in order. A real Sega
// IO4 board on USB is one of them, SDL's virtual joystick "SEGA IO4 837-15257" (io4in.h).

// Reads controls.ini (written with the defaults when missing) and starts the thread that polls
// the controllers. Not called in agent mode: the agent alone drives the game.
void wl_controls_start(const wchar_t *iniPath);

// Reads controls.ini only, without the controllers: the agent mode, for the settings menu's pages
void wl_controls_load(const wchar_t *iniPath);
int wl_controls_has_file(void);

// The game ends (ExitProcess, TerminateProcess of itself: its own end, ExitGame, the menu's and the
// agent's quit): the wheel's effects stopped and the wheel closed, by the controls thread (waited
// for 300 ms at most from another thread); nothing opened again after
void wl_controls_ffb_stop(void);

// From the game window's procedure: a key pressed (WM_KEYDOWN, not a repeat), counted for ExitGame,
// whose keys are otherwise polled: a program's SendKeys sends the press and its release together,
// between two polls
void wl_controls_key_pressed(int vk);
// [Input] KEYBOARD_BACKGROUND: the keyboard read even while another program's window is in front
int wl_controls_keyboard_background(void);
void wl_controls_set_keyboard_background(int on); // applied and saved

// For the settings menu's page (linuxloader's: the devices, each binding the actions to its own inputs):
// controlsini.h's wl_controls_* (devices, rows, input state, capture), and
const char *wl_controls_player_name(int player);
void wl_controls_ffb_settings(double *strength, int *invert);
void wl_controls_set_ffb(double strength, int invert);                 // applied and saved
int wl_controls_ffb_device(char *out, size_t size);                    // FFB_Device, "" for AUTO; 0 when not connected
int wl_controls_ffb_devices(char (*names)[128], int max);              // the connected force feedback devices
void wl_controls_ffb_playing(char *out, size_t size);                  // the device the effects go to, "" for none
void wl_controls_set_ffb_device(const char *name);                     // "" or AUTO: player 1's; applied at once and saved
