// windowsloader - runs Windows arcade games with emulated cabinet hardware
// Copyright (C) 2026 Benjamin Maurin - njz3
// License: GNU General Public License version 3 (GPL v3)
//
// This program is free software: you can redistribute it and/or modify it under the terms of
// the GNU General Public License version 3 as published by the Free Software Foundation.
// It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even
// the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the LICENSE
// file for the full text. The author reserves the right to change the license of this code.

// A Direct3D 8 game's picture drawn at another size than its own (d3d8to9_scale.hpp), as
// linuxloader's render scale for its OpenGL games: the game keeps its size, its frames of that size
// are made at the size chosen. Asked by the game's module (wl_d3d8_render_scale) once the settings
// are read, before the game makes its device.

#include "d3dx9.hpp"
#include "d3d8to9.hpp"
#include "d3d8to9_scale.hpp"
#include <stdio.h>
#include <math.h>

void wl_log(const char *fmt, ...); // windowsloader's log (src/hook/log.h)

static UINT g_gameW, g_gameH; // the game's own back buffer
static UINT g_w, g_h;         // and the size it is made at
static D3DVIEWPORT9 g_gameVp; // the game's last viewport, as it set it
static bool g_gameVpSet;

// Wide screen (wl_d3d8_render_scale's race): the size wanted wider than the game's shape. Its
// picture at its own shape in the middle (s = g_h / g_gameH, g_ox from the left edge), black bars on
// its sides, but in its race the 3D view as wide as the target (Hor+: its projection's x narrowed),
// its full width 2D widened and its HUD's sides moved out to the target's edges (as linuxloader's
// OutRun 2's, patchResolution.c)
static int (*g_race)(void);
static float g_s, g_ox;
static bool g_inRace;   // this frame's (asked at each Present)
static bool g_frame3D;  // the frame drew a 3D view through the game's whole picture (g_race's 2)
static bool g_covered;  // then a picture over it, as wide as the game's and opaque (its results' screens)
static D3DMATRIX g_proj; // the game's projection, as it set it
static bool g_projSet, g_projWide;
#include <unordered_map>
static std::unordered_map<IDirect3DVertexShader9 *, int> g_positionX; // each shader's x row (wl_rs_shader_position)

void wl_d3d8_render_scale(int gameW, int gameH, int width, int height, int (*race)(void))
{
	if (gameW <= 0 || gameH <= 0 || width <= 0 || height <= 0)
		return;
	UINT w = (UINT)width, h = (UINT)height;
	// within 1 % of its shape, the size asked (1360x768 is 16:9 within 0.4 %, its cabinets' 1920x1080)
	const double shape = (double)width / height / ((double)gameW / gameH);
	const bool wide = race && shape > 1.01;
	if (shape > 1.01 && !wide)
		w = (UINT)((double)h * gameW / gameH + 0.5);
	else if (shape < 0.99)
		h = (UINT)((double)w * gameH / gameW + 0.5);
	if (w == (UINT)gameW && h == (UINT)gameH)
		return;
	g_gameW = (UINT)gameW, g_gameH = (UINT)gameH, g_w = w, g_h = h;
	if (wide)
	{
		g_race = race;
		g_s = (float)h / gameH;
		g_ox = floorf(((float)w - gameW * g_s) / 2.0f + 0.5f); // whole pixels, as the viewports and the bars
		wl_log("d3d8to9: render scale: the game's %dx%d drawn at %ux%u, wide screen: its menus at its own shape in the middle "
		       "(%.0f pixels on each side), its race %.3f:1 with its HUD at the edges", gameW, gameH, w, h, g_ox, (double)w / h);
	}
	else if (w != (UINT)width || h != (UINT)height)
		wl_log("d3d8to9: render scale: %dx%d asked, %ux%u at the game's own shape (%dx%d)", width, height, w, h, gameW, gameH);
	else
		wl_log("d3d8to9: render scale: the game's %dx%d drawn at %ux%u", gameW, gameH, w, h);
}

bool wl_rs_active()
{
	return g_w != 0;
}

bool wl_rs_wide()
{
	return g_race != nullptr;
}

void wl_rs_present(D3DPRESENT_PARAMETERS &pp)
{
	if (!g_w)
		return;
	// A window's back buffer of size 0 is the window's: the game's own size (its picture's)
	UINT bw = pp.BackBufferWidth ? pp.BackBufferWidth : g_gameW, bh = pp.BackBufferHeight ? pp.BackBufferHeight : g_gameH;
	if (bw == g_gameW && bh == g_gameH)
	{
		pp.BackBufferWidth = g_w;
		pp.BackBufferHeight = g_h;
	}
	else
		wl_log("d3d8to9: render scale: a back buffer of %ux%u (not the game's %ux%u): left at its size", bw, bh, g_gameW, g_gameH);
}

void wl_rs_create(UINT &width, UINT &height)
{
	if (g_w && width == g_gameW && height == g_gameH)
		width = g_w, height = g_h;
}

void wl_rs_desc(UINT &width, UINT &height)
{
	if (g_w && width == g_w && height == g_h)
		width = g_gameW, height = g_gameH;
}

bool wl_rs_scaled(UINT width, UINT height)
{
	return g_w && width == g_w && height == g_h;
}

bool wl_rs_target(IDirect3DDevice9 *dev)
{
	if (!g_w)
		return false;
	IDirect3DSurface9 *rt = nullptr;
	if (FAILED(dev->GetRenderTarget(0, &rt)) || !rt)
		return false;
	D3DSURFACE_DESC d;
	bool scaled = SUCCEEDED(rt->GetDesc(&d)) && d.Width == g_w && d.Height == g_h;
	rt->Release();
	return scaled;
}

// A rectangle's edges, from the game's pixels to the target's: in wide screen at its shape in the
// middle, but as wide as the target when it is the game's whole width (full is then the race's or
// always, as the part of the back buffer presented)
static LONG sx(LONG x)
{
	if (g_race)
		return (LONG)floor(g_ox + x * g_s + 0.5);
	return (LONG)floor((double)x * g_w / g_gameW + 0.5);
}

static LONG sy(LONG y)
{
	return (LONG)floor((double)y * g_h / g_gameH + 0.5);
}

static void scale_x(LONG &left, LONG &right, bool full)
{
	if (g_race && full && left <= 0 && right >= (LONG)g_gameW)
		left = 0, right = (LONG)g_w;
	else
		left = sx(left), right = sx(right);
}

void wl_rs_scale_rect(RECT &r, bool always)
{
	scale_x(r.left, r.right, always || g_inRace);
	r.top = sy(r.top), r.bottom = sy(r.bottom);
}

void wl_rs_scale_d3drect(D3DRECT &r)
{
	scale_x(r.x1, r.x2, g_inRace);
	r.y1 = sy(r.y1), r.y2 = sy(r.y2);
}

static void map_viewport(D3DVIEWPORT9 &vp)
{
	LONG x0 = (LONG)vp.X, x1 = (LONG)(vp.X + vp.Width), y0 = sy((LONG)vp.Y), y1 = sy((LONG)(vp.Y + vp.Height));
	scale_x(x0, x1, g_inRace);
	vp.X = (DWORD)x0, vp.Y = (DWORD)y0, vp.Width = (DWORD)(x1 - x0), vp.Height = (DWORD)(y1 - y0);
}

void wl_rs_viewport(IDirect3DDevice9 *dev, D3DVIEWPORT9 &vp)
{
	if (!g_w)
		return;
	g_gameVp = vp;
	g_gameVpSet = true;
	if (wl_rs_target(dev))
		map_viewport(vp);
}

void wl_rs_device_reset()
{
	g_projSet = false, g_projWide = false; // its transforms the defaults again
}

void wl_rs_target_changed(IDirect3DDevice9 *dev)
{
	if (!g_w)
		return;
	IDirect3DSurface9 *rt = nullptr;
	D3DSURFACE_DESC d;
	if (FAILED(dev->GetRenderTarget(0, &rt)) || !rt)
		return;
	if (SUCCEEDED(rt->GetDesc(&d)))
	{
		const bool scaled = wl_rs_scaled(d.Width, d.Height);
		wl_rs_desc(d.Width, d.Height);
		g_gameVp = {0, 0, d.Width, d.Height, 0.0f, 1.0f};
		g_gameVpSet = true;
		// Direct3D's viewport, the whole target: in wide screen's menus its middle
		if (scaled && g_race)
		{
			D3DVIEWPORT9 vp = g_gameVp;
			map_viewport(vp);
			dev->SetViewport(&vp);
		}
	}
	rt->Release();
}

bool wl_rs_game_viewport(D3DVIEWPORT9 &vp)
{
	if (!g_w || !g_gameVpSet)
		return false;
	vp = g_gameVp;
	return true;
}

// Before each Present: in wide screen's menus the sides black (what the game cleared there), then
// the next frame's race or menu
void wl_rs_before_present(IDirect3DDevice9 *dev)
{
	if (!g_race)
		return;
	if (!g_inRace)
	{
		IDirect3DSurface9 *bb = nullptr;
		if (SUCCEEDED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb)
		{
			const LONG ox = sx(0), right = sx((LONG)g_gameW);
			const RECT left = {0, 0, ox, (LONG)g_h}, rightBar = {right, 0, (LONG)g_w, (LONG)g_h};
			if (ox > 0)
				dev->ColorFill(bb, &left, D3DCOLOR_XRGB(0, 0, 0));
			if (right < (LONG)g_w)
				dev->ColorFill(bb, &rightBar, D3DCOLOR_XRGB(0, 0, 0));
			bb->Release();
		}
	}
	// 2: its start and its finish, wide while a 3D view is drawn (its loading screens kept at its shape)
	const int r = g_race();
	const bool race = r == 1 || (r == 2 && g_frame3D && !g_covered);
	g_frame3D = g_covered = false;
	if (race != g_inRace)
	{
		wl_log("d3d8to9: render scale: %s", race ? "the race: wide" : "out of the race: at the game's shape in the middle");
		g_inRace = race;
		// the game's viewport again, for the frames that do not set theirs
		if (g_gameVpSet && wl_rs_target(dev))
		{
			D3DVIEWPORT9 vp = g_gameVp;
			map_viewport(vp);
			dev->SetViewport(&vp);
		}
	}
}

// The game's projection: kept as it set it; the race's 3D view widened at its draws (wl_rs_draw_begin)
void wl_rs_projection(const D3DMATRIX &m)
{
	g_proj = m;
	g_projSet = true;
	g_projWide = false;
}

bool wl_rs_game_projection(D3DMATRIX &m)
{
	if (!g_race || !g_projSet)
		return false;
	m = g_proj;
	return true;
}

// ------------------------------------------------------------------------------
// A draw textured with a render target's picture (not a HUD's: a picture of the scene the game made),
// its stage 0; told by a mark on the textures the game made render targets
static const GUID g_gameTargetMark = {0x6c1f7a52, 0x3b0e, 0x4d8a, {0x9e, 0x41, 0x2a, 0x77, 0xd0, 0x15, 0xc3, 0x88}};

void wl_rs_game_target(IDirect3DTexture9 *texture)
{
	const DWORD one = 1;
	texture->SetPrivateData(g_gameTargetMark, &one, sizeof one, 0);
}

static bool scene_texture(IDirect3DDevice9 *dev)
{
	DWORD op = D3DTOP_DISABLE;
	if (FAILED(dev->GetTextureStageState(0, D3DTSS_COLOROP, &op)) || op == D3DTOP_DISABLE)
		return false; // the texture left bound, not drawn with
	IDirect3DBaseTexture9 *base = nullptr;
	if (FAILED(dev->GetTexture(0, &base)) || !base)
		return false;
	bool rt = false;
	IDirect3DTexture9 *t = nullptr;
	if (SUCCEEDED(base->QueryInterface(IID_IDirect3DTexture9, (void **)&t)))
	{
		DWORD mark = 0, size = sizeof mark;
		rt = SUCCEEDED(t->GetPrivateData(g_gameTargetMark, &mark, &size)) && mark == 1;
		t->Release();
	}
	base->Release();
	return rt;
}

// The pretransformed vertices (XYZRHW): what the game placed in its own pixels placed in the
// target's by a vertex shader, whether they come from memory or from a vertex buffer. Its constants
// c0 to c3 (saved and put back around the draw): c0 x and y to the viewport's -1..1, c1 z, c2 white
// and c3 black (a colour the vertices do not have)
// ------------------------------------------------------------------------------

struct Program
{
	IDirect3DDevice9 *dev;
	DWORD fvf;
	IDirect3DVertexDeclaration9 *decl;
	IDirect3DVertexShader9 *vs;
	bool failed;
};

static Program g_programs[32];
static int g_programCount;

ULONG wl_rs_device_refs(IDirect3DDevice9 *dev)
{
	ULONG n = 0;
	for (int i = 0; i < g_programCount; i++)
		if (g_programs[i].dev == dev)
			n += (g_programs[i].decl != nullptr) + (g_programs[i].vs != nullptr);
	return n;
}

void wl_rs_device_gone(IDirect3DDevice9 *dev)
{
	for (int i = 0; i < g_programCount; i++)
		if (g_programs[i].dev == dev)
		{
			if (g_programs[i].decl)
				g_programs[i].decl->Release();
			if (g_programs[i].vs)
				g_programs[i].vs->Release();
			g_programs[i] = g_programs[--g_programCount];
			i--;
		}
}

// The vertex format's declaration (its position as a plain 4D one) and the shader reading it
static bool make_program(IDirect3DDevice9 *dev, DWORD fvf, Program &p)
{
	if (!D3DXAssembleShader || (fvf & (D3DFVF_PSIZE | D3DFVF_NORMAL)) != 0 || (fvf & D3DFVF_POSITION_MASK) != D3DFVF_XYZRHW)
		return false;
	D3DVERTEXELEMENT9 e[12];
	int n = 0;
	WORD offset = 0;
	e[n++] = {0, offset, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0};
	offset += 16;
	char src[2048];
	int len = snprintf(src, sizeof src, "vs_1_1\ndcl_position v0\n");
	bool diffuse = (fvf & D3DFVF_DIFFUSE) != 0, specular = (fvf & D3DFVF_SPECULAR) != 0;
	if (diffuse)
	{
		e[n++] = {0, offset, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR, 0};
		offset += 4;
		len += snprintf(src + len, sizeof src - len, "dcl_color0 v1\n");
	}
	if (specular)
	{
		e[n++] = {0, offset, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR, 1};
		offset += 4;
		len += snprintf(src + len, sizeof src - len, "dcl_color1 v2\n");
	}
	int tex = (int)((fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT);
	if (tex > 8)
		return false;
	for (int i = 0; i < tex; i++)
	{
		static const BYTE types[4] = {D3DDECLTYPE_FLOAT2, D3DDECLTYPE_FLOAT3, D3DDECLTYPE_FLOAT4, D3DDECLTYPE_FLOAT1};
		static const WORD sizes[4] = {8, 12, 16, 4};
		int f = (int)((fvf >> (16 + 2 * i)) & 3);
		e[n++] = {0, offset, types[f], D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, (BYTE)i};
		offset += sizes[f];
		len += snprintf(src + len, sizeof src - len, "dcl_texcoord%d v%d\n", i, 3 + i);
	}
	e[n++] = D3DDECL_END();
	len += snprintf(src + len, sizeof src - len,
	                "mad r0.xy, v0.xy, c0.xy, c0.zw\n"
	                "mad r0.z, v0.z, c1.x, c1.y\n"
	                "rcp r1.x, v0.w\n"
	                "mul oPos.xyz, r0.xyz, r1.x\n"
	                "mov oPos.w, r1.x\n"
	                "mov oD0, %s\n"
	                "mov oD1, %s\n"
	                "mov oFog, %s\n",
	                diffuse ? "v1" : "c2", specular ? "v2" : "c3", specular ? "v2.w" : "c2.x");
	for (int i = 0; i < tex; i++)
		len += snprintf(src + len, sizeof src - len, "mov oT%d, v%d\n", i, 3 + i);
	LPD3DXBUFFER code = nullptr, errors = nullptr;
	HRESULT hr = D3DXAssembleShader(src, (UINT)len, nullptr, nullptr, 0, &code, &errors);
	if (FAILED(hr))
	{
		wl_log("d3d8to9: render scale: the vertex shader for the format 0x%lx not assembled (0x%08lx): %s", fvf, hr,
		       errors ? (const char *)errors->GetBufferPointer() : "");
		if (errors)
			errors->Release();
		return false;
	}
	if (errors)
		errors->Release();
	hr = dev->CreateVertexShader((const DWORD *)code->GetBufferPointer(), &p.vs);
	code->Release();
	if (SUCCEEDED(hr))
		hr = dev->CreateVertexDeclaration(e, &p.decl);
	if (FAILED(hr))
	{
		wl_log("d3d8to9: render scale: the vertex shader for the format 0x%lx not made (0x%08lx)", fvf, hr);
		if (p.vs)
			p.vs->Release(), p.vs = nullptr;
		return false;
	}
	wl_log("d3d8to9: render scale: the pretransformed vertices of format 0x%lx placed by a vertex shader", fvf);
	return true;
}

static Program *program(IDirect3DDevice9 *dev, DWORD fvf)
{
	for (int i = 0; i < g_programCount; i++)
		if (g_programs[i].dev == dev && g_programs[i].fvf == fvf)
			return g_programs[i].failed ? nullptr : &g_programs[i];
	if (g_programCount == (int)(sizeof g_programs / sizeof g_programs[0]))
		return nullptr;
	Program &p = g_programs[g_programCount++];
	p = {dev, fvf, nullptr, nullptr, false};
	p.failed = !make_program(dev, fvf, p);
	return p.failed ? nullptr : &p;
}

void wl_rs_shader_position(IDirect3DVertexShader9 *shader, int positionX)
{
	g_positionX[shader] = positionX; // a shader made again at a freed one's address replaces its row
}

// The race's 3D view widened now: into the target, through the game's whole picture
static bool race_view(IDirect3DDevice9 *dev)
{
	return g_inRace && g_gameVp.X == 0 && g_gameVp.Width == g_gameW && g_gameVp.Y == 0 && g_gameVp.Height == g_gameH && wl_rs_target(dev);
}

// The x narrowed by the game's shape over the target's, the height kept (Hor+)
static float race_k()
{
	return (float)g_gameW / g_gameH / ((float)g_w / g_h);
}

// The race's 3D view as wide as the target (fixed function, into the target, through the whole width):
// its projection's x narrowed by the game's shape over the target's, the height kept (Hor+)
static void projection(IDirect3DDevice9 *dev)
{
	if (!g_race || !g_projSet)
		return;
	const bool wide = race_view(dev);
	if (wide == g_projWide)
		return;
	D3DMATRIX m = g_proj;
	if (wide)
	{
		const float k = race_k();
		m._11 *= k, m._21 *= k, m._31 *= k, m._41 *= k;
	}
	dev->SetTransform(D3DTS_PROJECTION, &m);
	g_projWide = wide;
}

void wl_rs_draw_begin(IDirect3DDevice9 *dev, WlRsDraw &d, const void *vertices, UINT stride, UINT count)
{
	d.on = false;
	if (!g_w)
		return;
	// A 3D view through the game's whole picture this frame: the fixed function's not pretransformed
	// draws through a perspective projection with the depth test on, or a shader's that places a 3D
	// view (its x row found). Not a flat picture drawn with an orthographic one, nor one drawn without
	// the depth test through the race's projection the game leaves set (The Fast and the Furious'
	// results and tour pictures after a race, at its finish's mode)
	DWORD fvf = 0;
	IDirect3DVertexShader9 *shader = nullptr;
	if (g_race && !g_frame3D && g_gameVp.X == 0 && g_gameVp.Width == g_gameW && g_gameVp.Y == 0 && g_gameVp.Height == g_gameH && wl_rs_target(dev))
	{
		if (SUCCEEDED(dev->GetVertexShader(&shader)) && shader)
		{
			const auto found = g_positionX.find(shader);
			g_frame3D = found != g_positionX.end() && found->second >= 0;
		}
		else if (SUCCEEDED(dev->GetFVF(&fvf)) && (fvf & D3DFVF_POSITION_MASK) != D3DFVF_XYZRHW)
		{
			DWORD z = D3DZB_FALSE;
			dev->GetRenderState(D3DRS_ZENABLE, &z);
			g_frame3D = g_projSet && g_proj._34 != 0.0f && z != D3DZB_FALSE;
		}
	}
	if (shader)
		shader->Release();
	IDirect3DVertexShader9 *vs = nullptr;
	if (SUCCEEDED(dev->GetVertexShader(&vs)) && vs)
	{
		const auto found = g_positionX.find(vs);
		const int positionX = found != g_positionX.end() ? found->second : -1;
		vs->Release();
		// The game's vertex shader (The Fast and the Furious' cars): the x row of the matrix it
		// places its vertices with widened for this draw, as the fixed function's projection
		if (g_race && positionX >= 0 && race_view(dev) && SUCCEEDED(dev->GetVertexShaderConstantF((UINT)positionX, d.saved, 1)))
		{
			const float k = race_k(), row[4] = {d.saved[0] * k, d.saved[1] * k, d.saved[2] * k, d.saved[3] * k};
			dev->SetVertexShaderConstantF((UINT)positionX, row, 1);
			d.positionX = positionX;
		}
		return;
	}
	if (FAILED(dev->GetFVF(&d.fvf)))
		return;
	if ((d.fvf & D3DFVF_POSITION_MASK) != D3DFVF_XYZRHW)
	{
		projection(dev);
		return;
	}
	if (!wl_rs_target(dev))
		return;
	// A 3D view covered, at its start or finish: a textured picture as wide as the game's, half its
	// height or more, opaque (its first vertex's alpha 255) drawn after it (The Fast and the Furious'
	// and its Drift's results over the 3D view they keep drawing behind them)
	if (g_race && g_frame3D && !g_covered && vertices && count >= 3 && (d.fvf & D3DFVF_DIFFUSE) && (d.fvf & D3DFVF_TEXCOUNT_MASK) &&
	    (*(const DWORD *)((const char *)vertices + 16) >> 24) == 0xff)
	{
		float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f;
		for (UINT i = 0; i < count; i++)
		{
			const float *v = (const float *)((const char *)vertices + (size_t)i * stride);
			x0 = v[0] < x0 ? v[0] : x0, x1 = v[0] > x1 ? v[0] : x1;
			y0 = v[1] < y0 ? v[1] : y0, y1 = v[1] > y1 ? v[1] : y1;
		}
		const float top = y0 > 0.0f ? y0 : 0.0f, bottom = y1 < (float)g_gameH ? y1 : (float)g_gameH;
		g_covered = x0 <= 1.0f && x1 >= g_gameW - 1.0f && bottom - top >= g_gameH * 0.5f;
	}
	Program *p = program(dev, d.fvf);
	D3DVIEWPORT9 vp;
	if (!p || FAILED(dev->GetViewport(&vp)) || !vp.Width || !vp.Height)
		return;
	// The game's x (its pixel's centre at x) to the target's (kx (x + 0.5) - 0.5 + bx), then to the
	// viewport's -1..1 (the viewport's transform: x = X + (1 + ndc) * Width / 2, the space the
	// pretransformed vertices are in)
	float kx = (float)g_w / g_gameW, bx = 0.0f;
	const float ky = (float)g_h / g_gameH;
	if (g_race)
	{
		kx = g_s, bx = g_ox;
		// In the race, by where the draw lies: the game's whole width as wide as the target, its left
		// third's pieces at the target's left edge, its right third's at its right edge (OutRun 2's
		// 200 and 440 of 640)
		if (g_inRace && vertices && count)
		{
			float x0 = 1e30f, x1 = -1e30f;
			for (UINT i = 0; i < count; i++)
			{
				const float x = *(const float *)((const char *)vertices + (size_t)i * stride);
				x0 = x < x0 ? x : x0, x1 = x > x1 ? x : x1;
			}
			const float middle = (x0 + x1) / 2.0f;
			if (x0 <= 1.0f && x1 >= g_gameW - 1.0f)
				kx = (float)g_w / g_gameW, bx = 0.0f;
			else if ((d.fvf & D3DFVF_TEXCOUNT_MASK) && scene_texture(dev))
				; // a picture of the scene (Drift's, sliding across it, 435 pixels wide): with the 3D view, in the middle
			else if (middle < g_gameW * 0.3125f)
				bx = 0.0f;
			else if (middle > g_gameW * 0.6875f)
				bx = 2.0f * g_ox;
		}
	}
	const float c[16] = {
	    2.0f * kx / vp.Width, -2.0f * ky / vp.Height, (kx - 1.0f + 2.0f * bx - 2.0f * vp.X) / vp.Width - 1.0f, 1.0f - (ky - 1.0f - 2.0f * vp.Y) / vp.Height,
	    vp.MaxZ > vp.MinZ ? 1.0f / (vp.MaxZ - vp.MinZ) : 0.0f, vp.MaxZ > vp.MinZ ? -vp.MinZ / (vp.MaxZ - vp.MinZ) : 0.0f, 0.0f, 1.0f,
	    1.0f, 1.0f, 1.0f, 1.0f,
	    0.0f, 0.0f, 0.0f, 0.0f};
	dev->GetVertexShaderConstantF(0, d.saved, 4);
	dev->SetVertexShaderConstantF(0, c, 4);
	dev->SetVertexDeclaration(p->decl);
	dev->SetVertexShader(p->vs);
	d.on = true;
}

void wl_rs_draw_end(IDirect3DDevice9 *dev, WlRsDraw &d)
{
	if (d.positionX >= 0)
		dev->SetVertexShaderConstantF((UINT)d.positionX, d.saved, 1); // the game's row again
	if (!d.on)
		return;
	dev->SetVertexShader(nullptr);
	dev->SetFVF(d.fvf);
	dev->SetVertexShaderConstantF(0, d.saved, 4);
}
