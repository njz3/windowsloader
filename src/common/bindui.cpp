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

// The settings' bindings of controls.ini by pressing an input (bindui.h), moved from the Tab menu's
// controls page (src/hook/menu.cpp) to be the picker's too.
// Controls: linuxloader's page (its guiControls.cpp, itself laid out as Flycast's). windowsloader's
// own besides: each row's "Ajouter" (one more input of the device, "Lier" replacing them) and
// "Défaut" (the device's inputs of the action as a new controls.ini has them; linuxloader resets the
// whole device only). Written to controls.ini at each change.
// A race cabinet is one player, so player 2 is not listed. With the game's input table, a row is
// listed only when that game reads it, under the game's own name (Mario Kart's Item and Mario, not
// the shared Action and Nitro keys).

#include <windows.h>
#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "imgui.h"

#include "bindui.h"
#include "lang.h"

namespace wlbind
{
Host g_host;
int g_captureKeys;

// The host's input_for_key, -1 without one
static int input_for_key(const char *key, const char **name)
{
    return g_host.input_for_key ? g_host.input_for_key(key, name) : -1;
}

// The name of an action without its player (P1_Steer: Steer, player 1)
const char *generic_name(const char *key, int *player)
{
    *player = 0;
    if (key[0] == 'P' && key[1] >= '1' && key[1] <= '4' && key[2] == '_')
    {
        *player = key[1] - '0';
        return key + 3;
    }
    return key;
}

static const struct
{
    const char *name;
    const char *label;
} g_actionLabels[] = {
    {"Test", WL_N("Test")},
    {"Coin", WL_N("Pièce")},
    {"Start", WL_N("Départ")},
    {"Service", WL_N("Service")},
    {"ExitGame", WL_N("Quitter le jeu")},
    {"Steer", WL_N("Volant")},
    {"Gas", WL_N("Accélérateur")},
    {"Brake", WL_N("Frein")},
    {"Clutch", WL_N("Embrayage")},
    {"Steer_Left", WL_N("Volant à gauche")},
    {"Steer_Right", WL_N("Volant à droite")},
    {"Gas_Digital", WL_N("Accélérateur (tout ou rien)")},
    {"Brake_Digital", WL_N("Frein (tout ou rien)")},
    {"Clutch_Digital", WL_N("Embrayage (tout ou rien)")},
    {"GearUp", WL_N("Vitesse +")},
    {"GearDown", WL_N("Vitesse −")},
    {"ViewChange", WL_N("Changer de vue")},
    {"Handbrake", WL_N("Frein à main")},
    {"Hazard", WL_N("Feux de détresse")},
    {"Overtake", WL_N("Dépassement")},
    {"Nitro", WL_N("Nitro")},
    {"ShiftNitro", WL_N("Nitro (levier)")},
    {"Action", WL_N("Action")},
    {"EntryKey", WL_N("Clé d'entrée NESYS (mettre / retirer)")},
    {"Card", WL_N("Carte Aime (poser)")},
    {"Blue", WL_N("Bleu")},
    {"Green", WL_N("Vert")},
    {"Red", WL_N("Rouge")},
    {"Yellow", WL_N("Jaune")},
    {"SelectUp", WL_N("Choix : haut")},
    {"SelectDown", WL_N("Choix : bas")},
    {"SelectLeft", WL_N("Choix : gauche")},
    {"SelectRight", WL_N("Choix : droite")},
    {"SelectEnter", WL_N("Choix : valider")},
    {"MenuUp", WL_N("Menus : haut")},
    {"MenuDown", WL_N("Menus : bas")},
    {"MenuLeft", WL_N("Menus : gauche")},
    {"MenuRight", WL_N("Menus : droite")},
    {"View1", WL_N("Vue 1 (rouge)")},
    {"View2", WL_N("Vue 2 (bleu)")},
    {"View3", WL_N("Vue 3 (jaune)")},
    {"View4", WL_N("Vue 4 (vert)")},
    {"Gear1", WL_N("1re vitesse")},
    {"Gear2", WL_N("2e vitesse")},
    {"Gear3", WL_N("3e vitesse")},
    {"Gear4", WL_N("4e vitesse")},
    {"Gear5", WL_N("5e vitesse")},
    {"Gear6", WL_N("6e vitesse")},
    {"PedalLeft", WL_N("Pédale gauche")},
    {"PedalRight", WL_N("Pédale droite")},
    {"LeverUp", WL_N("Levier en haut")},
    {"LeverDown", WL_N("Levier en bas")},
    {"Pause", WL_N("Pause")},
    {"ResetCar", WL_N("Replacer la voiture")},
    {"Replay", WL_N("Revoir l'action")},
    {"LookBack", WL_N("Regarder derrière")},
    {"MusicUp", WL_N("Musique suivante")},
    {"MusicDown", WL_N("Musique précédente")},
    {"VolumeUp", WL_N("Volume +")},
    {"VolumeDown", WL_N("Volume −")},
    {"SeatStop", WL_N("Arrêt du siège mobile")},
    {"Wiper", WL_N("Essuie-glace")},
};

static const char *known_label(const char *name)
{
    for (int i = 0; i < (int)(sizeof g_actionLabels / sizeof g_actionLabels[0]); i++)
        if (!_stricmp(name, g_actionLabels[i].name))
            return wl_tr(g_actionLabels[i].label);
    return NULL;
}

const char *action_label(const char *name)
{
    const char *label = known_label(name);
    return label ? label : name;
}

// The game's own word, when it is not the controls.ini key (Mario Kart's Item is the Action key,
// its Mario button the Nitro key). A name absent here keeps the key's usual label (ShiftUp stays
// "Vitesse +"). A keyboard helper (Steer_Left) keeps its own label too.
static const struct
{
    const char *name;
    const char *label;
} g_gameLabels[] = {
    {"Item", WL_N("Item")},
    {"Mario", WL_N("Mario")},
    {"Interruption", WL_N("Interruption")},
    {"PaddleLeft", WL_N("Palette gauche")},
    {"PaddleRight", WL_N("Palette droite")},
    {"Course1", WL_N("Circuit 1")},
    {"Course2", WL_N("Circuit 2")},
    {"Course3", WL_N("Circuit 3")},
    {"Course4", WL_N("Circuit 4")},
    {"Horn", WL_N("Klaxon")},
    {"Firework", WL_N("Feu d'artifice")},
    {"LeverUp", WL_N("Levier haut")},
    {"LeverDown", WL_N("Levier bas")},
    {"LeverLeft", WL_N("Levier gauche")},
    {"LeverRight", WL_N("Levier droite")},
    {"Lever", WL_N("Levier")},
    {"Boost", WL_N("Boost")},
    {"Snowballs", WL_N("Boules de neige")},
    {"Bill", WL_N("Bill")},
    {"Tunes", WL_N("Musique")},
    {"Music", WL_N("Musique")},
    {"Button2", WL_N("Vue 2")}, // the Raw Thrills panel's button 2 (The Fast and the Furious: View 2)
    {"Button3", WL_N("Vue 3")},
    {"Handlebar", WL_N("Guidon")},
    {"Jump", WL_N("Saut")},
    {"Flip", WL_N("Flip")},
    {"Chatter", WL_N("Chatter")},
    {"Fire", WL_N("Tir")},
    {"Crank", WL_N("Crank")},
    {"Camera", WL_N("Caméra")},
    {"Gear", WL_N("Vitesse")},
    {"Cheat1", WL_N("Cheat 1")},
    {"Cheat2", WL_N("Cheat 2")},
    {"Cheat3", WL_N("Cheat 3")},
    {"Cheat4", WL_N("Cheat 4")},
    {"View1", WL_N("Vue 1")},
    {"View2", WL_N("Vue 2")},
    {"2D3D", WL_N("2D / 3D")},
    {"Drift", WL_N("Drift")},
};

const char *game_label(const char *name)
{
    for (int i = 0; i < (int)(sizeof g_gameLabels / sizeof g_gameLabels[0]); i++)
        if (!_stricmp(name, g_gameLabels[i].name))
            return wl_tr(g_gameLabels[i].label);
    return NULL;
}

// Steer_Left and Gas_Digital are the keyboard helpers of Steer and Gas. kind 0 is the action
// itself, 1 a wheel's left or right key, 2 a pedal's digital key.
void action_stem(const char *key, char *base, size_t size, int *kind)
{
    int player;
    const char *name = generic_name(key, &player);
    size_t n = strlen(name);
    *kind = 0;
    if (n > 5 && !_stricmp(name + n - 5, "_Left"))
        *kind = 1, n -= 5;
    else if (n > 6 && !_stricmp(name + n - 6, "_Right"))
        *kind = 1, n -= 6;
    else if (n > 8 && !_stricmp(name + n - 8, "_Digital"))
        *kind = 2, n -= 8;
    if (n >= size)
        n = size - 1;
    memcpy(base, name, n);
    base[n] = 0;
}


// One player per cabinet: player 2 and above stay out. With a game loaded, a row stays only when
// that game reads it (or it is the quit binding). Before the table is loaded, the other rows stay.
static int row_kept(const char *key)
{
    int player;
    generic_name(key, &player);
    if (player >= 2)
        return 0;
    if (!_stricmp(key, "ExitGame"))
        return 1;
    return input_for_key(key, NULL) != 0; // kept too before the table is loaded (-1)
}

const char *row_label(const char *key)
{
    int player, kind;
    char base[64];
    action_stem(key, base, sizeof base, &kind);
    if (kind)
        return action_label(generic_name(key, &player));
    const char *name = NULL;
    if (input_for_key(key, &name) == 1 && name && _stricmp(name, base))
    {
        const char *own = game_label(name);
        if (own)
            return own;
    }
    return action_label(base);
}

static int is_pedal(const char *name)
{
    return !_stricmp(name, "Gas") || !_stricmp(name, "Brake") || !_stricmp(name, "Clutch");
}

static int is_analog(const char *name)
{
    return is_pedal(name) || !_stricmp(name, "Steer");
}

// A binding's alternatives ("A, B + C": "A" and "B + C"), trimmed
#define MAX_TOKENS 16
typedef char Token[96];

static int alternatives(const char *value, Token *out, int max)
{
    int n = 0;
    while (*value && n < max)
    {
        const char *end = strchr(value, ',');
        size_t len = end ? (size_t)(end - value) : strlen(value);
        while (len && (*value == ' ' || *value == '\t'))
            value++, len--;
        while (len && (value[len - 1] == ' ' || value[len - 1] == '\t'))
            len--;
        if (len)
            snprintf(out[n++], sizeof out[0], "%.*s", (int)len, value);
        if (!end)
            break;
        value = end + 1;
    }
    return n;
}

static void join(const Token *tokens, int n, char *out, size_t size)
{
    out[0] = 0;
    for (int i = 0; i < n; i++)
    {
        size_t used = strlen(out);
        snprintf(out + used, size - used, "%s%s", used ? ", " : "", tokens[i]);
    }
}

// The alternative belongs to the device when its first input is one of the device's
static int owns(const WlControlDevice *d, const char *token)
{
    if (d->player < 0)
        return !_strnicmp(token, "KEY_", 4);
    char joy[16], gc[16];
    snprintf(joy, sizeof joy, "JOY%d_", d->player);
    snprintf(gc, sizeof gc, "GC%d_", d->player);
    return !_strnicmp(token, joy, strlen(joy)) || !_strnicmp(token, gc, strlen(gc));
}

// The device's alternatives of a value (mine 1), or the others' (mine 0)
static int device_tokens(const WlControlDevice *d, const char *value, int mine, Token *out, int max)
{
    Token all[MAX_TOKENS];
    int n = alternatives(value, all, MAX_TOKENS), k = 0;
    for (int i = 0; i < n && k < max; i++)
        if (!owns(d, all[i]) == !mine)
            memcpy(out[k++], all[i], sizeof all[i]);
    return k;
}

static const char *axis_suffix(const char *s, char *out, size_t size)
{
    if (!_stricmp(s, "_POSITIVE"))
        return " +";
    if (!_stricmp(s, "_NEGATIVE"))
        return " -";
    if (!_stricmp(s, "_POSITIVE_HALF") || !_stricmp(s, "_NEGATIVE_HALF"))
        snprintf(out, size, "%s%s", s[1] == 'P' ? " +" : " -", wl_tr(" (moitié)"));
    else if (!_stricmp(s, "_POSITIVE_SIDE") || !_stricmp(s, "_NEGATIVE_SIDE"))
        snprintf(out, size, "%s%s", s[1] == 'P' ? " +" : " -", wl_tr(" (pédale)"));
    else if (!_stricmp(s, "_INVERTED"))
        snprintf(out, size, "%s", wl_tr(" (inversé)"));
    else
        snprintf(out, size, "%s", s);
    return out;
}

// [Input] BUTTONS_FROM_ONE: a joystick's buttons shown from 1, as Windows and vJoy number them
// (JOY0_BUTTON_0 is "Bouton 1"), or from 0 as SDL and controls.ini; read when the page opens
int g_buttonsFromOne = 1;

// An input as the page shows it: "Axe 0 - (pédale)", "Bouton 3", "Left"...
static void describe(const char *token, char *out, size_t size)
{
    out[0] = 0;
    if (strchr(token, '+'))
    {
        char part[96];
        for (const char *p = token; *p;)
        {
            const char *end = strchr(p, '+');
            size_t len = end ? (size_t)(end - p) : strlen(p);
            while (len && *p == ' ')
                p++, len--;
            while (len && p[len - 1] == ' ')
                len--;
            snprintf(part, sizeof part, "%.*s", (int)len, p);
            char shown[96];
            describe(part, shown, sizeof shown);
            size_t used = strlen(out);
            snprintf(out + used, size - used, "%s%s", used ? " + " : "", shown);
            if (!end)
                break;
            p = end + 1;
        }
        return;
    }
    int device = 0, number = 0, length = 0;
    char name[32] = "", suffix[48];
    if (!_strnicmp(token, "KEY_", 4))
        snprintf(out, size, "%s", token + 4);
    else if (sscanf(token, "JOY%d_BUTTON_%d%n", &device, &number, &length) == 2 && !token[length])
        snprintf(out, size, wl_tr("Bouton %d"), number + (g_buttonsFromOne ? 1 : 0));
    else if (sscanf(token, "JOY%d_AXIS_%d%n", &device, &number, &length) == 2)
    {
        snprintf(out, size, wl_tr("Axe %d"), number);
        size_t used = strlen(out);
        snprintf(out + used, size - used, "%s", axis_suffix(token + length, suffix, sizeof suffix));
    }
    else if (sscanf(token, "JOY%d_HAT%d_%31s", &device, &number, name) == 3)
    {
        const char *dir = !_stricmp(name, "UP") ? wl_tr("haut") : !_stricmp(name, "DOWN") ? wl_tr("bas")
                          : !_stricmp(name, "LEFT") ? wl_tr("gauche") : wl_tr("droite");
        snprintf(out, size, wl_tr("Chapeau %d"), number);
        size_t used = strlen(out);
        snprintf(out + used, size - used, " %s", dir);
    }
    else if (sscanf(token, "GC%d_BUTTON_%31s", &device, name) == 2)
        snprintf(out, size, "%s", name);
    else if (sscanf(token, "GC%d_AXIS_%31[^_]%n", &device, name, &length) == 2)
        snprintf(out, size, "%s%s", name, axis_suffix(token + length, suffix, sizeof suffix));
    else
        snprintf(out, size, "%s", token);
}

// A pedal, 0 released to 1 pressed, as its input reads the axis
static float pedal_level(const char *token, int raw)
{
    float level;
    if (strstr(token, "_POSITIVE_SIDE") || strstr(token, "_POSITIVE_HALF"))
        level = raw > 0 ? raw / 32767.0f : 0.0f;
    else if (strstr(token, "_NEGATIVE_SIDE") || strstr(token, "_NEGATIVE_HALF"))
        level = raw < 0 ? -raw / 32768.0f : 0.0f;
    else if (strstr(token, "TRIGGER"))
        level = raw / 32767.0f;
    else
        level = (raw + 32768.0f) / 65535.0f;
    return strstr(token, "_INVERTED") ? 1.0f - level : level;
}

// sm2-emu's centre bar (centre_bar, github.com/dmanlfc/sm2-emu, GPL v3, Daniel Martin (dmanlfc)
// and the sm2-emu contributors), as linuxloader has it: the axis around its middle, the dead zone
// shaded
static void centre_bar(const char *id, int raw, float deadzone)
{
    const ImGuiStyle &style = ImGui::GetStyle();
    float width = ImGui::GetContentRegionAvail().x, height = ImGui::GetFrameHeight() * 0.6f;
    ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, ImVec2(width > 1 ? width : 1, height));
    ImDrawList *draw = ImGui::GetWindowDrawList();
    float mid = pos.x + width * 0.5f;
    draw->AddRectFilled(pos, ImVec2(pos.x + width, pos.y + height), ImGui::GetColorU32(ImGuiCol_FrameBg), style.FrameRounding);
    if (deadzone > 0)
    {
        float half = width * 0.5f * deadzone;
        draw->AddRectFilled(ImVec2(mid - half, pos.y), ImVec2(mid + half, pos.y + height), ImGui::GetColorU32(ImGuiCol_FrameBgHovered));
    }
    draw->AddLine(ImVec2(mid, pos.y), ImVec2(mid, pos.y + height), ImGui::GetColorU32(ImGuiCol_TextDisabled));
    float value = raw / 32767.0f;
    value = value < -1 ? -1 : value > 1 ? 1 : value;
    float x = (float)(int)(mid + width * 0.5f * value + 0.5f);
    int inside = (value < 0 ? -value : value) <= deadzone;
    draw->AddRectFilled(ImVec2(x - 2, pos.y), ImVec2(x + 2, pos.y + height), ImGui::GetColorU32(inside ? ImGuiCol_TextDisabled : ImGuiCol_SliderGrabActive));
}

// A dot lit while the input is pressed
static void press_dot(int on)
{
    float size = ImGui::GetFontSize() * 0.7f;
    ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(size, ImGui::GetFontSize()));
    ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(pos.x + size * 0.5f, pos.y + ImGui::GetFontSize() * 0.5f), size * 0.5f,
                                                ImGui::GetColorU32(on ? ImGuiCol_SliderGrabActive : ImGuiCol_FrameBg));
}

// A title bar across the page, as Flycast's and linuxloader's
void header(const char *label)
{
    const ImGuiStyle &style = ImGui::GetStyle();
    ImGui::Spacing();
    ImVec2 pos = ImGui::GetCursorScreenPos();
    float width = ImGui::GetContentRegionAvail().x, height = ImGui::GetFrameHeight();
    ImGui::GetWindowDrawList()->AddRectFilled(pos, ImVec2(pos.x + width, pos.y + height), ImGui::GetColorU32(ImGuiCol_Header), style.FrameRounding);
    ImGui::SetCursorScreenPos(ImVec2(pos.x + style.FramePadding.x, pos.y + style.FramePadding.y));
    ImGui::TextUnformatted(label);
    ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + height + style.ItemSpacing.y));
    ImGui::Dummy(ImVec2(0, 0));
}

// controls.ini's rows, read when the page opens and after each change
#define MAX_ROWS 96
static const char *g_rowSections[2] = {"Common", "Driving"};
static WlControlRow g_rows[2][MAX_ROWS];
WlControlRow g_configRows[32];
static int g_rowCounts[2];
int g_configCount, g_rowsRead;

void read_rows(void)
{
    for (int s = 0; s < 2; s++)
        g_rowCounts[s] = wl_controls_rows(g_rowSections[s], g_rows[s], MAX_ROWS);
    g_configCount = wl_controls_rows("Config", g_configRows, 32);
    g_buttonsFromOne = g_host.buttons_from_one ? g_host.buttons_from_one() : 1;
    g_rowsRead = 1;
}

static void set_row(int section, const char *key, const char *value)
{
    wl_controls_set_row(g_rowSections[section], key, value);
    g_rowsRead = 0;
}

// The device whose page is open, and the input being captured for one of its rows
Mapping g_mapping;

static struct
{
    int active, requestOpen;
    int append; // "Ajouter": the input joins the device's ones; "Lier": it replaces them
    int section;
    char key[64];
} g_capture;

void cancel_capture(void)
{
    if (g_capture.active)
        wl_controls_capture_cancel();
    g_capture.active = g_captureKeys = 0;
}

// The row's value with the device's inputs replaced by those given (the other devices' kept)
static void replace_device_tokens(const char *value, const Token *mine, int n, char *out, size_t size)
{
    Token tokens[MAX_TOKENS];
    int k = device_tokens(&g_mapping.device, value, 0, tokens, MAX_TOKENS);
    for (int i = 0; i < n && k < MAX_TOKENS; i++)
        memcpy(tokens[k++], mine[i], sizeof mine[i]);
    join(tokens, k, out, size);
}

// The row as a new controls.ini has it for the device; 1 when the device's inputs differ from those
static int default_of_row(int section, const WlControlRow *row, char *out, size_t size, Token *mine, int *n)
{
    char def[512];
    wl_controls_default_row(g_rowSections[section], row->key, def, sizeof def);
    *n = device_tokens(&g_mapping.device, def, 1, mine, MAX_TOKENS);
    replace_device_tokens(row->value, mine, *n, out, size);
    Token now[MAX_TOKENS];
    int k = device_tokens(&g_mapping.device, row->value, 1, now, MAX_TOKENS);
    if (k != *n)
        return 1;
    for (int i = 0; i < k; i++)
        if (_stricmp(now[i], mine[i]))
            return 1;
    return 0;
}

static void reset_device(void)
{
    for (int s = 0; s < 2; s++)
        for (int i = 0; i < g_rowCounts[s]; i++)
        {
            char value[1024];
            Token mine[MAX_TOKENS];
            int n;
            if (default_of_row(s, &g_rows[s][i], value, sizeof value, mine, &n))
                wl_controls_set_row(g_rowSections[s], g_rows[s][i].key, value);
        }
    g_rowsRead = 0;
}

static const char *config_value(const char *key)
{
    for (int i = 0; i < g_configCount; i++)
        if (!_stricmp(g_configRows[i].key, key))
            return g_configRows[i].value;
    return NULL;
}

static void binding_row(int section, int i, const char *name)
{
    WlControlRow *row = &g_rows[section][i];
    ImGui::PushID(section * MAX_ROWS + i);
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(row_label(row->key));
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", row->key);

    Token tokens[MAX_TOKENS];
    int n = device_tokens(&g_mapping.device, row->value, 1, tokens, MAX_TOKENS);
    ImGui::TableSetColumnIndex(1);
    ImGui::AlignTextToFramePadding();
    char text[1024] = "", shown[192];
    for (int k = 0; k < n; k++)
    {
        describe(tokens[k], shown, sizeof shown);
        size_t used = strlen(text);
        snprintf(text + used, sizeof text - used, "%s%s", used ? ", " : "", shown);
    }
    if (!text[0])
        ImGui::TextDisabled("-");
    else
        ImGui::TextUnformatted(text);
    if (n && ImGui::IsItemHovered())
    {
        char raw[1024];
        join(tokens, n, raw, sizeof raw);
        ImGui::SetTooltip("%s", raw);
    }

    // The input now: an axis's position, a pedal's travel, a button's dot
    ImGui::TableSetColumnIndex(2);
    int on = 0, any = 0, raw = 0, axis = -1;
    for (int k = 0; k < n; k++)
    {
        int pressedNow, value;
        int kind = wl_controls_input_state(tokens[k], &pressedNow, &value);
        if (kind == 2 && axis < 0)
        {
            axis = k;
            raw = value;
        }
        on |= kind == 1 && pressedNow;
        any |= kind != 0;
    }
    if (is_analog(name) && axis >= 0)
    {
        if (is_pedal(name))
            ImGui::ProgressBar(pedal_level(tokens[axis], raw), ImVec2(-FLT_MIN, ImGui::GetFrameHeight() * 0.6f), "");
        else
        {
            char key[96];
            snprintf(key, sizeof key, "%s_DeadZone", name);
            const char *dz = config_value(key);
            centre_bar("##axis", raw, dz ? atoi(dz) / 32767.0f : 0.0f);
        }
    }
    else if (any && !is_analog(name))
        press_dot(on);

    ImGui::TableSetColumnIndex(3);
    ImGui::BeginDisabled(!wl_controls_running()); // the capture is the controls' (the DLL's thread, the picker's pads.cpp)
    int map = ImGui::Button(wl_tr("Lier")), add = 0;
    ImGui::SameLine();
    ImGui::BeginDisabled(!n); // nothing to add to: "Lier"
    add = ImGui::Button(wl_tr("Ajouter"));
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    if (map || add)
    {
        g_capture.active = g_capture.requestOpen = 1;
        g_capture.append = add;
        g_capture.section = section;
        snprintf(g_capture.key, sizeof g_capture.key, "%s", row->key);
        g_captureKeys = 1;
        wl_controls_capture(g_mapping.device.player,
                            is_pedal(name) ? WL_CAPTURE_PEDAL : is_analog(name) ? WL_CAPTURE_STEERING : WL_CAPTURE_BUTTON);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!n);
    if (ImGui::Button(wl_tr("Délier")))
    {
        char value[1024];
        replace_device_tokens(row->value, NULL, 0, value, sizeof value);
        set_row(section, row->key, value);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    char def[1024];
    Token mine[MAX_TOKENS];
    int defCount;
    ImGui::BeginDisabled(!default_of_row(section, row, def, sizeof def, mine, &defCount));
    if (ImGui::Button(wl_tr("Défaut")))
        set_row(section, row->key, def);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    {
        char list[1024] = "";
        for (int k = 0; k < defCount; k++)
        {
            describe(mine[k], shown, sizeof shown);
            size_t used = strlen(list);
            snprintf(list + used, sizeof list - used, "%s%s", used ? ", " : "", shown);
        }
        ImGui::SetTooltip(wl_tr("Par défaut : %s"), list[0] ? list : "-");
    }
    ImGui::PopID();
}

// The game's own name of a row's input, or ""
static const char *row_input_name(int section, int i)
{
    const char *name = NULL;
    return input_for_key(g_rows[section][i].key, &name) == 1 && name ? name : "";
}

// The view buttons kept together: a game whose input View1 also has Button2 and Button3 (The Fast and
// the Furious, Drift, SuperCars: Vue 1 to 3 on keys apart, ViewChange, View2 or Nitro, View3) lists
// them under View1's row, in that order.
static const char *const g_viewFollowers[] = {"Button2", "Button3"};

// The listed row of the game's input name, or -1
static int row_of_input(int section, const char *name)
{
    for (int i = 0; i < g_rowCounts[section]; i++)
        if (row_kept(g_rows[section][i].key) && !_stricmp(row_input_name(section, i), name))
            return i;
    return -1;
}

static int view_follower(const char *name)
{
    for (int k = 0; k < (int)(sizeof g_viewFollowers / sizeof g_viewFollowers[0]); k++)
        if (!_stricmp(name, g_viewFollowers[k]))
            return 1;
    return 0;
}

// One section's rows on the device's page. A race cabinet is one player, so player 2 is left out
// and player 1 shares the section's title. Only the actions this game reads are listed.
static void draw_bindings(int section)
{
    static const char *labels[2] = {WL_N("Tous les jeux"), WL_N("Conduite")};
    int tableOpen = 0;
    int viewRow = row_of_input(section, "View1");
    for (int i = 0; i < g_rowCounts[section]; i++)
    {
        if (!row_kept(g_rows[section][i].key))
            continue;
        if (viewRow >= 0 && view_follower(row_input_name(section, i)))
            continue; // listed under View1
        int player;
        const char *name = generic_name(g_rows[section][i].key, &player);
        if (!tableOpen)
        {
            header(wl_tr(labels[section]));
            char id[32];
            snprintf(id, sizeof id, "##rows%d", section);
            tableOpen = ImGui::BeginTable(id, 4, ImGuiTableFlags_SizingStretchProp);
            if (tableOpen)
            {
                ImGui::TableSetupColumn("##action", ImGuiTableColumnFlags_WidthStretch, 0.34f);
                ImGui::TableSetupColumn("##binding", ImGuiTableColumnFlags_WidthStretch, 0.30f);
                ImGui::TableSetupColumn("##value", ImGuiTableColumnFlags_WidthStretch, 0.22f);
                ImGui::TableSetupColumn("##buttons", ImGuiTableColumnFlags_WidthFixed);
            }
        }
        if (tableOpen)
            binding_row(section, i, name);
        if (tableOpen && i == viewRow)
            for (int k = 0; k < (int)(sizeof g_viewFollowers / sizeof g_viewFollowers[0]); k++)
            {
                int f = row_of_input(section, g_viewFollowers[k]);
                if (f >= 0)
                    binding_row(section, f, generic_name(g_rows[section][f].key, &player));
            }
    }
    if (tableOpen)
        ImGui::EndTable();
}

// The device's page, over the whole picture: its inputs for every action
void mapping_page(void)
{
    if (g_mapping.requestOpen)
    {
        ImGui::OpenPopup("###mapping");
        g_mapping.requestOpen = 0;
    }
    const ImGuiViewport *viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::SetNextWindowBgAlpha(1.0f);
    char title[192];
    snprintf(title, sizeof title, wl_tr("Liaisons : %s"), g_mapping.device.name);
    size_t used = strlen(title);
    snprintf(title + used, sizeof title - used, "###mapping");
    if (!ImGui::BeginPopupModal(title, NULL, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings))
        return;
    if (!g_rowsRead)
        read_rows();

    float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    if (ImGui::Button(wl_tr("Fermer")) || g_mapping.requestClose)
    {
        cancel_capture();
        ImGui::CloseCurrentPopup();
    }
    g_mapping.requestClose = 0;
    // On the right: the device's bindings back to the defaults
    const char *resetLabel = wl_tr("Réinitialiser...");
    const ImGuiStyle &style = ImGui::GetStyle();
    ImGui::SameLine(right - ImGui::CalcTextSize(resetLabel).x - style.FramePadding.x * 2);
    if (ImGui::Button(resetLabel))
        ImGui::OpenPopup("##reset");
    if (ImGui::BeginPopupModal("##reset", NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar))
    {
        ImGui::TextUnformatted(wl_tr("Remettre les liaisons de ce périphérique par défaut ?"));
        if (ImGui::Button(wl_tr("Oui")))
        {
            reset_device();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(wl_tr("Non")))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    if (ImGui::BeginChild("##bindings", ImVec2(0, 0), ImGuiChildFlags_Borders))
    {
        draw_bindings(0);
        draw_bindings(1);
        if (!g_rowCounts[1])
            ImGui::TextDisabled("%s", wl_tr("Cette section de controls.ini est vide."));
    }
    ImGui::EndChild();

    // The capture: the device's next input, written to the row
    if (g_capture.requestOpen)
    {
        ImGui::OpenPopup("##capture");
        g_capture.requestOpen = 0;
    }
    if (ImGui::BeginPopupModal("##capture", NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar))
    {
        char got[64];
        int player;
        const char *name = generic_name(g_capture.key, &player);
        if (!g_capture.active)
            ImGui::CloseCurrentPopup();
        else if (wl_controls_capture_result(got, sizeof got))
        {
            for (int i = 0; i < g_rowCounts[g_capture.section]; i++)
                if (!strcmp(g_rows[g_capture.section][i].key, g_capture.key))
                {
                    // "Lier": the device's inputs replaced by it; "Ajouter": it after them, once
                    Token mine[MAX_TOKENS];
                    int k = g_capture.append ? device_tokens(&g_mapping.device, g_rows[g_capture.section][i].value, 1, mine, MAX_TOKENS - 1) : 0, there = 0;
                    for (int t = 0; t < k; t++)
                        there |= !_stricmp(mine[t], got);
                    if (!there)
                        snprintf(mine[k++], sizeof mine[0], "%s", got);
                    char value[1024];
                    replace_device_tokens(g_rows[g_capture.section][i].value, mine, k, value, sizeof value);
                    set_row(g_capture.section, g_capture.key, value);
                }
            g_capture.active = g_captureKeys = 0;
            ImGui::CloseCurrentPopup();
        }
        else
        {
            ImGui::Text(wl_tr("Appuyez sur une commande de %s pour : %s"), g_mapping.device.name, row_label(g_capture.key));
            if (is_analog(name) && !is_pedal(name))
                ImGui::TextUnformatted(wl_tr("Tournez vers la gauche."));
            ImGui::TextDisabled("%s", wl_tr("Échap : annuler"));
            if (ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::Button(wl_tr("Annuler")))
            {
                cancel_capture();
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }
    ImGui::EndPopup();
}

// The devices, each with its "Lier" opening its page; the devices read in devices, their count returned
int devices_table(WlControlDevice *devices, int max)
{
    int count = wl_controls_devices(devices, max);
    if (ImGui::BeginTable("##devices", 3, ImGuiTableFlags_SizingStretchProp))
    {
        ImGui::TableSetupColumn(wl_tr("Nom"), ImGuiTableColumnFlags_WidthStretch, 0.6f);
        ImGui::TableSetupColumn(wl_tr("Dans controls.ini"), ImGuiTableColumnFlags_WidthStretch, 0.4f);
        ImGui::TableSetupColumn("##map", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableHeadersRow();
        for (int i = 0; i < count; i++)
        {
            WlControlDevice *d = &devices[i];
            if (d->player < 0)
                snprintf(d->name, sizeof d->name, "%s", wl_tr("Clavier"));
            ImGui::PushID(i);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::Text("%s%s", d->name, d->ffb ? wl_tr(" (retour de force)") : "");
            ImGui::TableSetColumnIndex(1);
            ImGui::AlignTextToFramePadding();
            if (d->player < 0)
                ImGui::TextDisabled("KEY");
            else if (d->gamepad)
                ImGui::TextDisabled("GC%d / JOY%d", d->player, d->player);
            else
                ImGui::TextDisabled("JOY%d", d->player);
            ImGui::TableSetColumnIndex(2);
            ImGui::BeginDisabled(!wl_controls_running());
            if (ImGui::Button(wl_tr("Lier")))
            {
                g_mapping.device = *d;
                g_mapping.requestOpen = 1;
                g_rowsRead = 0;
            }
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (count < 2)
        ImGui::TextDisabled("%s", wl_tr("Aucune manette branchée."));
    return count;
}
} // namespace wlbind
