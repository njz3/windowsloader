// windowsloader - runs Windows arcade games with emulated cabinet hardware
// Copyright (C) 2026 Benjamin Maurin - njz3
// License: GNU General Public License version 3 (GPL v3)
//
// windowsloader's own part of d3d8to9 (not crosire's): a Direct3D 8 game's picture drawn at another
// size than its own (render scale, d3d8to9_scale.cpp). The game keeps its own size everywhere: its
// back buffer, the render targets of that size and their depth buffers are made at the size chosen,
// its viewports, clears, copies and presented part follow, and what it draws already placed on the
// screen (pretransformed vertices, XYZRHW) is placed by a vertex shader of ours. What it asks back
// (a surface's size, its viewport) is its own.

#pragma once

#include "d3d8.hpp"

bool wl_rs_active();
bool wl_rs_wide(); // wide screen: the race wider than the game's shape
// The present parameters of the game's device: its back buffer at the size chosen
void wl_rs_present(D3DPRESENT_PARAMETERS &pp);
// A render target or depth buffer the game makes: at its back buffer's size, the size chosen
void wl_rs_create(UINT &width, UINT &height);
// A texture the game made a render target itself (d3d8to9 makes its default pool ones render targets too)
void wl_rs_game_target(IDirect3DTexture9 *texture);
// A surface's size as the game knows it (the size chosen: its own)
void wl_rs_desc(UINT &width, UINT &height);
// A surface of the size chosen (the game's back buffer, its targets of that size)
bool wl_rs_scaled(UINT width, UINT height);
// The render target drawn into now is at the size chosen
bool wl_rs_target(IDirect3DDevice9 *dev);
// A rectangle in the game's pixels to the target's (always: its whole width as wide as the target
// out of the race too, as the part of the back buffer presented)
void wl_rs_scale_rect(RECT &r, bool always = false);
void wl_rs_scale_d3drect(D3DRECT &r);
// The game's viewport: scaled when it is into a scaled target (its own kept for GetViewport)
void wl_rs_viewport(IDirect3DDevice9 *dev, D3DVIEWPORT9 &vp);
bool wl_rs_game_viewport(D3DVIEWPORT9 &vp);
// A new render target (or the device reset): the viewport its whole, as Direct3D sets it
void wl_rs_target_changed(IDirect3DDevice9 *dev);
void wl_rs_device_reset(); // after Reset (its projection the default again)
// Before each Present (wide screen's menus: their sides black; the next frame's race or menu)
void wl_rs_before_present(IDirect3DDevice9 *dev);
// The game's projection (wide screen: widened at the race's draws; GetTransform its own)
void wl_rs_projection(const D3DMATRIX &m);
bool wl_rs_game_projection(D3DMATRIX &m);
// A vertex shader made for the game: the constant its position's x is the product with (its
// projection's x row, widened at the race's draws as the fixed function's projection), -1 not found;
// looked up by the shader bound at each draw
void wl_rs_shader_position(IDirect3DVertexShader9 *shader, int positionX);
// Before / after a draw: its pretransformed vertices placed by our vertex shader when they go into
// a scaled target (returns the state to put back)
struct WlRsDraw
{
	DWORD fvf = 0;
	bool on = false;
	float saved[16];
	int positionX = -1; // the vertex shader's x row widened, saved[0..3] its value
};
// (its vertices: the first of the draw, count of them, to see where it lies; nullptr when unknown)
void wl_rs_draw_begin(IDirect3DDevice9 *dev, WlRsDraw &d, const void *vertices = nullptr, UINT stride = 0, UINT count = 0);
void wl_rs_draw_end(IDirect3DDevice9 *dev, WlRsDraw &d);
// The device's references our shaders hold (added to the game's own, d3d8to9_device.cpp's Release),
// and those released
ULONG wl_rs_device_refs(IDirect3DDevice9 *dev);
void wl_rs_device_gone(IDirect3DDevice9 *dev);
